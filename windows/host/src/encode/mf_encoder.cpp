// Windows Media Foundation encoders, for GPUs where NVENC and AMF can't run:
//   hardware: the GPU's own encoder through Windows (Intel Quick Sync; NVIDIA's and AMD's
//             drivers ship one too, e.g. for an NVIDIA driver too old for NVENC);
//   software: Microsoft's H.264 encoder on the CPU, the last resort (any PC, also VMs).
// Same contract as the other encoders: NV12 D3D11 texture in, Annex B out, keyframes on request.
//
// mfplat.dll is delay-loaded (CMakeLists.txt): Windows N editions without the Media Feature
// Pack don't have it, and the engine must still start there.
#include <windows.h>

#include <codecapi.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>
#include <strmif.h>
#include <wmcodecdsp.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>

#include "core/log.h"
#include "core/win.h"
#include "encode/encoder.h"

namespace dm {
namespace {

constexpr auto kOutputTimeout = std::chrono::milliseconds(500);

// MFStartup once per process. Empty: Media Foundation works; otherwise why not.
const std::string& mf_startup_error() {
    static const std::string error = []() -> std::string {
        // Probe first: a delay-loaded call into a missing DLL would raise an exception.
        if (!LoadLibraryExW(L"mfplat.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
            return "Windows has no Media Foundation (a Windows N edition without the Media Feature Pack?)";
        // Media Foundation objects are free-threaded; keep the MTA alive so every thread may use them.
        CO_MTA_USAGE_COOKIE cookie{};
        CoIncrementMTAUsage(&cookie);
        if (const HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE); FAILED(hr))
            return "Media Foundation didn't start (" + hr_string(hr) + ")";
        return {};
    }();
    return error;
}

bool set_codec_value(ICodecAPI* api, const GUID& key, uint32_t value) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_UI4;
    v.ulVal = value;
    return SUCCEEDED(api->SetValue(&key, &v));
}

bool set_codec_bool(ICodecAPI* api, const GUID& key, bool value) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_BOOL;
    v.boolVal = value ? VARIANT_TRUE : VARIANT_FALSE;
    return SUCCEEDED(api->SetValue(&key, &v));
}

// NAL unit types in an Annex B buffer.
template <typename F>
void for_each_nal_type(const std::vector<uint8_t>& d, proto::Codec codec, F&& f) {
    for (size_t i = 0; i + 3 < d.size(); ++i) {
        if (d[i] != 0 || d[i + 1] != 0 || d[i + 2] != 1) continue;
        const uint8_t h = d[i + 3];
        f(codec == proto::Codec::H264 ? (h & 0x1F) : ((h >> 1) & 0x3F));
        i += 3;
    }
}

bool has_parameter_sets(const std::vector<uint8_t>& d, proto::Codec codec) {
    bool found = false;
    for_each_nal_type(d, codec, [&](int t) { found = found || (codec == proto::Codec::H264 ? t == 7 : t == 32 || t == 33); });
    return found;
}

bool has_idr(const std::vector<uint8_t>& d, proto::Codec codec) {
    bool found = false;
    for_each_nal_type(d, codec, [&](int t) { found = found || (codec == proto::Codec::H264 ? t == 5 : t >= 19 && t <= 21); });
    return found;
}

// Events of an asynchronous (hardware) MFT. Shared with the callback, which can outlive the encoder.
struct EventQueue {
    std::mutex mu;
    std::condition_variable cv;
    int need_input = 0, have_output = 0;
    HRESULT error = S_OK;
};

class EventPump final : public IMFAsyncCallback {
public:
    EventPump(ComPtr<IMFMediaEventGenerator> gen, std::shared_ptr<EventQueue> q) : gen_(std::move(gen)), q_(std::move(q)) {}
    HRESULT start() { return gen_->BeginGetEvent(this, nullptr); }

