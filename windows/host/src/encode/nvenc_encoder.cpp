// NVIDIA NVENC via nvEncodeAPI64.dll (loaded at runtime; ships with the driver).
//
// Compiled twice: here against the current SDK header (third_party/nvenc), and from
// nvenc_encoder_compat.cpp (DM_NVENC_COMPAT) against SDK 11.1 (third_party/nvenc/v11) for
// drivers that don't support the current API. A driver accepts programs built for its API
// version or older, so the choice only depends on the driver (see create_nvenc_encoder).
#include <windows.h>

#include <algorithm>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/log.h"
#include "core/win.h"
#include "encode/encoder.h"

#ifdef DM_NVENC_COMPAT
#include "v11/nvEncodeAPI.h"
#define DM_NVENC_FACTORY create_nvenc_compat_encoder
#define DM_NVENC_NAME "NVENC (compatibility)"
static_assert(dm::nvenc_api(NVENCAPI_MAJOR_VERSION, NVENCAPI_MINOR_VERSION) == dm::kNvencCompatApi);
#else
#include "nvEncodeAPI.h"
#define DM_NVENC_FACTORY create_nvenc_current_encoder
#define DM_NVENC_NAME "NVENC"
static_assert(dm::nvenc_api(NVENCAPI_MAJOR_VERSION, NVENCAPI_MINOR_VERSION) == dm::kNvencCurrentApi);
#endif

// AV1 encoding arrived with SDK 12.0 (and Ada GPUs).
#define DM_NVENC_AV1 (NVENCAPI_MAJOR_VERSION >= 12)

namespace dm {
namespace {

// The driver's status as its name in nvEncodeAPI.h, for the log.
std::string status_name(NVENCSTATUS st) {
    const char* name = nullptr;
    switch (st) {
        case NV_ENC_ERR_NO_ENCODE_DEVICE: name = "NO_ENCODE_DEVICE"; break;
        case NV_ENC_ERR_UNSUPPORTED_DEVICE: name = "UNSUPPORTED_DEVICE"; break;
        case NV_ENC_ERR_DEVICE_NOT_EXIST: name = "DEVICE_NOT_EXIST, the graphics driver restarted"; break;
        case NV_ENC_ERR_OUT_OF_MEMORY: name = "OUT_OF_MEMORY, too little video memory or too many recordings/streams"; break;
        case NV_ENC_ERR_INCOMPATIBLE_CLIENT_KEY: name = "INCOMPATIBLE_CLIENT_KEY, too many recordings/streams at once"; break;
        case NV_ENC_ERR_INVALID_PARAM: name = "INVALID_PARAM"; break;
        case NV_ENC_ERR_INVALID_VERSION: name = "INVALID_VERSION, the driver is too old"; break;
        case NV_ENC_ERR_UNSUPPORTED_PARAM: name = "UNSUPPORTED_PARAM"; break;
        case NV_ENC_ERR_ENCODER_BUSY: name = "ENCODER_BUSY"; break;
        case NV_ENC_ERR_GENERIC: name = "GENERIC"; break;
        default: break;
    }
    return std::to_string(st) + (name ? std::string(" (") + name + ")" : "");
}

#if NVENCAPI_MAJOR_VERSION < 12
// SDK 11 takes plain ITU-T H.273 numbers here; later SDKs name them.
constexpr uint32_t NV_ENC_VUI_VIDEO_FORMAT_UNSPECIFIED = 5;
constexpr uint32_t NV_ENC_VUI_COLOR_PRIMARIES_BT709 = 1;
constexpr uint32_t NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709 = 1;
constexpr uint32_t NV_ENC_VUI_MATRIX_COEFFS_BT709 = 1;
#endif

class NvencEncoder final : public IEncoder {
public:
    ~NvencEncoder() override { shutdown(); }
    const char* name() const override { return DM_NVENC_NAME; }

