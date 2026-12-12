#include <gtest/gtest.h>

#include <d3d11.h>
#include <dxgi.h>

#include <algorithm>
#include <cstdio>

#include "core/win.h"
#include "encode/encoder.h"

using namespace dm;

TEST(NvencBuild, CurrentWheneverTheDriverSupportsIt) {
    EXPECT_EQ(nvenc_api(13, 1), 0xD1u);
    EXPECT_EQ(choose_nvenc_build(kNvencCurrentApi), NvencBuild::Current);
    EXPECT_EQ(choose_nvenc_build(nvenc_api(13, 2)), NvencBuild::Current);
    EXPECT_EQ(choose_nvenc_build(nvenc_api(14, 0)), NvencBuild::Current);
}

TEST(NvencBuild, CompatibilityForOlderDrivers) {
    EXPECT_EQ(choose_nvenc_build(nvenc_api(13, 0)), NvencBuild::Compat);  // R570-R609
    EXPECT_EQ(choose_nvenc_build(nvenc_api(12, 2)), NvencBuild::Compat);
    EXPECT_EQ(choose_nvenc_build(nvenc_api(11, 1)), NvencBuild::Compat);  // GT 730 on 475.14
    // Too old even for it, or no NVIDIA driver: the compatibility build reports that itself.
    EXPECT_EQ(choose_nvenc_build(nvenc_api(9, 0)), NvencBuild::Compat);
    EXPECT_EQ(choose_nvenc_build(0), NvencBuild::Compat);
}

namespace {
EncoderAttempt permanent(const char* code, const char* detail) { return {true, {code, detail}}; }
}  // namespace

TEST(EncoderAttempts, FinalOnlyWhenEveryCodecIsUnsupported) {
    EXPECT_FALSE(combine_attempts({}).permanent);  // nothing tried: not a verdict
    EXPECT_FALSE(combine_attempts({EncoderAttempt{}}).permanent);
    // One codec that may still work later (session limit, GPU reset) keeps the retries.
    EXPECT_FALSE(combine_attempts({permanent("no_encoder", "a"), EncoderAttempt{}, permanent("no_encoder", "c")}).permanent);

    const auto all = combine_attempts({permanent("no_encoder", "HEVC"), permanent("no_encoder", "H.264")});
    EXPECT_TRUE(all.permanent);
    EXPECT_EQ(all.problem.detail, "HEVC");  // the preferred codec's reason
}

TEST(EncoderAttempts, TooOldDriverExplainsTheRest) {
    const auto all = combine_attempts(
        {permanent("no_encoder", "AV1 needs a current NVIDIA driver"), permanent("driver_too_old", "API 9.0")});
    EXPECT_TRUE(all.permanent);
    EXPECT_EQ(all.problem.code, "driver_too_old");
}

namespace {
// The software rasterizer: a GPU with neither NVENC nor AMF, on every machine.
ComPtr<ID3D11Device> warp_device() {
    ComPtr<ID3D11Device> dev;
    D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, nullptr);
    return dev;
}
}  // namespace

TEST(CreateEncoder, GpuWithoutHardwareEncoderUsesTheCpu) {
    auto dev = warp_device();
    ASSERT_TRUE(dev);
    EncoderAttempt attempt;
    auto enc = create_encoder(dev.Get(), {proto::Codec::H264, 1280, 720, 60, 5000}, EncoderBackend::Auto, &attempt);
    ASSERT_TRUE(enc);
    EXPECT_TRUE(enc->software());
}

TEST(CreateEncoder, NoEncoderForTheCodecIsFinal) {
    // No hardware encoder on this GPU, and Windows has no HEVC encoder for the CPU.
    auto dev = warp_device();
    ASSERT_TRUE(dev);
    EncoderAttempt attempt;
    EXPECT_EQ(create_encoder(dev.Get(), {proto::Codec::HEVC, 1280, 720, 60, 5000}, EncoderBackend::Auto, &attempt),
              nullptr);
    EXPECT_TRUE(attempt.permanent);
    EXPECT_EQ(attempt.problem.code, "no_encoder");
    EXPECT_FALSE(attempt.problem.detail.empty());
}

TEST(CreateEncoder, VendorEncoderOnAnotherGpuIsFinal) {
    auto dev = warp_device();
    ASSERT_TRUE(dev);
    EncoderAttempt attempt;
    EXPECT_EQ(create_encoder(dev.Get(), {proto::Codec::H264, 1280, 720, 60, 5000}, EncoderBackend::Nvenc, &attempt),
              nullptr);
    EXPECT_TRUE(attempt.permanent);
}

