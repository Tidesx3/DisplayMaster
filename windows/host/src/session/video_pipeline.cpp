#include "session/video_pipeline.h"

#include <dxgi.h>

#include <algorithm>
#include <cmath>

#include "core/log.h"

namespace dm {

uint32_t VideoPipeline::auto_bitrate_kbps(uint32_t w, uint32_t h, uint32_t fps, proto::Codec c, bool usb) {
    // Bits per pixel per frame; desktop content compresses well, text needs headroom.
    double bpp = usb ? 0.12 : 0.06;
    if (c == proto::Codec::H264) bpp *= 1.5;
    if (c == proto::Codec::AV1) bpp *= 0.85;
    const double kbps = static_cast<double>(w) * h * fps * bpp / 1000.0;
    return static_cast<uint32_t>(std::clamp(kbps, 5000.0, usb ? 150000.0 : 60000.0));
}

namespace {

uint64_t luid_of(ID3D11Device* device) {
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    DXGI_ADAPTER_DESC desc{};
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter)) ||
        FAILED(adapter->GetDesc(&desc)))
        return 0;
    return (static_cast<uint64_t>(static_cast<uint32_t>(desc.AdapterLuid.HighPart)) << 32) | desc.AdapterLuid.LowPart;
}

}  // namespace

VideoPipeline::Init VideoPipeline::init(const PipelineParams& p) {
    have_frame_ = false;
    encoder_.reset();
    problem_ = {};
    adapter_luid_ = 0;
    capture_ = SharedCapture::get(p.gdi_name);
    if (!capture_) return Init::Failed;
    seen_version_ = 0;  // take the newest frame the hub has
    ID3D11Device* device = capture_->device();
    adapter_luid_ = luid_of(device);

    const Size full{(p.video_w ? p.video_w : capture_->width()) & ~1u, (p.video_h ? p.video_h : capture_->height()) & ~1u};
    video_w_ = full.w;
    video_h_ = full.h;
    full_w_ = full_h_ = 0;
    fps_ = p.fps;
    if (!setup_converter(p)) return Init::Failed;

    std::vector<EncoderAttempt> attempts;
    for (auto c : p.codecs) {
        // The device's decoder for this codec may play less than the full size (a Snapdragon 662
        // stops at 1920x1088, its Galaxy Tab A7 has 2000x1200): send what it can play.
        Size size = full;
        const proto::DecodeLimit* limit = nullptr;
        for (const auto& l : p.decode_limits)
            if (l.codec == c) limit = &l;
        if (limit) size = fit_into_boxes(full, {limit->landscape_w, limit->landscape_h}, {limit->portrait_w, limit->portrait_h});
        if (size.w != video_w_ || size.h != video_h_) {
            video_w_ = size.w;
            video_h_ = size.h;
            if (!setup_converter(p)) return Init::Failed;
        }
        const bool smaller = size != full;
        full_w_ = smaller ? full.w : 0;
        full_h_ = smaller ? full.h : 0;

        EncoderConfig cfg;
        cfg.codec = c;
        cfg.width = video_w_;
        cfg.height = video_h_;
        cfg.fps = fps_;
        cfg.bitrate_kbps = p.bitrate_kbps ? p.bitrate_kbps : auto_bitrate_kbps(video_w_, video_h_, fps_, c, p.usb);
        EncoderAttempt attempt;
        encoder_ = create_encoder(device, cfg, p.backend, &attempt);
        if (encoder_) {
            if (smaller)
                DM_LOGI("The device's %s decoder plays at most %ux%u (upright %ux%u): sending %ux%u instead of %ux%u",
                        codec_name(c), limit->landscape_w, limit->landscape_h, limit->portrait_w, limit->portrait_h,
                        size.w, size.h, full.w, full.h);
            if (encoder_->software() && !fit_for_cpu(p, cfg)) return Init::Failed;
            codec_ = c;
            bitrate_kbps_ = cfg.bitrate_kbps;
            return Init::Ok;
        }
        attempts.push_back(std::move(attempt));
    }
    const EncoderAttempt all = combine_attempts(attempts);
    // A GPU in the middle of a reset fails every encoder: that's the retry path (the capture
    // gets a new device), never "this PC has no encoder".
    if (!all.permanent || device->GetDeviceRemovedReason() != S_OK) return Init::Failed;
    problem_ = all.problem;
    return Init::NoEncoder;
}