    InitResult init(ID3D11Device* device, const EncoderConfig& cfg) override {
        cfg_ = cfg;
        lib_ = LoadLibraryW(L"nvEncodeAPI64.dll");
        if (!lib_) return unsupported("no_encoder", "no NVIDIA driver with NVENC (nvEncodeAPI64.dll not found)");
        using CreateFn = NVENCSTATUS(NVENCAPI*)(NV_ENCODE_API_FUNCTION_LIST*);
        using MaxVerFn = NVENCSTATUS(NVENCAPI*)(uint32_t*);
        auto create = reinterpret_cast<CreateFn>(GetProcAddress(lib_, "NvEncodeAPICreateInstance"));
        auto max_ver = reinterpret_cast<MaxVerFn>(GetProcAddress(lib_, "NvEncodeAPIGetMaxSupportedVersion"));
        if (!create || !max_ver) return unsupported("no_encoder", "nvEncodeAPI64.dll has no NVENC entry points");

        uint32_t driver_ver = 0;
        max_ver(&driver_ver);
        const uint32_t needed = nvenc_api(NVENCAPI_MAJOR_VERSION, NVENCAPI_MINOR_VERSION);
        if (driver_ver < needed) {
            DM_LOGW("NVENC: driver supports API %u.%u, this build needs %u.%u", driver_ver >> 4, driver_ver & 0xF,
                    NVENCAPI_MAJOR_VERSION, NVENCAPI_MINOR_VERSION);
#ifdef DM_NVENC_COMPAT
            const char* hint = " (NVIDIA driver 471.41 or newer)";
#else
            const char* hint = "";
#endif
            return unsupported("driver_too_old",
                               strprintf("NVIDIA driver supports NVENC API %u.%u, %u.%u or newer is needed%s",
                                         driver_ver >> 4, driver_ver & 0xF, NVENCAPI_MAJOR_VERSION,
                                         NVENCAPI_MINOR_VERSION, hint));
        }
        nv_.version = NV_ENCODE_API_FUNCTION_LIST_VER;
        if (const NVENCSTATUS st = create(&nv_); st != NV_ENC_SUCCESS)
            return unsupported("no_encoder", strprintf("NvEncodeAPICreateInstance failed (%d)", st));

        NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS sp{};
        sp.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
        sp.deviceType = NV_ENC_DEVICE_TYPE_DIRECTX;
        sp.device = device;
        sp.apiVersion = NVENCAPI_VERSION;
        if (const NVENCSTATUS st = nv_.nvEncOpenEncodeSessionEx(&sp, &enc_); st != NV_ENC_SUCCESS) {
            enc_ = nullptr;  // e.g. not an NVIDIA device, or every encoder session in use
            if (st == NV_ENC_ERR_NO_ENCODE_DEVICE || st == NV_ENC_ERR_UNSUPPORTED_DEVICE)
                return unsupported("no_encoder", strprintf("this GPU has no NVENC (error %d)", st));
            DM_LOGD("NVENC: opening an encode session failed: %s", status_name(st).c_str());
            return InitResult::Failed;
        }

        GUID codec_guid;
        switch (cfg.codec) {
            case proto::Codec::H264: codec_guid = NV_ENC_CODEC_H264_GUID; break;
            case proto::Codec::HEVC: codec_guid = NV_ENC_CODEC_HEVC_GUID; break;
#if DM_NVENC_AV1
            case proto::Codec::AV1: codec_guid = NV_ENC_CODEC_AV1_GUID; break;
#else
            case proto::Codec::AV1: return unsupported("no_encoder", "AV1 needs a current NVIDIA driver");
#endif
            default: return InitResult::Failed;
        }

        NV_ENC_PRESET_CONFIG preset{};
        preset.version = NV_ENC_PRESET_CONFIG_VER;
        preset.presetCfg.version = NV_ENC_CONFIG_VER;
        if (nv_.nvEncGetEncodePresetConfigEx(enc_, codec_guid, NV_ENC_PRESET_P1_GUID,
                                             NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY, &preset) != NV_ENC_SUCCESS) {
            DM_LOGW("NVENC: %s not supported", codec_name(cfg.codec));
            // Only final if the GPU doesn't offer the codec at all (HEVC on Kepler, AV1 before Ada).
            if (!offers_codec(codec_guid))
                return unsupported("no_encoder", strprintf("NVENC on this GPU can't encode %s", codec_name(cfg.codec)));
            return InitResult::Failed;
        }
        config_ = preset.presetCfg;
        // Reference frame invalidation (HEVC/AV1; H.264 decoders on Android cope badly with the
        // gaps it leaves). Needs a DPB deep enough to still hold the frame before a loss.
        NV_ENC_CAPS_PARAM caps{};
        caps.version = NV_ENC_CAPS_PARAM_VER;
        caps.capsToQuery = NV_ENC_CAPS_SUPPORT_REF_PIC_INVALIDATION;
        int rfi = 0;
        rfi_ = cfg.codec != proto::Codec::H264 &&
               nv_.nvEncGetEncodeCaps(enc_, codec_guid, &caps, &rfi) == NV_ENC_SUCCESS && rfi;
        config_.gopLength = NVENC_INFINITE_GOPLENGTH;  // keyframes only on request
        config_.frameIntervalP = 1;                    // no B-frames
        apply_rate_control(cfg.bitrate_kbps);

        switch (cfg.codec) {
            case proto::Codec::H264: {
                auto& h = config_.encodeCodecConfig.h264Config;
                h.idrPeriod = NVENC_INFINITE_GOPLENGTH;
                h.repeatSPSPPS = 1;
                set_vui(h.h264VUIParameters);
                break;
            }
            case proto::Codec::HEVC: {
                auto& h = config_.encodeCodecConfig.hevcConfig;
                h.idrPeriod = NVENC_INFINITE_GOPLENGTH;
                if (rfi_) h.maxNumRefFramesInDPB = kRfiDpb;
                h.repeatSPSPPS = 1;
                set_vui(h.hevcVUIParameters);
                break;
            }
#if DM_NVENC_AV1
            case proto::Codec::AV1: {
                auto& a = config_.encodeCodecConfig.av1Config;
                a.idrPeriod = NVENC_INFINITE_GOPLENGTH;
                if (rfi_) a.maxNumRefFramesInDPB = kRfiDpb;
                a.repeatSeqHdr = 1;
                a.chromaFormatIDC = 1;
                a.colorPrimaries = NV_ENC_VUI_COLOR_PRIMARIES_BT709;
                a.transferCharacteristics = NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709;
                a.matrixCoefficients = NV_ENC_VUI_MATRIX_COEFFS_BT709;
                a.colorRange = 0;
                break;
            }
#endif
            default: break;
        }

        init_params_ = {};
        init_params_.version = NV_ENC_INITIALIZE_PARAMS_VER;
        init_params_.encodeGUID = codec_guid;
        init_params_.presetGUID = NV_ENC_PRESET_P1_GUID;
        init_params_.tuningInfo = NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY;
        init_params_.encodeWidth = init_params_.darWidth = init_params_.maxEncodeWidth = cfg.width;
        init_params_.encodeHeight = init_params_.darHeight = init_params_.maxEncodeHeight = cfg.height;
        init_params_.frameRateNum = cfg.fps;
        init_params_.frameRateDen = 1;
        init_params_.enablePTD = 1;
        init_params_.encodeConfig = &config_;
        NVENCSTATUS st = nv_.nvEncInitializeEncoder(enc_, &init_params_);
        if (st != NV_ENC_SUCCESS) {
            DM_LOGW("NVENC: nvEncInitializeEncoder(%s %ux%u) failed: %s", codec_name(cfg.codec), cfg.width,
                    cfg.height, status_name(st).c_str());
            return InitResult::Failed;
        }

        NV_ENC_CREATE_BITSTREAM_BUFFER bb{};
        bb.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
        if (nv_.nvEncCreateBitstreamBuffer(enc_, &bb) != NV_ENC_SUCCESS) return InitResult::Failed;
        bitstream_ = bb.bitstreamBuffer;
        return InitResult::Ok;
    }

