// HOST contracts for PicaScale (src/engine/renderer/picascale): profiles and configuration, the present
// mapping (no read outside the rendered region), the dynamic resolution controller, the GPU pass against
// mock_gpu (allocation failures, per-frame allocations, bindings, uniforms) and the PicaSharpen combiner
// arithmetic in two 8-bit models. Not a PICA emulator: see picascale_reference.h.
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

#include "engine/renderer/picascale/dynamic_resolution.h"
#include "engine/renderer/picascale/picascale_3ds.h"
#include "engine/renderer/screen_dither_3ds.h"
#include "picascale_reference.h"

using namespace ds::picascale;
namespace ref = picascale_reference;

static unsigned checks = 0, failures = 0;
static void check(bool ok, const char* what) {
    ++checks;
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL: %s\n", what); }
}

static void testProfiles() {
    const uint16_t want[6][2] = {{240, 400}, {216, 360}, {192, 320}, {168, 280}, {144, 240}, {120, 200}};
    for (uint32_t i = 0; i < kProfileCount; ++i) {
        const Viewport vp = viewportForScale(kProfiles[i].scale);
        check(vp.w == want[i][0] && vp.h == want[i][1], "profile viewport");
        check(vp.screenWidth() == kProfiles[i].width && vp.screenHeight() == kProfiles[i].height, "profile screen size");
        check(vp.h * 3 == vp.w * 5, "profile aspect 5:3");
        check(nearestProfile(kProfiles[i].scale) == i, "nearest profile");
    }
    check(viewportForScale(0.1f).w == 120 && viewportForScale(7.0f).native(), "scale clamped");
    check(viewportForScale(std::nanf("")).native(), "NaN scale is native");
    const Viewport odd = viewportForScale(0.85f);
    check(odd.h == 340 && odd.w == 204, "intermediate scale keeps 5:3");
}

static void testConfig() {
    UpscaleConfig c;
    check(!c.enabled(), "default disabled");
    check(applyConfigKey(&c, "upscaler", "picasharpen") && c.mode == UpscaleMode::PicaSharpen, "upscaler key");
    check(applyConfigKey(&c, "resolution_mode", "dynamic") && c.resolutionMode == ResolutionMode::Dynamic, "mode key");
    check(c.enabled(), "enabled");
    check(applyConfigKey(&c, "render_scale", "balanced") && c.renderScale == 0.70f, "profile name");
    check(applyConfigKey(&c, "render_scale", "0.80") && std::fabs(c.renderScale - 0.8f) < 1e-6f, "scale value");
    check(applyConfigKey(&c, "render_scale", "garbage") && std::fabs(c.renderScale - 0.8f) < 1e-6f, "garbage ignored");
    check(applyConfigKey(&c, "sharpen_axis", "vertical") && c.sharpenAxis == SharpenAxis::Vertical, "axis");
    check(applyConfigKey(&c, "drs_upscale_window_frames", "200") && c.drs.upscale_window_frames == 200, "u16 key");
    check(applyConfigKey(&c, "drs_upscale_window_frames", "-3") && c.drs.upscale_window_frames == 200, "negative ignored");
    check(!applyConfigKey(&c, "source_tone", "1"), "foreign key not consumed");
    check(applyConfigKey(&c, "upscaler", "disabled") && !c.enabled(), "disable");
    UpscaleConfig bad;
    bad.renderScale = 3; bad.minScale = 0.9f; bad.maxScale = 0.6f; bad.sharpness = -1;
    bad.drs.upscale_threshold_ms = 40; bad.drs.downscale_window_frames = 1;
    check(!sanitize(&bad), "sanitize reports change");
    check(bad.renderScale == 1 && bad.minScale == bad.maxScale && bad.sharpness == 0, "sanitize clamps");
    check(bad.drs.upscale_threshold_ms <= bad.drs.downscale_threshold_ms && bad.drs.downscale_window_frames == 3,
          "sanitize thresholds");
    UpscaleConfig good;
    check(sanitize(&good), "defaults are valid");
}