bool VideoPipeline::setup_converter(const PipelineParams& p) {
    ID3D11Device* device = capture_->device();
    const uint32_t mon_w = capture_->width(), mon_h = capture_->height();
    RectI dest{0, 0, static_cast<int32_t>(video_w_), static_cast<int32_t>(video_h_)};
    content_ = {};
    if (p.letterbox) {
        content_ = letterbox(mon_w, mon_h, video_w_, video_h_);
        dest = {static_cast<int32_t>(content_.x * video_w_), static_cast<int32_t>(content_.y * video_h_),
                static_cast<int32_t>(content_.w * video_w_), static_cast<int32_t>(content_.h * video_h_)};
    }
    if (!converter_.init(device, mon_w, mon_h, video_w_, video_h_, dest)) return false;
    frame_ = converter_.create_input_texture();
    nv12_ = converter_.create_output_texture();
    have_frame_ = p.blank_start;  // new textures are zero-filled: a valid, dark picture
    return frame_ && nv12_;
}

bool VideoPipeline::fit_for_cpu(const PipelineParams& p, EncoderConfig& cfg) {
    // Windows' CPU encoder, scrolling text (the hardest desktop content), Ryzen 7 7800X3D:
    // 1920x1200 3.5 ms per frame, 2800x1752 7 ms (tests/encoder_test.cpp's benchmark). Within
    // these limits a laptop CPU several times slower still keeps up; one that can't simply
    // delivers fewer frames (the pipeline encodes one at a time, nothing queues up).
    constexpr uint64_t kMaxPixels = 1920 * 1200;
    constexpr uint32_t kMaxFps = 60;
    uint32_t w = video_w_, h = video_h_;
    if (static_cast<uint64_t>(w) * h > kMaxPixels) {
        const double scale = std::sqrt(static_cast<double>(kMaxPixels) / (static_cast<double>(w) * h));
        w = static_cast<uint32_t>(w * scale) & ~1u;
        h = static_cast<uint32_t>(h * scale) & ~1u;
    }
    const uint32_t fps = std::min(fps_, kMaxFps);
    if (w == video_w_ && h == video_h_ && fps == fps_) return true;
    DM_LOGI("Encoding on the CPU: %ux%u@%u instead of %ux%u@%u", w, h, fps, video_w_, video_h_, fps_);
    encoder_.reset();
    video_w_ = w;
    video_h_ = h;
    fps_ = fps;
    if (!setup_converter(p)) return false;
    cfg.width = w;
    cfg.height = h;
    cfg.fps = fps;
    cfg.bitrate_kbps = p.bitrate_kbps ? p.bitrate_kbps : auto_bitrate_kbps(w, h, fps, cfg.codec, p.usb);
    encoder_ = create_encoder(capture_->device(), cfg, EncoderBackend::Software);
    return encoder_ != nullptr;
}

VideoPipeline::Step VideoPipeline::step(uint32_t timeout_ms, bool force_keyframe, bool force_frame, uint64_t frame_id,
                                        EncodedPacket& out) {
    const auto result = capture_->next(seen_version_, timeout_ms, frame_.Get());
    const uint64_t work_start = now_us();
    switch (result) {
        case SharedCapture::Result::Frame:
            if (!converter_.convert(frame_.Get(), nv12_.Get())) return Step::Error;
            have_frame_ = true;
            break;
        case SharedCapture::Result::Timeout:
            if (!((force_keyframe || force_frame) && have_frame_)) return Step::Idle;
            break;  // re-encode the last frame (as a keyframe, or as the recovery frame)
        case SharedCapture::Result::Lost: return Step::Lost;
    }
    const bool ok = encoder_->encode(nv12_.Get(), force_keyframe, frame_id, out);
    last_work_us_ = now_us() - work_start;
    return ok ? Step::Frame : Step::Error;
}

bool VideoPipeline::set_bitrate(uint32_t kbps) {
    if (!encoder_ || !encoder_->set_bitrate(kbps)) return false;
    bitrate_kbps_ = kbps;
    return true;
}

}  // namespace dm