    STDMETHODIMP QueryInterface(REFIID riid, void** out) override {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMFAsyncCallback)) {
            *out = static_cast<IMFAsyncCallback*>(this);
            AddRef();
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG r = --refs_;
        if (!r) delete this;
        return r;
    }
    STDMETHODIMP GetParameters(DWORD*, DWORD*) override { return E_NOTIMPL; }
    STDMETHODIMP Invoke(IMFAsyncResult* result) override {
        ComPtr<IMFMediaEvent> ev;
        HRESULT hr = gen_->EndGetEvent(result, &ev);
        MediaEventType type = MEUnknown;
        if (SUCCEEDED(hr)) {
            ev->GetType(&type);
            HRESULT status = S_OK;
            ev->GetStatus(&status);
            if (FAILED(status)) hr = status;
        }
        // After Shutdown (MF_E_SHUTDOWN) or an error: stop listening; that also releases this
        // callback and, through gen_, the MFT.
        if (SUCCEEDED(hr) && type != MEError) hr = gen_->BeginGetEvent(this, nullptr);
        {
            std::lock_guard lock(q_->mu);
            if (FAILED(hr) || type == MEError)
                q_->error = FAILED(hr) ? hr : E_FAIL;
            else if (type == METransformNeedInput)
                ++q_->need_input;
            else if (type == METransformHaveOutput)
                ++q_->have_output;
        }
        q_->cv.notify_all();
        return S_OK;
    }

private:
    std::atomic<ULONG> refs_{1};
    ComPtr<IMFMediaEventGenerator> gen_;
    std::shared_ptr<EventQueue> q_;
};

class MfEncoder final : public IEncoder {
public:
    explicit MfEncoder(bool hardware) : hardware_(hardware) {}
    ~MfEncoder() override { release(); }
    const char* name() const override { return name_.c_str(); }
    bool software() const override { return !hardware_; }

    InitResult init(ID3D11Device* device, const EncoderConfig& cfg) override {
        cfg_ = cfg;
        if (const auto& why = mf_startup_error(); !why.empty()) return unsupported("no_encoder", why);
        if (cfg.codec != proto::Codec::H264 && (!hardware_ || cfg.codec != proto::Codec::HEVC))
            return unsupported("no_encoder", strprintf("Windows has no %s %s encoder", hardware_ ? "hardware" : "software",
                                                       codec_name(cfg.codec)));
        device_ = device;
        device_->GetImmediateContext(&ctx_);
        InitResult r = InitResult::Unsupported;
        if (!hardware_) {
            r = create_software();
            if (r == InitResult::Ok) r = configure();
        } else {
            const auto candidates = hardware_candidates();
            if (candidates.empty())
                return unsupported("no_encoder", strprintf("no Windows hardware %s encoder for this GPU", codec_name(cfg.codec)));
            // In Windows' order of preference; one that refuses to start may have a sibling that works.
            for (const auto& candidate : candidates) {
                release();
                r = create_hardware(candidate.Get());
                if (r == InitResult::Ok) r = configure();
                if (r != InitResult::Unsupported) break;
            }
        }
        if (r != InitResult::Ok) {
            release();
            return r;
        }
        DM_LOGI("%s: %s %ux%u@%u", name_.c_str(), codec_name(cfg.codec), cfg.width, cfg.height, cfg.fps);
        return InitResult::Ok;
    }

    bool encode(ID3D11Texture2D* nv12, bool force_keyframe, uint64_t frame_id, EncodedPacket& out) override {
        ComPtr<IMFSample> sample = hardware_ ? gpu_sample(nv12) : cpu_sample(nv12);
        if (!sample) return false;
        const LONGLONG duration = 10'000'000LL / std::max(1u, cfg_.fps);
        sample->SetSampleTime(static_cast<LONGLONG>(frame_id) * duration);
        sample->SetSampleDuration(duration);
        if (force_keyframe) set_codec_value(codec_api_.Get(), CODECAPI_AVEncVideoForceKeyFrame, 1);
        return async_ ? encode_async(sample.Get(), out) : encode_sync(sample.Get(), out);
    }