// Every sample, tap included, stays inside the rendered texels; first/last output pixels sample the
// first/last texel centre; interior taps are one texel away along the configured axis.
static void testMapping() {
    for (uint32_t p = 1; p < kProfileCount; ++p) {
        const Viewport vp = viewportForScale(kProfiles[p].scale);
        for (int axis = 0; axis < 3; ++axis)
            for (int taps = 0; taps < 2; ++taps) {
                const PresentUniforms u = presentUniforms(vp, taps != 0, SharpenAxis(axis));
                for (int v_axis = 0; v_axis < 2; ++v_axis) {
                    const int N = v_axis ? 400 : 240, n = v_axis ? vp.h : vp.w;
                    const bool tapped = taps && (v_axis ? axis != int(SharpenAxis::Vertical)
                                                        : axis != int(SharpenAxis::Horizontal));
                    float min_c = 1e9f, max_c = -1e9f;
                    bool inside = true, interior_ok = true;
                    for (int x = 0; x < N; ++x) {
                        const TapCoords t = sampleCoords(u, v_axis != 0, x + 0.5f);
                        min_c = std::fmin(min_c, t.c); max_c = std::fmax(max_c, t.c);
                        for (float s : {t.c, t.a, t.b}) inside &= s >= 0.5f - 1e-4f && s <= n - 0.5f + 1e-4f;
                        if (tapped && t.c > 1.6f && t.c < n - 1.6f)
                            interior_ok &= std::fabs(t.b - t.c - 1) < 1e-3f && std::fabs(t.c - t.a - 1) < 1e-3f;
                        if (!tapped) interior_ok &= t.a == t.c && t.b == t.c;
                    }
                    check(inside, "no sample outside the rendered region");
                    check(interior_ok, "tap distance");
                    check(std::fabs(min_c - (0.5f + kEdgeEpsilonTexels)) < 0.02f &&
                          std::fabs(max_c - (n - 0.5f - kEdgeEpsilonTexels)) < 0.02f, "centre-aligned ends");
                }
            }
    }
    // Native size with the shader's mapping (before the edge epsilon) is the identity of screen_dither.v.pica.
    const PresentUniforms n = presentUniforms(Viewport(), false, SharpenAxis::Diagonal);
    check(std::fabs(n.tcm[0] - 120.0f / 256) < 1e-3f && std::fabs(n.tcm[1] - 120.0f / 256) < 1e-3f &&
          std::fabs(n.tcm[2] - 200.0f / 512) < 1e-3f && std::fabs(n.tcm[3] - 200.0f / 512) < 1e-3f, "native mapping");
}

static FrameTiming timing(float gpu, float cpu, bool rep = true) {
    FrameTiming t;
    t.gpu_ms = gpu; t.cpu_ms = cpu; t.frame_ms = std::fmax(33.3f, std::fmax(gpu, cpu)); t.representative = rep;
    return t;
}

static void testDynamicResolution() {
    DynamicResolutionParams p;
    DynamicResolution d;
    d.configure(p, 0.6f, 1.0f, 1.0f);
    check(d.levelCount() == 5 && d.scale() == 1.0f && d.levelScale(4) == 0.6f, "ladder 1.0..0.6");
    // GPU-bound: 40 ms GPU, 20 ms CPU. Cooldown 60 frames since start, then one step (40 < 1.25*32).
    unsigned frames = 0;
    while (d.level() == 0 && frames < 500) { d.observe(timing(40, 20)); ++frames; }
    check(d.level() == 1 && frames <= 61, "GPU over budget: fast one-step downscale after the cooldown");
    check(d.lastReason() == SwitchReason::GpuOverBudget && d.bottleneck() == Bottleneck::Gpu, "reason");
    DynamicResolution far;
    far.configure(p, 0.6f, 1.0f, 1.0f);
    for (int i = 0; i < 61; ++i) far.observe(timing(45, 20));
    check(far.level() == 2, "two steps when the median exceeds 1.25x the threshold");
    // CPU-bound at the same GPU load: never lowers the resolution.
    DynamicResolution c;
    c.configure(p, 0.6f, 1.0f, 1.0f);
    for (int i = 0; i < 1000; ++i) c.observe(timing(34, 45));
    check(c.level() == 0 && c.bottleneck() == Bottleneck::Cpu, "CPU bottleneck keeps the resolution");
    // Isolated spikes (1 in 8) and non-representative frames never steer.
    DynamicResolution s;
    s.configure(p, 0.6f, 1.0f, 1.0f);
    for (int i = 0; i < 2000; ++i) s.observe(timing(i % 8 == 0 ? 60.0f : 24.0f, 15));
    for (int i = 0; i < 500; ++i) s.observe(timing(80, 10, false));
    check(s.level() == 0 && s.changes() == 0, "spikes and loading ignored");
    check(s.ignoredFrames() == 500, "ignored frames counted");
    // Headroom: after the cooldown and the 120-frame window, one level up per switch, slowly.
    DynamicResolution u;
    u.configure(p, 0.6f, 1.0f, 0.6f);
    check(u.level() == 4, "start level");
    frames = 0;
    while (u.level() == 4 && frames < 1000) { u.observe(timing(12, 15)); ++frames; }
    check(u.level() == 3 && frames >= p.upscale_window_frames && frames < 200, "slow upscale");
    check(u.lastReason() == SwitchReason::GpuHeadroom, "upscale reason");
    // Prediction: 22 ms at 0.6 would be 22*(1+.75*(0.7^2/0.6^2-1)) = 28.9 <= 30: allowed; 24.5 ms -> 32.2: refused.
    DynamicResolution q;
    q.configure(p, 0.6f, 1.0f, 0.6f);
    for (int i = 0; i < 1000; ++i) q.observe(timing(24.5f, 15));
    check(q.level() == 4, "upscale refused when predicted over target");
    // Ping-pong: an upscale undone within ten seconds doubles the next upscale window.
    DynamicResolution b;
    b.configure(p, 0.6f, 1.0f, 0.9f);
    for (int i = 0; i < 300 && b.level() != 0; ++i) b.observe(timing(10, 10));
    check(b.level() == 0, "back to native");
    for (int i = 0; i < 200 && b.level() == 0; ++i) b.observe(timing(36, 10));
    check(b.level() == 1 && b.backoff() == 1, "back-off after ping-pong");
}

