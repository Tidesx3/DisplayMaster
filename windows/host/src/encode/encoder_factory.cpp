#include <dxgi.h>

#include <atomic>

#include "core/log.h"
#include "core/win.h"
#include "encode/encoder.h"

namespace dm {
namespace {

constexpr UINT kVendorNvidia = 0x10DE;
constexpr UINT kVendorAmd = 0x1002;

UINT vendor_of(ID3D11Device* device) {
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc{};
    if (SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) && SUCCEEDED(dxgi->GetAdapter(&adapter)))
        adapter->GetDesc(&desc);
    return desc.VendorId;
}

}  // namespace

const char* codec_name(proto::Codec c) {
    switch (c) {
        case proto::Codec::H264: return "H.264";
        case proto::Codec::HEVC: return "HEVC";
        case proto::Codec::AV1: return "AV1";
    }
    return "?";
}

uint32_t nvenc_driver_api() {
    HMODULE lib = LoadLibraryW(L"nvEncodeAPI64.dll");
    if (!lib) return 0;
    uint32_t version = 0;
    using MaxVerFn = int(__stdcall*)(uint32_t*);  // NVENCSTATUS NvEncodeAPIGetMaxSupportedVersion(uint32_t*)
    auto max_ver = reinterpret_cast<MaxVerFn>(GetProcAddress(lib, "NvEncodeAPIGetMaxSupportedVersion"));
    if (!max_ver || max_ver(&version) != 0) version = 0;
    FreeLibrary(lib);
    return version;
}

NvencBuild choose_nvenc_build(uint32_t driver_api) {
    return driver_api >= kNvencCurrentApi ? NvencBuild::Current : NvencBuild::Compat;
}

std::unique_ptr<IEncoder> create_nvenc_encoder() {
    const uint32_t api = nvenc_driver_api();
    if (choose_nvenc_build(api) == NvencBuild::Current) return create_nvenc_current_encoder();
    static std::atomic<bool> logged{false};
    if (api && !logged.exchange(true))
        DM_LOGI("NVENC: driver supports API %u.%u (current build needs %u.%u) - using the compatibility build",
                api >> 4, api & 0xF, kNvencCurrentApi >> 4, kNvencCurrentApi & 0xF);
    return create_nvenc_compat_encoder();
}

std::unique_ptr<IEncoder> create_encoder(ID3D11Device* device, const EncoderConfig& cfg, EncoderBackend pref,
                                         EncoderAttempt* attempt) {
    using Backend = EncoderCandidate;
    const Backend nvenc{create_nvenc_encoder, kVendorNvidia, false},
        nvenc_compat{create_nvenc_compat_encoder, kVendorNvidia, false}, amf{create_amf_encoder, kVendorAmd, false},
        mf{create_mf_hardware_encoder, 0, true}, software{create_software_encoder, 0, true};
    const UINT vendor = vendor_of(device);
    std::vector<Backend> order;
    switch (pref) {
        case EncoderBackend::Nvenc: order = {nvenc}; break;
        case EncoderBackend::NvencCompat: order = {nvenc_compat}; break;
        case EncoderBackend::Amf: order = {amf}; break;
        case EncoderBackend::MfHardware: order = {mf}; break;
        case EncoderBackend::Software: order = {software}; break;
        case EncoderBackend::None: break;
        case EncoderBackend::Auto:
            // Encoders must run on the GPU that owns the captured texture.
            if (vendor == kVendorAmd)
                order = {amf, nvenc, mf, software};
            else
                order = {nvenc, amf, mf, software};
            break;
    }
    EncoderAttempt result;
    auto enc = create_encoder_from(device, vendor, cfg, order, pref == EncoderBackend::Auto, &result);
    if (enc) {
        if (attempt) *attempt = {};
        return enc;
    }
    if (pref == EncoderBackend::None)
        result.problem = {"no_encoder", "video encoding switched off (--encoder none)"};
    else if (result.problem.code.empty())
        result.problem = {"no_encoder", strprintf("no video encoder for this GPU (vendor %04X)", vendor)};
    if (result.permanent)
        DM_LOGE("No encoder for %s %ux%u on this GPU: %s", codec_name(cfg.codec), cfg.width, cfg.height,
                result.problem.detail.c_str());
    else
        DM_LOGE("No encoder for %s %ux%u on this GPU (for now)", codec_name(cfg.codec), cfg.width, cfg.height);
    if (attempt) *attempt = result;
    return nullptr;
}

std::unique_ptr<IEncoder> create_encoder_from(ID3D11Device* device, UINT vendor, const EncoderConfig& cfg,
                                              const std::vector<EncoderCandidate>& order, bool automatic,
                                              EncoderAttempt* attempt) {
    EncoderAttempt result;
    result.permanent = true;
    for (const auto& b : order) {
        // A vendor encoder that failed for now (sessions in use, GPU reset) gets retried rather
        // than replaced by a slower one for the whole session.
        if (b.fallback && automatic && !result.permanent) break;
        auto enc = b.make();
        const InitResult r = enc->init(device, cfg);
        if (r == InitResult::Ok) {
            if (enc->software() && automatic)
                DM_LOGW("Encoder: no hardware encoder for %s on this GPU - encoding on the CPU", codec_name(cfg.codec));
            DM_LOGI("Encoder: %s %s %ux%u@%u %u kbps", enc->name(), codec_name(cfg.codec), cfg.width, cfg.height,
                    cfg.fps, cfg.bitrate_kbps);
            if (attempt) *attempt = {};
            return enc;
        }
        // A backend can't run on another vendor's GPU, whatever it reported. (Vendor 0: unknown.)
        const bool other_vendor = b.vendor != 0 && vendor != 0 && vendor != b.vendor;
        if (other_vendor) continue;
        if (r == InitResult::Failed)
            result.permanent = false;
        else if (result.problem.code.empty())
            result.problem = enc->problem();
    }
    if (attempt) *attempt = result;
    return nullptr;
}

EncoderAttempt combine_attempts(const std::vector<EncoderAttempt>& attempts) {
    EncoderAttempt out;
    out.permanent = !attempts.empty();
    for (const auto& a : attempts) {
        if (!a.permanent) {
            out.permanent = false;
            continue;
        }
        // A too-old driver explains everything else; otherwise the first codec's reason.
        if (out.problem.code.empty() || (a.problem.code == "driver_too_old" && out.problem.code != "driver_too_old"))
            out.problem = a.problem;
    }
    if (!out.permanent) out.problem = {};
    return out;
}

uint32_t probe_encodable_codecs(ID3D11Device* device, EncoderBackend pref) {
    uint32_t mask = 0;
    for (auto c : {proto::Codec::H264, proto::Codec::HEVC, proto::Codec::AV1}) {
        EncoderConfig cfg{c, 1280, 720, 60, 5000};
        auto enc = create_encoder(device, cfg, pref);
        if (enc) mask |= proto::codec_bit(c);
    }
    return mask;
}

}  // namespace dm
