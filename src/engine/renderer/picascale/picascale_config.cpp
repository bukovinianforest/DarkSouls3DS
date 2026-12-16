#include "picascale_types.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "engine/core/finite.h"

namespace ds::picascale {

const Profile kProfiles[kProfileCount] = {
    {"native", 1.00f, 400, 240},       {"ultra_quality", 0.90f, 360, 216},
    {"quality", 0.80f, 320, 192},      {"balanced", 0.70f, 280, 168},
    {"performance", 0.60f, 240, 144},  {"ultra_performance", 0.50f, 200, 120},
};

namespace {
float clampScale(float s) {
    if (!isFinite(s)) return kMaxScale;
    return s < kMinScale ? kMinScale : (s > kMaxScale ? kMaxScale : s);
}
bool parseFloat(const char* v, float* out) {
    char* end = nullptr;
    const float f = std::strtof(v, &end);
    if (end == v || !isFinite(f)) return false;
    *out = f;
    return true;
}
bool parseU32(const char* v, uint32_t limit, uint32_t* out) {
    char* end = nullptr;
    const long n = std::strtol(v, &end, 10);
    if (end == v || n < 0 || uint64_t(n) > limit) return false;
    *out = uint32_t(n);
    return true;
}
bool parseU16(const char* v, uint16_t* out) {
    uint32_t n = 0;
    if (!parseU32(v, 4096, &n)) return false;
    *out = uint16_t(n);
    return true;
}
}  // namespace

Viewport viewportForScale(float scale) {
    const float s = clampScale(scale);
    const long width = std::lround(400.0f * s);       // screen orientation
    const long height = (width * 3 + 2) / 5;          // round(width * 3 / 5): 5:3 for every profile
    Viewport vp;
    vp.w = uint16_t(height > 240 ? 240 : height);
    vp.h = uint16_t(width > 400 ? 400 : width);
    return vp;
}

uint32_t nearestProfile(float scale) {
    const float s = clampScale(scale);
    uint32_t best = 0;
    float best_d = 2.0f;
    for (uint32_t i = 0; i < kProfileCount; ++i) {
        const float d = std::fabs(kProfiles[i].scale - s);
        if (d < best_d - 1e-6f) { best = i; best_d = d; }
    }
    return best;
}

const char* modeName(UpscaleMode m) {
    switch (m) {
        case UpscaleMode::Nearest: return "Nearest";
        case UpscaleMode::Bilinear: return "Bilinear";
        case UpscaleMode::PicaSharpen: return "PicaSharpen";
        default: return "Disabled";
    }
}
const char* resolutionModeName(ResolutionMode m) {
    switch (m) {
        case ResolutionMode::Fixed: return "fixed";
        case ResolutionMode::Dynamic: return "dynamic";
        default: return "native";
    }
}
const char* axisName(SharpenAxis a) {
    switch (a) {
        case SharpenAxis::Horizontal: return "horizontal";
        case SharpenAxis::Vertical: return "vertical";
        default: return "diagonal";
    }
}
const char* bottleneckName(Bottleneck b) {
    switch (b) {
        case Bottleneck::None: return "none";
        case Bottleneck::Gpu: return "gpu";
        case Bottleneck::Cpu: return "cpu";
        default: return "unknown";
    }
}
const char* reasonName(SwitchReason r) {
    switch (r) {
        case SwitchReason::GpuOverBudget: return "gpu_over_budget";
        case SwitchReason::GpuHeadroom: return "gpu_headroom";
        case SwitchReason::Cycle: return "cycle";
        case SwitchReason::Fixed: return "fixed";
        default: return "none";
    }
}

bool applyConfigKey(UpscaleConfig* cfg, const char* key, const char* v) {
    auto& d = cfg->drs;
    float f = 0;
    if (!std::strcmp(key, "upscaler")) {
        if (!std::strcmp(v, "disabled") || !std::strcmp(v, "0")) cfg->mode = UpscaleMode::Disabled;
        else if (!std::strcmp(v, "nearest")) cfg->mode = UpscaleMode::Nearest;
        else if (!std::strcmp(v, "bilinear")) cfg->mode = UpscaleMode::Bilinear;
        else if (!std::strcmp(v, "picasharpen") || !std::strcmp(v, "pica_sharpen")) cfg->mode = UpscaleMode::PicaSharpen;
        return true;
    }
    if (!std::strcmp(key, "resolution_mode")) {
        if (!std::strcmp(v, "native")) cfg->resolutionMode = ResolutionMode::Native;
        else if (!std::strcmp(v, "fixed")) cfg->resolutionMode = ResolutionMode::Fixed;
        else if (!std::strcmp(v, "dynamic")) cfg->resolutionMode = ResolutionMode::Dynamic;
        return true;
    }
    if (!std::strcmp(key, "render_scale")) {
        for (const auto& p : kProfiles)
            if (!std::strcmp(v, p.name)) { cfg->renderScale = p.scale; return true; }
        if (parseFloat(v, &f)) cfg->renderScale = f;
        return true;
    }
    if (!std::strcmp(key, "sharpen_axis")) {
        if (!std::strcmp(v, "horizontal")) cfg->sharpenAxis = SharpenAxis::Horizontal;
        else if (!std::strcmp(v, "vertical")) cfg->sharpenAxis = SharpenAxis::Vertical;
        else if (!std::strcmp(v, "diagonal")) cfg->sharpenAxis = SharpenAxis::Diagonal;
        return true;
    }
    struct FloatKey { const char* name; float* field; };
    const FloatKey floats[] = {
        {"sharpness", &cfg->sharpness},
        {"dynamic_resolution_min", &cfg->minScale},
        {"dynamic_resolution_max", &cfg->maxScale},
        {"target_fps", &d.target_fps},
        {"drs_gpu_target_ms", &d.gpu_target_ms},
        {"drs_downscale_threshold_ms", &d.downscale_threshold_ms},
        {"drs_upscale_threshold_ms", &d.upscale_threshold_ms},
        {"drs_fill_fraction", &d.fill_fraction},
    };
    for (const auto& k : floats)
        if (!std::strcmp(key, k.name)) { if (parseFloat(v, &f)) *k.field = f; return true; }
    struct U16Key { const char* name; uint16_t* field; };
    const U16Key shorts[] = {
        {"drs_downscale_window_frames", &d.downscale_window_frames},
        {"drs_upscale_window_frames", &d.upscale_window_frames},
        {"drs_switch_cooldown_frames", &d.switch_cooldown_frames},
        {"drs_settle_frames", &d.settle_frames},
    };
    for (const auto& k : shorts)
        if (!std::strcmp(key, k.name)) { parseU16(v, k.field); return true; }
    if (!std::strcmp(key, "picascale_cycle_frames")) { parseU32(v, 1u << 20, &cfg->cycleFrames); return true; }
    if (!std::strcmp(key, "picascale_log_frames")) { parseU32(v, 1u << 20, &cfg->logFrames); return true; }
    return false;
}

bool sanitize(UpscaleConfig* cfg) {
    bool ok = true;
    auto setF = [&](float* x, float v) { if (!(*x == v)) { *x = v; ok = false; } };
    auto setU = [&](uint16_t* x, uint16_t v) { if (*x != v) { *x = v; ok = false; } };
    setF(&cfg->renderScale, clampScale(cfg->renderScale));
    setF(&cfg->minScale, clampScale(cfg->minScale));
    setF(&cfg->maxScale, clampScale(cfg->maxScale));
    if (cfg->minScale > cfg->maxScale) setF(&cfg->minScale, cfg->maxScale);
    if (!isFinite(cfg->sharpness) || cfg->sharpness < 0) setF(&cfg->sharpness, 0);
    if (cfg->sharpness > 1) setF(&cfg->sharpness, 1);
    auto& d = cfg->drs;
    if (!isFinite(d.target_fps) || d.target_fps < 1) setF(&d.target_fps, 30);
    auto positive = [&](float* x, float fallback) { if (!isFinite(*x) || *x <= 0) setF(x, fallback); };
    positive(&d.gpu_target_ms, 30);
    positive(&d.downscale_threshold_ms, 32);
    positive(&d.upscale_threshold_ms, 25);
    if (d.upscale_threshold_ms > d.downscale_threshold_ms) setF(&d.upscale_threshold_ms, d.downscale_threshold_ms);
    if (!isFinite(d.fill_fraction) || d.fill_fraction < 0) setF(&d.fill_fraction, 0);
    if (d.fill_fraction > 1) setF(&d.fill_fraction, 1);
    if (d.downscale_window_frames < 3) setU(&d.downscale_window_frames, 3);
    if (d.upscale_window_frames < 8) setU(&d.upscale_window_frames, 8);
    if (d.upscale_window_frames > 240) setU(&d.upscale_window_frames, 240);  // back-off doubles it up to 8x
    if (d.downscale_window_frames > d.upscale_window_frames) setU(&d.downscale_window_frames, d.upscale_window_frames);
    if (d.settle_frames > 30) setU(&d.settle_frames, 30);
    return ok;
}

PresentUniforms presentUniforms(Viewport vp, bool taps, SharpenAxis axis) {
    PresentUniforms out{};
    // Per axis: N output pixels, n source texels, T texels of texture size.
    struct Axis { float N, n, T, off; };
    const bool tap_u = taps && axis != SharpenAxis::Horizontal;  // screen vertical = texture u
    const bool tap_v = taps && axis != SharpenAxis::Vertical;    // screen horizontal = texture v
    const Axis axes[2] = {{240.0f, float(vp.w), float(kTargetTexWidth), tap_u ? 1.0f : 0.0f},
                          {400.0f, float(vp.h), float(kTargetTexHeight), tap_v ? 1.0f : 0.0f}};
    for (int i = 0; i < 2; ++i) {
        const Axis& a = axes[i];
        const float half = a.N * 0.5f;
        const float base = 0.5f + kEdgeEpsilonTexels;
        const float k = (a.n - 1.0f - 2.0f * kEdgeEpsilonTexels) / (a.N - 1.0f);  // source texels per output pixel
        // s(x_clip) = base + (half - .5) k + half k x_clip, divided by the texture size.
        out.tcm[2 * i] = (base + (half - 0.5f) * k) / a.T;
        out.tcm[2 * i + 1] = half * k / a.T;
        out.tap[i] = a.off / a.T;
        if (a.off > 0) {
            // Inner line: output position where s = base + off, as a clip-space inset from the edge.
            out.geo[i] = (0.5f + a.off / k) / half;
            // Tap mask at the outer edge (x_out = 0): (s(0) - base) / off; 1 on the inner lines.
            out.geo[2 + i] = -0.5f * k / a.off;
        } else {
            out.geo[i] = 0.0f;      // inner lines on the edge: zero-area border cells
            out.geo[2 + i] = 1.0f;  // no tap on this axis
        }
    }
    return out;
}

TapCoords sampleCoords(const PresentUniforms& u, bool v_axis, float out_pixel_centre) {
    const int i = v_axis ? 1 : 0;
    const float N = v_axis ? 400.0f : 240.0f, T = v_axis ? float(kTargetTexHeight) : float(kTargetTexWidth);
    const float half = N * 0.5f;
    const float x_clip = out_pixel_centre / half - 1.0f;
    const float c = (u.tcm[2 * i] + x_clip * u.tcm[2 * i + 1]) * T;
    // The mask is linear between the grid lines: edge (|x|=1) -> outer value, inner line -> 1.
    const float inset = u.geo[i], outer = u.geo[2 + i];
    const float from_edge = 1.0f - std::fabs(x_clip);  // clip units from the nearer edge
    float m = 1.0f;
    if (inset > 0 && from_edge < inset) m = outer + (1.0f - outer) * (from_edge / inset);
    const float t = u.tap[i] * m * T;
    return {c, c - t, c + t};
}

}  // namespace ds::picascale