static void testPassContracts() {
    // Every allocation failure point of init cleans up.
    for (unsigned fail = 1; fail <= 4; ++fail) {
        mock_gpu::reset(fail);
        ReconstructionPass pass;
        check(!pass.init() && !pass.ready(), "init failure");
        pass.shutdown(); pass.shutdown();
        check(!mock_gpu::live, "init failure leaks nothing");
    }
    mock_gpu::reset();
    mock_gpu::fail_uniform = true;
    { ReconstructionPass pass; check(!pass.init(), "missing uniform fails"); pass.shutdown(); }
    check(!mock_gpu::live, "uniform failure leaks nothing");

    mock_gpu::reset();
    ds::ScreenDither offscreen;
    check(offscreen.init(), "offscreen init");
    ReconstructionPass pass;
    check(pass.init(), "pass init");
    const unsigned allocs = mock_gpu::allocs;
    C3D_RenderTarget display;
    ds::SourceTone tone;  // neutral
    ds::SourceTone toned; toned.saturation = 0.9f; for (float& b : toned.brightness) b = 1.05f;
    for (unsigned frame = 0; frame < 120; ++frame) {
        const UpscaleMode mode = UpscaleMode(1 + frame % 3);
        const Viewport vp = viewportForScale(kProfiles[1 + frame % 5].scale);
        mock_gpu::binds.clear();
        offscreen.begin(0, vp.w, vp.h);
        check(mock_gpu::viewport_w == vp.w && mock_gpu::viewport_h == vp.h, "offscreen viewport");
        check(offscreen.beginResolve(&display) && mock_gpu::target == &display, "resolve to display");
        check(!offscreen.beginResolve(&display), "one resolve per begin");
        bool fell = false;
        const ds::SourceTone* t = frame % 2 ? &toned : &tone;
        const unsigned stages = pass.draw(offscreen.color(), vp, mode, 0.5f, SharpenAxis::Diagonal, t, &fell);
        const bool sharpen = mode == UpscaleMode::PicaSharpen && t == &tone;
        check(stages == (sharpen ? kSharpenStages : (t == &toned ? kTevStages : 1u)), "stage count");
        check(fell == (mode == UpscaleMode::PicaSharpen && t == &toned), "sharpen tone fallback");
        check(mock_gpu::binds.size() == 3 && mock_gpu::binds[0].first == 0, "three units bound");
        check(mock_gpu::binds[0].second->data == offscreen.color().data, "unit 0 samples the scene");
        check(mock_gpu::binds[0].second->filter == (mode == UpscaleMode::Nearest ? GPU_NEAREST : GPU_LINEAR), "filter");
        check((mock_gpu::binds[1].second->data == offscreen.color().data) == sharpen &&
              (mock_gpu::binds[2].second->data == offscreen.color().data) == sharpen, "tap units only when sharpening");
        check(offscreen.color().filter == GPU_NEAREST, "the scene texture's own filter is untouched");
        const PresentUniforms u = presentUniforms(vp, sharpen, SharpenAxis::Diagonal);
        check(!std::memcmp(mock_gpu::uniform[0], u.geo, sizeof(u.geo)) &&
              !std::memcmp(mock_gpu::uniform[1], u.tcm, sizeof(u.tcm)) &&
              !std::memcmp(mock_gpu::uniform[2], u.tap, sizeof(u.tap)), "uniforms");
        check(mock_gpu::allocs == allocs, "no allocation per frame");
    }
    check(mock_gpu::element_draws == 120 && mock_gpu::element_count == ReconstructionPass::kIndices, "one draw per pass");
    pass.shutdown();
    offscreen.shutdown();
    check(!mock_gpu::live, "shutdown releases everything");
}