    bool set_bitrate(uint32_t kbps) override {
        cfg_.bitrate_kbps = kbps;
        if (!set_codec_value(codec_api_.Get(), CODECAPI_AVEncCommonMeanBitRate, kbps * 1000)) return false;
        set_codec_value(codec_api_.Get(), CODECAPI_AVEncCommonBufferSize, buffer_bits());  // best effort while streaming
        return true;
    }

private:
    // Fails for good only on reasons that can't change; a removed device or exhausted memory may
    // pass, so those are retried (like the other encoders).
    InitResult fail(HRESULT hr, const char* what) {
        DM_LOGW("%s: %s failed %s", hardware_ ? "MF" : "MF software", what, hr_string(hr).c_str());
        if (hr == E_OUTOFMEMORY || hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET ||
            FAILED(device_->GetDeviceRemovedReason()))
            return InitResult::Failed;
        return unsupported("no_encoder", strprintf("Windows %s %s encoder: %s failed (%s)", hardware_ ? "hardware" : "software",
                                                   codec_name(cfg_.codec), what, hr_string(hr).c_str()));
    }

    const GUID& subtype() const { return cfg_.codec == proto::Codec::HEVC ? MFVideoFormat_HEVC : MFVideoFormat_H264; }

    // Rate-control buffer (see configure()): one frame on hardware, a quarter second on the CPU.
    uint32_t buffer_bits() const {
        return hardware_ ? cfg_.bitrate_kbps * 1000 / std::max(1u, cfg_.fps) : cfg_.bitrate_kbps * 250;
    }

    // Ends the MFT and everything of this attempt (the event pump's pending callback gets MF_E_SHUTDOWN).
    void release() {
        ComPtr<IMFShutdown> shutdown;
        if (mft_ && async_ && SUCCEEDED(mft_.As(&shutdown))) shutdown->Shutdown();
        if (activate_) activate_->ShutdownObject();
        activate_.Reset();
        mft_.Reset();
        codec_api_.Reset();
        dxgi_manager_.Reset();
        input_.Reset();
        staging_.Reset();
        out_sample_.Reset();
        out_buffer_.Reset();
        events_.reset();
        async_ = provides_samples_ = false;
    }