namespace {
class FakeEncoder final : public IEncoder {
public:
    FakeEncoder(InitResult result, bool software) : result_(result), software_(software) {}
    const char* name() const override { return "fake"; }
    InitResult init(ID3D11Device*, const EncoderConfig&) override {
        return result_ == InitResult::Unsupported ? unsupported("no_encoder", "fake") : result_;
    }
    bool encode(ID3D11Texture2D*, bool, uint64_t, EncodedPacket&) override { return false; }
    bool set_bitrate(uint32_t) override { return true; }
    bool software() const override { return software_; }

private:
    InitResult result_;
    bool software_;
};
int cpu_encoders_made = 0;
std::unique_ptr<IEncoder> vendor_unsupported() { return std::make_unique<FakeEncoder>(InitResult::Unsupported, false); }
std::unique_ptr<IEncoder> vendor_failed() { return std::make_unique<FakeEncoder>(InitResult::Failed, false); }
std::unique_ptr<IEncoder> cpu_encoder() {
    ++cpu_encoders_made;
    return std::make_unique<FakeEncoder>(InitResult::Ok, true);
}
constexpr UINT kNvidia = 0x10DE, kIntel = 0x8086;
const EncoderConfig kCfg{proto::Codec::H264, 1920, 1080, 60, 20000};
}  // namespace

TEST(EncoderFallback, WhenTheVendorEncoderCanNeverWork) {
    // NVENC can't run here (driver too old, a GPU without NVENC): the CPU takes over.
    EncoderAttempt attempt;
    auto enc = create_encoder_from(nullptr, kNvidia, kCfg, {{vendor_unsupported, kNvidia, false}, {cpu_encoder, 0, true}},
                                   true, &attempt);
    ASSERT_TRUE(enc);
    EXPECT_TRUE(enc->software());
}

TEST(EncoderFallback, NeverForAFailureThatMayPass) {
    // NVENC failed for now (all sessions in use, GPU reset): retried later, not replaced by the
    // CPU for the whole session.
    cpu_encoders_made = 0;
    EncoderAttempt attempt;
    auto enc = create_encoder_from(nullptr, kNvidia, kCfg, {{vendor_failed, kNvidia, false}, {cpu_encoder, 0, true}},
                                   true, &attempt);
    EXPECT_EQ(enc, nullptr);
    EXPECT_FALSE(attempt.permanent);
    EXPECT_EQ(cpu_encoders_made, 0);
}

TEST(EncoderFallback, OtherVendorsEncodersDontCount) {
    // On an Intel GPU, NVENC and AMF fail whichever way: that's no reason to wait for them.
    EncoderAttempt attempt;
    auto enc = create_encoder_from(nullptr, kIntel, kCfg,
                                   {{vendor_failed, kNvidia, false}, {vendor_failed, 0x1002, false}, {cpu_encoder, 0, true}},
                                   true, &attempt);
    ASSERT_TRUE(enc);
    EXPECT_TRUE(enc->software());
}

namespace {
// NAL unit types (H.264) in an Annex B packet.
std::vector<int> nal_types(const std::vector<uint8_t>& d) {
    std::vector<int> types;
    for (size_t i = 0; i + 3 < d.size(); ++i)
        if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1) types.push_back(d[i + 3] & 0x1F);
    return types;
}
bool contains(const std::vector<int>& v, int x) { return std::find(v.begin(), v.end(), x) != v.end(); }

// An NV12 frame of scrolling "text": dark glyph-sized blocks on white, `scroll` rows further down.
ComPtr<ID3D11Texture2D> text_frame(ID3D11Device* dev, uint32_t w, uint32_t h, uint32_t scroll) {
    std::vector<uint8_t> nv12(w * h * 3 / 2, 128);
    for (uint32_t y = 0; y < h; ++y) {
        const uint32_t row = y + scroll, line = row / 14, in_line = row % 14;
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t glyph = x / 7, bits = (line * 2654435761u) ^ (glyph * 40503u);
            const bool ink = in_line >= 2 && in_line < 12 && (x % 7) < 5 && ((bits >> ((in_line + x % 7) % 16)) & 1) &&
                             (glyph + line) % 11 != 0;  // word gaps
            nv12[y * w + x] = ink ? 30 : 235;
        }
    }
    D3D11_TEXTURE2D_DESC td{w, h, 1, 1, DXGI_FORMAT_NV12, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
    D3D11_SUBRESOURCE_DATA init{nv12.data(), w, 0};
    ComPtr<ID3D11Texture2D> tex;
    dev->CreateTexture2D(&td, &init, &tex);
    return tex;
}
}  // namespace