// PicaSharpen arithmetic: flat areas exact for every strength in both models; against the real-valued
// unsharp mask clamp(C + k (C - (A + B) / 2)) within the stated 8-bit bound.
static void testSharpenArithmetic() {
    std::mt19937 rng(12345);
    for (float k : {0.0f, 0.2f, 0.35f, 0.5f, 0.75f, 1.0f}) {
        configureSharpenTev(k);
        const double kq = std::floor(k * 255 + 0.5) / 255;
        for (auto model : {ref::Model::Float, ref::Model::Integer}) {
            // Flat areas: exact with a 128 ADD_SIGNED bias (integer model). With a 0.5 bias (Azahar's float
            // shaders) the complemented sum lands on 127.5 codes, a rounding tie: at most one code off.
            int flat_err = 0;
            for (int x = 0; x < 256; ++x) {
                const ref::RGB c{x, x, 255 - x};
                const ref::RGB r = ref::evaluate(c, c, c, model);
                for (int ch = 0; ch < 3; ++ch) flat_err = std::max(flat_err, std::abs(r[ch] - c[ch]));
            }
            check(model == ref::Model::Integer ? flat_err == 0 : flat_err <= 1, "flat areas");
            double max_err = 0;
            for (int i = 0; i < 20000; ++i) {
                ref::RGB a, b, c;
                for (int ch = 0; ch < 3; ++ch) { a[ch] = rng() % 256; b[ch] = rng() % 256; c[ch] = rng() % 256; }
                const ref::RGB r = ref::evaluate(c, a, b, model);
                for (int ch = 0; ch < 3; ++ch) {
                    const double ideal = std::fmin(255, std::fmax(0, c[ch] + kq * (c[ch] - (a[ch] + b[ch]) / 2.0)));
                    max_err = std::fmax(max_err, std::fabs(r[ch] - ideal));
                }
            }
            // Blur rounding (<= .5 + 1 for the 128/255 weight on |A-B| <= 255), Bk rounding (<= 1), exact
            // complement stages; the integer model truncates twice.
            check(max_err <= 2.51, "sharpen within 2.5 codes of the ideal");
            std::printf("sharpen k=%.2f model=%s max_error=%.3f codes\n", k,
                        model == ref::Model::Float ? "float" : "integer", max_err);
        }
    }
}

// Whole pass on a synthetic scene: no magenta (outside) reads for any profile/mode/axis.
static void testNoOutsideReads() {
    mock_gpu::reset();
    ds::ScreenDither offscreen;
    ReconstructionPass pass;
    check(offscreen.init() && pass.init(), "init");
    C3D_RenderTarget display;
    for (uint32_t p = 1; p < kProfileCount; ++p) {
        const Viewport vp = viewportForScale(kProfiles[p].scale);
        ref::Scene s;
        s.w = vp.w; s.h = vp.h;
        s.texels.resize(size_t(s.w) * s.h);
        for (int v = 0; v < s.h; ++v)
            for (int u = 0; u < s.w; ++u) s.texels[size_t(v) * s.w + u] = {(u * 7) & 255, (v * 5) & 255, ((u ^ v) & 1) * 255};
        for (int m = 1; m <= 3; ++m)
            for (int axis = 0; axis < 3; ++axis) {
                mock_gpu::binds.clear();
                offscreen.begin(0, vp.w, vp.h);
                offscreen.beginResolve(&display);
                const bool sharpen = m == 3;
                pass.draw(offscreen.color(), vp, UpscaleMode(m), 1.0f, SharpenAxis(axis), nullptr, nullptr);
                const auto out = ref::reconstruct(s, presentUniforms(vp, sharpen, SharpenAxis(axis)),
                                                  m == int(UpscaleMode::Nearest), ref::Model::Float);
                check(out.outside_reads == 0, "no read outside the rendered region");
            }
    }
    pass.shutdown();
    offscreen.shutdown();
    check(!mock_gpu::live, "released");
}

int main() {
    testProfiles();
    testConfig();
    testMapping();
    testDynamicResolution();
    testPassContracts();
    testSharpenArithmetic();
    testNoOutsideReads();
    std::printf("picascale: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
