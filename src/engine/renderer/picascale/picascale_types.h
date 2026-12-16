// PicaScale: reduced-resolution world rendering with a GPU-only reconstruction pass (PICA200).
// Host-buildable part: profiles, configuration, present-pass geometry and telemetry types.
// The GPU pass is picascale_3ds.h; the controller is dynamic_resolution.h.
// Design and measurements: docs/renderer/PICASCALE_ARCHITECTURE.md.
#pragma once

#include <cstdint>

namespace ds::picascale {

enum class UpscaleMode : uint8_t { Disabled, Nearest, Bilinear, PicaSharpen };
enum class ResolutionMode : uint8_t { Native, Fixed, Dynamic };
// Direction of the two sharpening taps, in screen terms (the texture is tilted: screen x = texture v).
enum class SharpenAxis : uint8_t { Horizontal, Vertical, Diagonal };

// Dynamic resolution controller parameters (starting values of the spec; tune by measurement).
struct DynamicResolutionParams {
    float target_fps = 30.0f;
    float gpu_target_ms = 30.0f;           // predicted GPU time an upscale may reach
    float downscale_threshold_ms = 32.0f;  // GPU median above this lowers the resolution
    float upscale_threshold_ms = 25.0f;    // GPU p90 below this raises it
    uint16_t downscale_window_frames = 8;
    uint16_t upscale_window_frames = 120;
    uint16_t switch_cooldown_frames = 60;
    uint16_t settle_frames = 3;            // C3D_GetDrawingTime reports a frame that ended 1-2 frames ago
    float fill_fraction = 0.75f;           // assumed share of GPU time that scales with pixel count
};

struct UpscaleConfig {
    UpscaleMode mode = UpscaleMode::Disabled;
    ResolutionMode resolutionMode = ResolutionMode::Native;
    float renderScale = 0.80f;  // Fixed mode
    float minScale = 0.60f;     // Dynamic mode range
    float maxScale = 1.00f;
    float sharpness = 0.20f;    // PicaSharpen strength k in [0, 1]; 0.20: HOST optimum for the diagonal kernel (PICASCALE_BENCHMARK.md)
    SharpenAxis sharpenAxis = SharpenAxis::Diagonal;
    DynamicResolutionParams drs;
    // Development A/B: >0 steps through every profile (Native .. Ultra Performance), this many frames
    // each, instead of the fixed/dynamic choice. No input or HID script needed for a comparison run.
    uint32_t cycleFrames = 0;
    uint32_t logFrames = 300;   // telemetry line period (0: off)