    bool encode(ID3D11Texture2D* nv12, bool force_keyframe, uint64_t frame_id, EncodedPacket& out) override {
        NV_ENC_REGISTERED_PTR reg = registered(nv12);
        if (!reg) return false;
        NV_ENC_MAP_INPUT_RESOURCE map{};
        map.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
        map.registeredResource = reg;
        if (nv_.nvEncMapInputResource(enc_, &map) != NV_ENC_SUCCESS) return false;

        NV_ENC_PIC_PARAMS pic{};
        pic.version = NV_ENC_PIC_PARAMS_VER;
        pic.inputWidth = cfg_.width;
        pic.inputHeight = cfg_.height;
        pic.inputBuffer = map.mappedResource;
        pic.bufferFmt = map.mappedBufferFmt;
        pic.outputBitstream = bitstream_;
        pic.pictureStruct = NV_ENC_PIC_STRUCT_FRAME;
        pic.inputTimeStamp = frame_id;  // invalidate() names frames by this
        if (force_keyframe) pic.encodePicFlags = NV_ENC_PIC_FLAG_FORCEIDR | NV_ENC_PIC_FLAG_OUTPUT_SPSPPS;

        NVENCSTATUS st = nv_.nvEncEncodePicture(enc_, &pic);
        bool ok = st == NV_ENC_SUCCESS;
        if (ok) {
            NV_ENC_LOCK_BITSTREAM lock{};
            lock.version = NV_ENC_LOCK_BITSTREAM_VER;
            lock.outputBitstream = bitstream_;
            ok = nv_.nvEncLockBitstream(enc_, &lock) == NV_ENC_SUCCESS;
            if (ok) {
                const auto* p = static_cast<const uint8_t*>(lock.bitstreamBufferPtr);
                out.data.assign(p, p + lock.bitstreamSizeInBytes);
                out.keyframe = lock.pictureType == NV_ENC_PIC_TYPE_IDR || lock.pictureType == NV_ENC_PIC_TYPE_I;
                out.recovery = std::exchange(recovery_pending_, false) && !out.keyframe;
                last_id_ = frame_id;
                encoded_any_ = true;
                nv_.nvEncUnlockBitstream(enc_, bitstream_);
            }
        } else {
            DM_LOGE("NVENC: encoding a frame failed: %s", status_name(st).c_str());
        }
        nv_.nvEncUnmapInputResource(enc_, map.mappedResource);
        return ok;
    }