TEST(SoftwareEncoder, KeyframesCarryParameterSetsAndComeOnRequest) {
    auto dev = warp_device();
    ASSERT_TRUE(dev);
    auto enc = create_software_encoder();
    ASSERT_EQ(enc->init(dev.Get(), {proto::Codec::H264, 640, 360, 30, 2000}), InitResult::Ok);
    for (uint32_t i = 0; i < 10; ++i) {
        auto tex = text_frame(dev.Get(), 640, 360, i * 5);
        ASSERT_TRUE(tex);
        EncodedPacket pkt;
        ASSERT_TRUE(enc->encode(tex.Get(), i == 6, i, pkt)) << "frame " << i;
        ASSERT_GE(pkt.data.size(), 4u);
        EXPECT_TRUE(pkt.data[0] == 0 && pkt.data[1] == 0 && (pkt.data[2] == 1 || pkt.data[3] == 1)) << "not Annex B";
        const auto types = nal_types(pkt.data);
        const bool key = i == 0 || i == 6;  // the first frame, and the one asked for
        EXPECT_EQ(pkt.keyframe, key) << "frame " << i;
        EXPECT_EQ(contains(types, 5), key) << "IDR, frame " << i;
        if (key) EXPECT_TRUE(contains(types, 7) && contains(types, 8)) << "SPS/PPS, frame " << i;
    }
    EXPECT_TRUE(enc->set_bitrate(1000));
}

// Speed of the CPU encoder with demanding content (a document scrolling every frame) on the
// first GPU: what the pipeline's limits for software encoding are based on.
// Run: dm_host_tests --gtest_also_run_disabled_tests --gtest_filter=*SoftwareEncoderSpeed*
TEST(Benchmark, DISABLED_SoftwareEncoderSpeed) {
    ComPtr<IDXGIFactory1> factory;
    ComPtr<IDXGIAdapter1> adapter;
    ASSERT_TRUE(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) && SUCCEEDED(factory->EnumAdapters1(0, &adapter)));
    ComPtr<ID3D11Device> dev;
    ASSERT_TRUE(SUCCEEDED(D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_VIDEO_SUPPORT,
                                            nullptr, 0, D3D11_SDK_VERSION, &dev, nullptr, nullptr)));
    struct Size {
        uint32_t w, h;
    };
    for (const Size s : {Size{1280, 800}, Size{1600, 1000}, Size{1920, 1080}, Size{1920, 1200}, Size{2560, 1600}, Size{2800, 1752}}) {
        constexpr uint32_t kFrames = 60, kSeconds = 3;  // 60 different frames, looped for 3 s at 60 fps
        std::vector<ComPtr<ID3D11Texture2D>> frames;
        for (uint32_t i = 0; i < kFrames; ++i) frames.push_back(text_frame(dev.Get(), s.w, s.h, i * 13));
        const uint32_t kbps = std::min(60000u, s.w * s.h * 60 * 9 / 100000);  // like the pipeline over Wi-Fi
        struct Candidate {
            const char* name;
            std::unique_ptr<IEncoder> (*make)();
        };
        for (const Candidate c : {Candidate{"software", create_software_encoder}, Candidate{"mf", create_mf_hardware_encoder},
                                  Candidate{"nvenc", create_nvenc_encoder}}) {
            auto enc = c.make();
            if (enc->init(dev.Get(), {proto::Codec::H264, s.w, s.h, 60, kbps}) != InitResult::Ok) continue;
            uint64_t total = 0, worst = 0, bytes = 0, biggest = 0;
            for (uint32_t i = 0; i < kFrames * kSeconds; ++i) {
                EncodedPacket pkt;
                const uint64_t t0 = now_us();
                ASSERT_TRUE(enc->encode(frames[i % kFrames].Get(), i == 0, i, pkt));
                const uint64_t dt = now_us() - t0;
                if (i) total += dt, worst = std::max(worst, dt), biggest = std::max<uint64_t>(biggest, pkt.data.size());
                bytes += pkt.data.size();
            }
            printf("  %-8s %ux%u  avg %5.1f ms  max %5.1f ms   %6.1f Mbit/s (target %5.1f), biggest frame %4llu KB\n",
                   c.name, s.w, s.h, total / 1000.0 / (kFrames * kSeconds - 1), worst / 1000.0, bytes * 8.0 / (kSeconds * 1e6), kbps / 1000.0,
                   biggest / 1024);
        }
    }
}

TEST(CreateEncoder, NoneIsFinal) {
    auto dev = warp_device();
    ASSERT_TRUE(dev);
    EncoderAttempt attempt;
    EXPECT_EQ(create_encoder(dev.Get(), {proto::Codec::HEVC, 1280, 720, 60, 5000}, EncoderBackend::None, &attempt),
              nullptr);
    EXPECT_TRUE(attempt.permanent);
    EXPECT_EQ(attempt.problem.code, "no_encoder");
}