    bool enabled() const { return mode != UpscaleMode::Disabled && resolutionMode != ResolutionMode::Native; }
};

// Resolution profiles of the spec. Screen orientation (400x240); the GPU target is tilted.
struct Profile {
    const char* name;
    float scale;
    uint16_t width, height;
};
constexpr uint32_t kProfileCount = 6;
extern const Profile kProfiles[kProfileCount];

constexpr float kMinScale = 0.5f;
constexpr float kMaxScale = 1.0f;
constexpr uint16_t kScreenWidth = 400, kScreenHeight = 240;  // top screen, screen orientation
constexpr uint16_t kTargetTexWidth = 256, kTargetTexHeight = 512;  // tilted offscreen texture

// World viewport in the tilted framebuffer: w along the 240-pixel axis (texture u), h along the
// 400-pixel axis (texture v). Native = 240x400.
struct Viewport {
    uint16_t w = 240, h = 400;
    bool native() const { return w >= 240 && h >= 400; }
    uint16_t screenWidth() const { return h; }
    uint16_t screenHeight() const { return w; }
};

// Scale (clamped to [kMinScale, kMaxScale]) to a viewport that keeps the 5:3 aspect exactly for every
// profile: screen width = round(400 s), height = round(width * 3 / 5).
Viewport viewportForScale(float scale);
// Index of the profile whose scale is nearest (ties to the higher scale).
uint32_t nearestProfile(float scale);

// Present-pass vertex shader uniforms (shaders/picascale.v.pica): see presentUniforms.
struct PresentUniforms {
    float geo[4];  // inner-line inset (clip units, u and v axis), outer tap mask (u, v)
    float tcm[4];  // tc0.u = tcm[0] + x * tcm[1], tc0.v = tcm[2] + y * tcm[3]
    float tap[4];  // tap offset in normalized texture units (u, v); taps = tc0 -/+ tap * mask
};
// Source window inset from the active region's edge texel centres, in texels. Keeps every bilinear
// footprint inside the rendered region despite interpolation rounding.
constexpr float kEdgeEpsilonTexels = 1.0f / 32.0f;
// Maps the 240x400 output pixel centres onto the centres of the vp.w x vp.h source texels (centre
// aligned: the first and last output pixel sample the first and last texel). taps: sharpening taps one
// source texel away along `axis`; within one source texel of every edge the outward tap is pulled in
// linearly so no tap leaves the rendered region (the 4x4 vertex grid has its inner lines there).
PresentUniforms presentUniforms(Viewport vp, bool taps, SharpenAxis axis);
// The same mapping, evaluated on the CPU for tests and documentation: source texel coordinate (u or v
// axis, texel units) sampled by tc0, tc1, tc2 at output pixel centre x (0.5 .. 239.5 / 399.5).
struct TapCoords { float c, a, b; };
TapCoords sampleCoords(const PresentUniforms& u, bool v_axis, float out_pixel_centre);

// TEV stage budget: PICA200 has six combiner stages; the source tone pass needs toneStages(t) of them.
constexpr unsigned kTevStages = 6;
constexpr unsigned kSharpenStages = 4;

// Counters and the last frame's state, for the [PicaScale] log line and the profile CSV.
enum class Bottleneck : uint8_t { Unknown, None, Gpu, Cpu };
enum class SwitchReason : uint8_t { None, GpuOverBudget, GpuHeadroom, Cycle, Fixed };
struct Telemetry {
    bool configured = false;      // a non-native upscaler was requested
    bool active = false;          // and is available (false after a fallback)
    UpscaleMode mode = UpscaleMode::Disabled;
    ResolutionMode resolution_mode = ResolutionMode::Native;
    float scale = 1.0f;           // this frame
    Viewport viewport;            // this frame
    uint32_t scale_changes = 0;
    SwitchReason last_reason = SwitchReason::None;
    Bottleneck bottleneck = Bottleneck::Unknown;
    uint32_t presents = 0;              // reconstruction passes drawn (per eye)
    uint32_t native_frames = 0;         // frames rendered at native size (bypass)
    uint32_t sharpen_tone_fallbacks = 0;// PicaSharpen requested, drawn as Bilinear: tone needs the stages
    uint32_t fallback_events = 0;       // initialisation or runtime failures that disabled PicaScale
    uint32_t vram_bytes = 0;            // VRAM PicaScale holds beyond the renderer's own targets
    float last_present_cpu_ms = 0;      // CPU time spent issuing the last reconstruction pass
    double present_cpu_ms_sum = 0;
    uint32_t tev_stages = 0;            // last reconstruction pass
    const char* init_error = "";
};

const char* modeName(UpscaleMode m);
const char* resolutionModeName(ResolutionMode m);
const char* axisName(SharpenAxis a);
const char* bottleneckName(Bottleneck b);
const char* reasonName(SwitchReason r);

// Configuration keys (flat key=value lines of config.ini; a "[graphics]" header line is ignored by the
// app's parser): upscaler, resolution_mode, render_scale, sharpness, sharpen_axis, dynamic_resolution_min,
// dynamic_resolution_max, target_fps, drs_gpu_target_ms, drs_downscale_threshold_ms,
// drs_upscale_threshold_ms, drs_fill_fraction, drs_downscale_window_frames, drs_upscale_window_frames,
// drs_switch_cooldown_frames, drs_settle_frames, picascale_cycle_frames, picascale_log_frames.
// True when `key` belongs to PicaScale (the value is applied if valid, otherwise ignored).
bool applyConfigKey(UpscaleConfig* cfg, const char* key, const char* value);
// Clamps scales and windows into their valid ranges; returns false if anything had to change.
bool sanitize(UpscaleConfig* cfg);

}  // namespace ds::picascale