    bool invalidate(uint64_t first, uint64_t last) override {
        if (!rfi_ || !encoded_any_ || last > last_id_ || first > last) return false;
        // The frame before the loss must still be in the DPB (the last kRfiDpb frames).
        if (first == 0 || last_id_ - (first - 1) >= kRfiDpb) return false;
        for (uint64_t id = first; id <= last; ++id)
            if (nv_.nvEncInvalidateRefFrames(enc_, id) != NV_ENC_SUCCESS) return false;
        recovery_pending_ = true;
        return true;
    }

    bool set_bitrate(uint32_t kbps) override {
        apply_rate_control(kbps);
        NV_ENC_RECONFIGURE_PARAMS rp{};
        rp.version = NV_ENC_RECONFIGURE_PARAMS_VER;
        rp.reInitEncodeParams = init_params_;
        rp.reInitEncodeParams.encodeConfig = &config_;
        return nv_.nvEncReconfigureEncoder(enc_, &rp) == NV_ENC_SUCCESS;
    }

private:
    // Does the GPU offer this codec at all? True when it can't be told.
    bool offers_codec(const GUID& codec) {
        uint32_t count = 0;
        if (nv_.nvEncGetEncodeGUIDCount(enc_, &count) != NV_ENC_SUCCESS || count == 0) return true;
        std::vector<GUID> guids(count);
        if (nv_.nvEncGetEncodeGUIDs(enc_, guids.data(), count, &count) != NV_ENC_SUCCESS) return true;
        for (uint32_t i = 0; i < count; ++i)
            if (IsEqualGUID(guids[i], codec)) return true;
        return false;
    }

