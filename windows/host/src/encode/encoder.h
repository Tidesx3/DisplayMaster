// Hardware video encoders fed with NV12 D3D11 textures.
#pragma once

#include <d3d11.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "dm/protocol.h"

namespace dm {

struct EncoderConfig {
    proto::Codec codec = proto::Codec::HEVC;
    uint32_t width = 0, height = 0;
    uint32_t fps = 60;
    uint32_t bitrate_kbps = 50000;
};

struct EncodedPacket {
    std::vector<uint8_t> data;  // Annex B (H.264/HEVC) or low-overhead OBUs (AV1)
    bool keyframe = false;
    bool recovery = false;  // first frame after invalidate(): refers only to frames before the loss
};

// Why an encoder didn't start.
//   Unsupported: never on this GPU and driver (no encoder library, driver too old, another
//                vendor's GPU, codec not offered). Trying again can't help.
//   Failed:      may work on a later try (all encoder sessions in use, GPU reset, out of
//                memory, a size the encoder refuses). The session retries as before.
enum class InitResult { Ok, Unsupported, Failed };

// What the user is told when no encoder can start. `code` is stable (the PC app translates
// by it): "driver_too_old" (NVIDIA driver older than NVENC API 11.1) or "no_encoder".
struct EncoderProblem {
    std::string code;
    std::string detail;  // English, technical: "NVIDIA driver supports NVENC API 9.0"
};

class IEncoder {
public:
    virtual ~IEncoder() = default;
    virtual const char* name() const = 0;
    virtual InitResult init(ID3D11Device* device, const EncoderConfig& cfg) = 0;
    // After init() returned Unsupported: why.
    const EncoderProblem& problem() const { return problem_; }
    // Synchronous: returns once the packet for this frame is available. `frame_id`: the
    // session's frame number (what invalidate() refers to).
    virtual bool encode(ID3D11Texture2D* nv12, bool force_keyframe, uint64_t frame_id, EncodedPacket& out) = 0;
    virtual bool set_bitrate(uint32_t kbps) = 0;
    // Encodes on the CPU: the pipeline keeps size and frame rate within what a CPU manages.
    virtual bool software() const { return false; }
    // Reference frame invalidation: frames first..last never reached the device, so the next
    // frame must not refer to them (it becomes a recovery frame). False if unsupported or the
    // frames are too old to still be referenced - send a keyframe instead.
    virtual bool invalidate(uint64_t first, uint64_t last) {
        (void)first;
        (void)last;
        return false;
    }

protected:
    InitResult unsupported(std::string code, std::string detail) {
        problem_ = {std::move(code), std::move(detail)};
        return InitResult::Unsupported;
    }
    EncoderProblem problem_;
};

// NvencCompat: the NVENC build for older drivers, forced (tests on a current driver).
// MfHardware / Software: the Media Foundation encoders, forced (tests on NVIDIA/AMD PCs).
// None: no encoder at all (tests of the "no encoder" path).
enum class EncoderBackend { Auto, Nvenc, Amf, NvencCompat, MfHardware, Software, None };

// NVENC comes in two builds of the same code: against the current SDK (13.1) and against
// SDK 11.1 for older drivers (GTX 900/1000 on their last driver, Kepler cards like the GT 730,
// any NVIDIA card whose driver predates 13.1). create_nvenc_encoder() picks by the driver's
// NVENC API version: the current build whenever the driver supports it.
std::unique_ptr<IEncoder> create_nvenc_encoder();
std::unique_ptr<IEncoder> create_nvenc_current_encoder();
std::unique_ptr<IEncoder> create_nvenc_compat_encoder();
std::unique_ptr<IEncoder> create_amf_encoder();
// Windows Media Foundation (mf_encoder.cpp): the GPU's encoder through Windows (Intel Quick
// Sync and others; H.264, HEVC), and Microsoft's H.264 encoder on the CPU.
std::unique_ptr<IEncoder> create_mf_hardware_encoder();
std::unique_ptr<IEncoder> create_software_encoder();

// NVENC API versions as the driver reports them: (major << 4) | minor.
constexpr uint32_t nvenc_api(uint32_t major, uint32_t minor) { return (major << 4) | minor; }
constexpr uint32_t kNvencCurrentApi = nvenc_api(13, 1);  // third_party/nvenc/nvEncodeAPI.h
constexpr uint32_t kNvencCompatApi = nvenc_api(11, 1);   // third_party/nvenc/v11/nvEncodeAPI.h
// The driver's highest NVENC API version; 0 without an NVIDIA driver.
uint32_t nvenc_driver_api();
enum class NvencBuild { Current, Compat };
// Current when the driver supports it; Compat otherwise (it reports a too-old driver itself).
NvencBuild choose_nvenc_build(uint32_t driver_api);

// Outcome of trying every backend for one codec.
struct EncoderAttempt {
    bool permanent = false;  // every backend said Unsupported
    EncoderProblem problem;  // the most telling reason (when permanent)
};

// Picks the backend matching the device's GPU vendor (NVENC on NVIDIA, AMF on AMD), falling
// back to the other if init fails. Only when neither can ever work on this GPU (not after a
// failure that a retry may fix): the GPU's encoder through Windows, then the CPU.
// Returns null if none works; `attempt` then says whether that is final for this GPU.
std::unique_ptr<IEncoder> create_encoder(ID3D11Device* device, const EncoderConfig& cfg, EncoderBackend pref,
                                         EncoderAttempt* attempt = nullptr);

// The trial loop of create_encoder over an explicit backend order (exposed for tests).
struct EncoderCandidate {
    std::unique_ptr<IEncoder> (*make)();
    UINT vendor;    // the only GPU vendor it can run on (0: any)
    bool fallback;  // Media Foundation: in automatic mode only once the ones before can never work
};
std::unique_ptr<IEncoder> create_encoder_from(ID3D11Device* device, UINT vendor, const EncoderConfig& cfg,
                                              const std::vector<EncoderCandidate>& order, bool automatic,
                                              EncoderAttempt* attempt);

// Combines the attempts of several codecs: permanent only if every one was. Exposed for tests.
EncoderAttempt combine_attempts(const std::vector<EncoderAttempt>& attempts);

// Which codecs can the device's GPU encode? (probed by trial init at 1280x720)
uint32_t probe_encodable_codecs(ID3D11Device* device, EncoderBackend pref);

const char* codec_name(proto::Codec c);

}  // namespace dm
