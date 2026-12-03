#include <gtest/gtest.h>

#include <d3d11.h>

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

TEST(CreateEncoder, GpuWithoutEncoderIsFinal) {
    auto dev = warp_device();
    ASSERT_TRUE(dev);
    EncoderAttempt attempt;
    EXPECT_EQ(create_encoder(dev.Get(), {proto::Codec::H264, 1280, 720, 60, 5000}, EncoderBackend::Auto, &attempt),
              nullptr);
    EXPECT_TRUE(attempt.permanent);
    EXPECT_EQ(attempt.problem.code, "no_encoder");
    EXPECT_FALSE(attempt.problem.detail.empty());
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