    void apply_rate_control(uint32_t kbps) {
        auto& rc = config_.rcParams;
        rc.rateControlMode = NV_ENC_PARAMS_RC_CBR;
        rc.averageBitRate = kbps * 1000;
        rc.maxBitRate = kbps * 1000;
        // One frame of VBV: keeps every frame close to the average size, so no
        // frame takes much longer than a frame interval to transmit.
        rc.vbvBufferSize = rc.vbvInitialDelay = kbps * 1000 / std::max(1u, cfg_.fps);
        rc.enableAQ = 1;
    }

    static void set_vui(NV_ENC_CONFIG_H264_VUI_PARAMETERS& v) {
        v.videoSignalTypePresentFlag = 1;
        v.videoFormat = NV_ENC_VUI_VIDEO_FORMAT_UNSPECIFIED;
        v.videoFullRangeFlag = 0;
        v.colourDescriptionPresentFlag = 1;
        v.colourPrimaries = NV_ENC_VUI_COLOR_PRIMARIES_BT709;
        v.transferCharacteristics = NV_ENC_VUI_TRANSFER_CHARACTERISTIC_BT709;
        v.colourMatrix = NV_ENC_VUI_MATRIX_COEFFS_BT709;
    }

    NV_ENC_REGISTERED_PTR registered(ID3D11Texture2D* tex) {
        auto it = regs_.find(tex);
        if (it != regs_.end()) return it->second;
        NV_ENC_REGISTER_RESOURCE r{};
        r.version = NV_ENC_REGISTER_RESOURCE_VER;
        r.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
        r.width = cfg_.width;
        r.height = cfg_.height;
        r.resourceToRegister = tex;
        r.bufferFormat = NV_ENC_BUFFER_FORMAT_NV12;
        r.bufferUsage = NV_ENC_INPUT_IMAGE;
        if (nv_.nvEncRegisterResource(enc_, &r) != NV_ENC_SUCCESS) {
            DM_LOGE("NVENC: register resource failed");
            return nullptr;
        }
        regs_[tex] = r.registeredResource;
        return r.registeredResource;
    }

    void shutdown() {
        if (enc_) {
            for (auto& [tex, reg] : regs_) nv_.nvEncUnregisterResource(enc_, reg);
            if (bitstream_) nv_.nvEncDestroyBitstreamBuffer(enc_, bitstream_);
            nv_.nvEncDestroyEncoder(enc_);
            enc_ = nullptr;
        }
        if (lib_) FreeLibrary(lib_);
        lib_ = nullptr;
    }

    HMODULE lib_ = nullptr;
    NV_ENCODE_API_FUNCTION_LIST nv_{};
    void* enc_ = nullptr;
    NV_ENC_OUTPUT_PTR bitstream_ = nullptr;
    NV_ENC_CONFIG config_{};
    NV_ENC_INITIALIZE_PARAMS init_params_{};
    EncoderConfig cfg_;
    std::unordered_map<ID3D11Texture2D*, NV_ENC_REGISTERED_PTR> regs_;
    static constexpr uint32_t kRfiDpb = 8;
    bool rfi_ = false;
    bool recovery_pending_ = false;
    bool encoded_any_ = false;
    uint64_t last_id_ = 0;
};

}  // namespace

std::unique_ptr<IEncoder> DM_NVENC_FACTORY() { return std::make_unique<NvencEncoder>(); }

}  // namespace dm