    // The hardware encoder MFTs of the captured GPU (by adapter LUID), best first.
    std::vector<ComPtr<IMFActivate>> hardware_candidates() const {
        std::vector<ComPtr<IMFActivate>> out;
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC desc{};
        if (FAILED(device_.As(&dxgi)) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetDesc(&desc))) return out;
        ComPtr<IMFAttributes> filter;
        MFCreateAttributes(&filter, 1);
        filter->SetBlob(MFT_ENUM_ADAPTER_LUID, reinterpret_cast<const UINT8*>(&desc.AdapterLuid), sizeof(desc.AdapterLuid));
        const MFT_REGISTER_TYPE_INFO in{MFMediaType_Video, MFVideoFormat_NV12}, type{MFMediaType_Video, subtype()};
        IMFActivate** found = nullptr;
        UINT32 count = 0;
        if (SUCCEEDED(MFTEnum2(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, &in, &type,
                               filter.Get(), &found, &count))) {
            for (UINT32 i = 0; i < count; ++i) {
                out.emplace_back(found[i]);
                found[i]->Release();
            }
            CoTaskMemFree(found);
        }
        return out;
    }

    InitResult create_hardware(IMFActivate* activate) {
        activate_ = activate;
        wchar_t* friendly = nullptr;
        UINT32 len = 0;
        name_ = "Media Foundation";
        if (SUCCEEDED(activate->GetAllocatedString(MFT_FRIENDLY_NAME_Attribute, &friendly, &len))) {
            name_ += " (" + to_utf8(friendly) + ")";
            CoTaskMemFree(friendly);
        }
        HRESULT hr = activate->ActivateObject(IID_PPV_ARGS(&mft_));
        if (FAILED(hr)) return fail(hr, ("activating " + name_).c_str());

        ComPtr<IMFAttributes> attrs;
        if (FAILED(hr = mft_->GetAttributes(&attrs))) return fail(hr, "GetAttributes");
        async_ = MFGetAttributeUINT32(attrs.Get(), MF_TRANSFORM_ASYNC, FALSE) != FALSE;
        if (async_) attrs->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
        attrs->SetUINT32(MF_LOW_LATENCY, TRUE);

        // The MFT works on the capture device from its own threads.
        ComPtr<ID3D10Multithread> mt;
        if (SUCCEEDED(ctx_.As(&mt))) mt->SetMultithreadProtected(TRUE);
        UINT token = 0;
        if (FAILED(hr = MFCreateDXGIDeviceManager(&token, &dxgi_manager_))) return fail(hr, "MFCreateDXGIDeviceManager");
        if (FAILED(hr = dxgi_manager_->ResetDevice(device_.Get(), token))) return fail(hr, "IMFDXGIDeviceManager::ResetDevice");
        if (FAILED(hr = mft_->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, reinterpret_cast<ULONG_PTR>(dxgi_manager_.Get()))))
            return fail(hr, "MFT_MESSAGE_SET_D3D_MANAGER");

        // Our own input texture: the converter's output may lack the bind flags an encoder reads from.
        D3D11_TEXTURE2D_DESC td{cfg_.width, cfg_.height, 1, 1, DXGI_FORMAT_NV12, {1, 0}, D3D11_USAGE_DEFAULT,
                                D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_VIDEO_ENCODER, 0, 0};
        if (FAILED(device_->CreateTexture2D(&td, nullptr, &input_))) {
            td.BindFlags &= ~D3D11_BIND_VIDEO_ENCODER;
            if (FAILED(hr = device_->CreateTexture2D(&td, nullptr, &input_))) return fail(hr, "creating the input texture");
        }
        return InitResult::Ok;
    }

    InitResult create_software() {
        name_ = "Software (CPU)";
        HRESULT hr = CoCreateInstance(CLSID_MSH264EncoderMFT, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&mft_));
        if (FAILED(hr))
            return unsupported("no_encoder", "Windows' H.264 encoder is missing (" + hr_string(hr) +
                                                 "; a Windows N edition without the Media Feature Pack?)");
        // The frame comes back from the GPU through a staging texture.
        D3D11_TEXTURE2D_DESC td{cfg_.width, cfg_.height, 1, 1, DXGI_FORMAT_NV12, {1, 0}, D3D11_USAGE_STAGING, 0,
                                D3D11_CPU_ACCESS_READ, 0};
        if (FAILED(hr = device_->CreateTexture2D(&td, nullptr, &staging_))) return fail(hr, "creating the staging texture");
        return InitResult::Ok;
    }

    ComPtr<IMFMediaType> video_type(const GUID& sub, bool color) const {
        ComPtr<IMFMediaType> t;
        MFCreateMediaType(&t);
        t->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        t->SetGUID(MF_MT_SUBTYPE, sub);
        MFSetAttributeSize(t.Get(), MF_MT_FRAME_SIZE, cfg_.width, cfg_.height);
        MFSetAttributeRatio(t.Get(), MF_MT_FRAME_RATE, cfg_.fps, 1);
        MFSetAttributeRatio(t.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        t->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        if (color) {  // what the converter produces (BT.709, limited range), signalled in the stream
            t->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
            t->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
            t->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
            t->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        }
        return t;
    }

    InitResult configure() {
        HRESULT hr = mft_->GetStreamIDs(1, &in_id_, 1, &out_id_);
        if (hr == E_NOTIMPL) in_id_ = out_id_ = 0;
        else if (FAILED(hr)) return fail(hr, "GetStreamIDs");

        if (FAILED(hr = mft_.As(&codec_api_))) return fail(hr, "ICodecAPI");
        ICodecAPI* api = codec_api_.Get();
        // Encoders differ in what they support; one that refuses a setting still works.
        auto check = [&](const char* what, bool ok) {
            if (!ok) DM_LOGI("%s: doesn't take the %s setting", name_.c_str(), what);
        };
        // Before the media types: some encoders take these only then. Low latency: no B-frames,
        // one frame in, one out (without it Windows' CPU encoder holds frames back); keyframes
        // only on request.
        check("low-latency", set_codec_bool(api, CODECAPI_AVLowLatencyMode, true));
        check("CBR", set_codec_value(api, CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_CBR));
        check("bitrate", set_codec_value(api, CODECAPI_AVEncCommonMeanBitRate, cfg_.bitrate_kbps * 1000));
        // Hardware: a one-frame buffer like the other encoders, so no frame is much bigger than
        // the average. Windows' CPU encoder silently stops controlling the bitrate with one that
        // small (9x the target in tests/encoder_test.cpp's benchmark); a quarter second keeps it
        // near the target.
        check("buffer size", set_codec_value(api, CODECAPI_AVEncCommonBufferSize, buffer_bits()));
        check("B-frames", set_codec_value(api, CODECAPI_AVEncMPVDefaultBPictureCount, 0));
        check("GOP size", set_codec_value(api, CODECAPI_AVEncMPVGOPSize, 0xFFFF));
        if (!hardware_) check("speed", set_codec_value(api, CODECAPI_AVEncCommonQualityVsSpeed, 0));  // fastest

        // Output type first (encoders derive the input types from it).
        for (bool color : {true, false}) {
            ComPtr<IMFMediaType> type = video_type(subtype(), color);
            type->SetUINT32(MF_MT_AVG_BITRATE, cfg_.bitrate_kbps * 1000);
            type->SetUINT32(MF_MT_MPEG2_PROFILE, cfg_.codec == proto::Codec::HEVC ? eAVEncH265VProfile_Main_420_8
                                                                                     : eAVEncH264VProfile_High);
            if (SUCCEEDED(hr = mft_->SetOutputType(out_id_, type.Get(), 0))) break;
        }
        if (FAILED(hr)) return fail(hr, strprintf("SetOutputType %ux%u", cfg_.width, cfg_.height).c_str());
        for (bool color : {true, false})
            if (SUCCEEDED(hr = mft_->SetInputType(in_id_, video_type(MFVideoFormat_NV12, color).Get(), 0))) break;
        if (FAILED(hr)) return fail(hr, "SetInputType NV12");

        MFT_OUTPUT_STREAM_INFO info{};
        if (FAILED(hr = mft_->GetOutputStreamInfo(out_id_, &info))) return fail(hr, "GetOutputStreamInfo");
        provides_samples_ = info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES);
        output_size_ = std::max<DWORD>(info.cbSize, cfg_.width * cfg_.height * 3 / 2);

        if (async_) {
            ComPtr<IMFMediaEventGenerator> gen;
            if (FAILED(hr = mft_.As(&gen))) return fail(hr, "IMFMediaEventGenerator");
            events_ = std::make_shared<EventQueue>();
            auto* pump = new EventPump(gen, events_);
            hr = pump->start();
            pump->Release();  // the pending BeginGetEvent holds it
            if (FAILED(hr)) return fail(hr, "BeginGetEvent");
        }
        mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        if (FAILED(hr = mft_->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0))) return fail(hr, "START_OF_STREAM");
        return InitResult::Ok;
    }

    ComPtr<IMFSample> gpu_sample(ID3D11Texture2D* nv12) {
        ctx_->CopyResource(input_.Get(), nv12);
        ComPtr<IMFMediaBuffer> buf;
        ComPtr<IMFSample> sample;
        if (FAILED(MFCreateDXGISurfaceBuffer(__uuidof(ID3D11Texture2D), input_.Get(), 0, FALSE, &buf)) ||
            FAILED(MFCreateSample(&sample)) || FAILED(sample->AddBuffer(buf.Get())))
            return nullptr;
        ComPtr<IMF2DBuffer> b2;
        DWORD len = 0;
        if (SUCCEEDED(buf.As(&b2)) && SUCCEEDED(b2->GetContiguousLength(&len))) buf->SetCurrentLength(len);
        return sample;
    }

    ComPtr<IMFSample> cpu_sample(ID3D11Texture2D* nv12) {
        ctx_->CopyResource(staging_.Get(), nv12);
        D3D11_MAPPED_SUBRESOURCE m{};
        if (FAILED(ctx_->Map(staging_.Get(), 0, D3D11_MAP_READ, 0, &m))) return nullptr;
        const DWORD w = cfg_.width, h = cfg_.height, size = w * h * 3 / 2;
        ComPtr<IMFMediaBuffer> buf;
        BYTE* dst = nullptr;
        if (FAILED(MFCreateMemoryBuffer(size, &buf)) || FAILED(buf->Lock(&dst, nullptr, nullptr))) {
            ctx_->Unmap(staging_.Get(), 0);
            return nullptr;
        }
        // NV12 in a mapped texture: luma rows, then the interleaved chroma rows, both at RowPitch.
        const auto* src = static_cast<const uint8_t*>(m.pData);
        for (DWORD y = 0; y < h; ++y) memcpy(dst + y * w, src + y * m.RowPitch, w);
        for (DWORD y = 0; y < h / 2; ++y) memcpy(dst + (h + y) * w, src + (h + y) * m.RowPitch, w);
        buf->Unlock();
        ctx_->Unmap(staging_.Get(), 0);
        buf->SetCurrentLength(size);
        ComPtr<IMFSample> sample;
        if (FAILED(MFCreateSample(&sample)) || FAILED(sample->AddBuffer(buf.Get()))) return nullptr;
        return sample;
    }

    bool encode_sync(IMFSample* sample, EncodedPacket& out) {
        HRESULT hr = mft_->ProcessInput(in_id_, sample, 0);
        if (FAILED(hr)) {
            DM_LOGE("%s: ProcessInput failed %s", name_.c_str(), hr_string(hr).c_str());
            return false;
        }
        const Output r = take_output(out);
        if (r == Output::None) DM_LOGE("%s: no output for a frame", name_.c_str());
        return r == Output::Packet;
    }

    bool encode_async(IMFSample* sample, EncodedPacket& out) {
        std::unique_lock lock(events_->mu);
        const auto deadline = std::chrono::steady_clock::now() + kOutputTimeout;
        if (!events_->cv.wait_until(lock, deadline, [&] { return events_->need_input > 0 || FAILED(events_->error); }) ||
            FAILED(events_->error))
            return async_error("waiting to accept a frame");
        --events_->need_input;
        lock.unlock();
        if (const HRESULT hr = mft_->ProcessInput(in_id_, sample, 0); FAILED(hr)) {
            DM_LOGE("%s: ProcessInput failed %s", name_.c_str(), hr_string(hr).c_str());
            return false;
        }
        lock.lock();
        if (!events_->cv.wait_until(lock, deadline, [&] { return events_->have_output > 0 || FAILED(events_->error); }) ||
            FAILED(events_->error))
            return async_error("waiting for the encoded frame");
        --events_->have_output;
        lock.unlock();
        return take_output(out) == Output::Packet;
    }

    bool async_error(const char* what) {
        DM_LOGE("%s: %s: %s", name_.c_str(), what,
                FAILED(events_->error) ? hr_string(events_->error).c_str() : "timed out");
        return false;
    }

    enum class Output { Packet, None, Error };

    Output take_output(EncodedPacket& out) {
        for (int attempt = 0; attempt < 2; ++attempt) {
            MFT_OUTPUT_DATA_BUFFER ob{};
            ob.dwStreamID = out_id_;
            if (!provides_samples_) {
                // One buffer for every frame: the packet is copied out of it right away.
                if (!out_sample_) {
                    if (FAILED(MFCreateMemoryBuffer(output_size_, &out_buffer_)) || FAILED(MFCreateSample(&out_sample_)) ||
                        FAILED(out_sample_->AddBuffer(out_buffer_.Get()))) {
                        out_sample_.Reset();
                        return Output::Error;
                    }
                }
                out_buffer_->SetCurrentLength(0);
                ob.pSample = out_sample_.Get();
            }
            DWORD status = 0;
            const HRESULT hr = mft_->ProcessOutput(0, 1, &ob, &status);
            if (ob.pEvents) ob.pEvents->Release();
            ComPtr<IMFSample> sample;
            if (ob.pSample) sample = ob.pSample;
            if (provides_samples_ && ob.pSample) ob.pSample->Release();  // ours now (sample holds it)
            if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
                // The encoder settled its output format (some do at the first frame): accept it.
                ComPtr<IMFMediaType> type;
                if (FAILED(mft_->GetOutputAvailableType(out_id_, 0, &type)) ||
                    FAILED(mft_->SetOutputType(out_id_, type.Get(), 0)))
                    return Output::Error;
                continue;
            }
            if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) return Output::None;
            if (FAILED(hr) || !sample) {
                DM_LOGE("%s: ProcessOutput failed %s", name_.c_str(), hr_string(hr).c_str());
                return Output::Error;
            }
            return read_packet(sample.Get(), out) ? Output::Packet : Output::Error;
        }
        return Output::Error;
    }

    bool read_packet(IMFSample* sample, EncodedPacket& out) {
        ComPtr<IMFMediaBuffer> buf;
        BYTE* p = nullptr;
        DWORD len = 0;
        if (FAILED(sample->ConvertToContiguousBuffer(&buf)) || FAILED(buf->Lock(&p, nullptr, &len))) return false;
        out.data.assign(p, p + len);
        buf->Unlock();
        out.recovery = false;
        out.keyframe = MFGetAttributeUINT32(sample, MFSampleExtension_CleanPoint, FALSE) != FALSE ||
                       has_idr(out.data, cfg_.codec);
        // Devices configure their decoder from the parameter sets in keyframes: make sure they're there.
        if (out.keyframe && !has_parameter_sets(out.data, cfg_.codec)) {
            const std::vector<uint8_t> header = sequence_header();
            if (header.empty()) {
                DM_LOGE("%s: keyframe without parameter sets", name_.c_str());
                return false;
            }
            out.data.insert(out.data.begin(), header.begin(), header.end());
        }
        return true;
    }

    std::vector<uint8_t> sequence_header() const {
        ComPtr<IMFMediaType> type;
        UINT8* blob = nullptr;
        UINT32 size = 0;
        std::vector<uint8_t> header;
        if (SUCCEEDED(mft_->GetOutputCurrentType(out_id_, &type)) &&
            SUCCEEDED(type->GetAllocatedBlob(MF_MT_MPEG_SEQUENCE_HEADER, &blob, &size))) {
            if (size >= 4 && blob[0] == 0 && blob[1] == 0 && (blob[2] == 1 || (blob[2] == 0 && blob[3] == 1)))
                header.assign(blob, blob + size);  // Annex B, ready to prepend
            CoTaskMemFree(blob);
        }
        return header;
    }

    const bool hardware_;
    std::string name_ = "Media Foundation";
    EncoderConfig cfg_;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IMFActivate> activate_;  // hardware: what created mft_
    ComPtr<IMFTransform> mft_;
    ComPtr<ICodecAPI> codec_api_;
    ComPtr<IMFDXGIDeviceManager> dxgi_manager_;
    ComPtr<ID3D11Texture2D> input_;    // hardware: what the encoder reads
    ComPtr<ID3D11Texture2D> staging_;  // software: the frame on its way to the CPU
    ComPtr<IMFSample> out_sample_;     // for encoders that don't provide their own
    ComPtr<IMFMediaBuffer> out_buffer_;
    std::shared_ptr<EventQueue> events_;
    bool async_ = false, provides_samples_ = false;
    DWORD in_id_ = 0, out_id_ = 0, output_size_ = 0;
};

}  // namespace

std::unique_ptr<IEncoder> create_mf_hardware_encoder() { return std::make_unique<MfEncoder>(true); }
std::unique_ptr<IEncoder> create_software_encoder() { return std::make_unique<MfEncoder>(false); }

}  // namespace dm
