// Host tests for the source-lighting module (src/lighting, src/engine/renderer/fog_curve). Built with
// ASan/UBSan by tests/lighting/CMakeLists.txt; scripts/test_lighting.sh runs it.
//   lighting_tests [lighting.dsl collision.dsc]   the real-map checks run only when both are given
// Writes temporary files into the current directory (the script runs it in its build directory).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "engine/renderer/fog_curve.h"
#include "lighting/lighting_file.h"
#include "lighting/lighting_sampler.h"
#include "lighting/lighting_system.h"
#include "lighting/preview/lighting_views.h"
#include "visuals/visual_zone.h"
#include "lighting_fixture.h"

using namespace ds;

static int g_failures = 0, g_checks = 0;
#define CHECK(cond)                                                                  \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

static bool near(float a, float b, float eps = 1e-5f) { return std::fabs(a - b) <= eps; }

static bool finiteLight(const lighting::CharacterLight& l) {
    const float* p = &l.sh[0][0];
    for (int i = 0; i < 12; i++)
        if (!std::isfinite(p[i])) return false;
    for (int k = 0; k < 3; k++)
        if (!std::isfinite(l.key_dir[k]) || !std::isfinite(l.key_color[k])) return false;
    return true;
}

// ---- file helpers ----------------------------------------------------------------------------------

// Parses a copy of `f`; on success `out` owns the copy.
static LoadError parse(const std::vector<uint8_t>& f, LightingData* out) {
    uint8_t* p = fixture::mallocCopy(f);
    LoadError e = parseLighting(p, uint32_t(f.size()), out);
    if (e != LoadError::None) free(p);
    return e;
}

template <typename Edit>
static LoadError parseEdited(Edit edit) {
    fixture::Lighting l = fixture::standard();
    edit(l);
    LightingData d;
    LoadError e = parse(fixture::build(l), &d);
    freeLighting(&d);
    return e;
}

static LoadError parseBytes(const std::vector<uint8_t>& f) {
    LightingData d;
    LoadError e = parse(f, &d);
    freeLighting(&d);
    return e;
}

template <typename T, typename Edit>
static void editAt(std::vector<uint8_t>& f, uint32_t offset, Edit edit) {
    T v;
    memcpy(&v, f.data() + offset, sizeof(v));
    edit(v);
    memcpy(f.data() + offset, &v, sizeof(v));
}

static dsf::FileHeader header(const std::vector<uint8_t>& f) {
    dsf::FileHeader h;
    memcpy(&h, f.data(), sizeof(h));
    return h;
}

// Offset of the section table entry of `type` (0 if absent).
static uint32_t tableEntry(const std::vector<uint8_t>& f, uint32_t type) {
    const dsf::FileHeader h = header(f);
    for (uint32_t i = 0; i < h.section_count; i++) {
        const uint32_t at = h.section_table_offset + i * uint32_t(sizeof(dsf::SectionEntry));
        dsf::SectionEntry e;
        memcpy(&e, f.data() + at, sizeof(e));
        if (e.type == type) return at;
    }
    return 0;
}

static uint32_t payload(const std::vector<uint8_t>& f, uint32_t type) {
    dsf::SectionEntry e;
    memcpy(&e, f.data() + tableEntry(f, type), sizeof(e));
    return e.offset;
}

static bool writeFile(const char* path, const std::vector<uint8_t>& d) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    bool ok = d.empty() || fwrite(d.data(), 1, d.size(), f) == d.size();
    return fclose(f) == 0 && ok;
}

// ---- system helpers --------------------------------------------------------------------------------

struct Parts {
    const char* names[5] = {"hA", "hB", "hC", "hX", nullptr};
};
static const char* partName(const void* ctx, uint32_t i) { return static_cast<const Parts*>(ctx)->names[i]; }

static LightingConfig testConfig() {
    LightingConfig c;
    c.znear = 0.15f;
    c.zfar = 160.0f;
    c.fog_near = 25.0f;
    c.fog_far = 80.0f;
    c.scene_fog_color[0] = 0.479f;
    c.scene_fog_color[1] = 0.485f;
    c.scene_fog_color[2] = 0.499f;
    return c;
}

// The fog curve LightingSystem should build for a FogRecord (source part + the engine tail).
static FogCurve recordCurve(const dsl::FogRecord& f, const LightingConfig& c, float tail_fraction) {
    FogCurve k;
    memcpy(k.color, f.color, sizeof(k.color));
    k.begin = f.begin;
    k.end = f.end;
    k.density = f.density;
    k.tail_end = c.fog_far;
    k.tail_begin = c.fog_far * (1.0f - tail_fraction);
    return k;
}

static void lut(const FogCurve& c, const LightingConfig& cfg, float out[kFogLutEntries]) {
    fogVisibilityLut(c, cfg.znear, cfg.zfar, out);
}

static bool lutNear(const float* a, const float* b, float eps = 1e-5f) {
    for (int i = 0; i < kFogLutEntries; i++)
        if (!near(a[i], b[i], eps)) return false;
    return true;
}

static const float kEnvSh[3][4] = {{0.0f, 0.2f, 0.0f, 0.3f}, {0.0f, 0.2f, 0.0f, 0.3f}, {0.0f, 0.2f, 0.0f, 0.3f}};

// ---- fog curve -------------------------------------------------------------------------------------

static void testFogCurve() {
    CHECK(near(fogLutDepth(0.0f, 0.15f, 160.0f), 160.0f, 1e-3f));
    CHECK(near(fogLutDepth(1.0f, 0.15f, 160.0f), 0.15f, 1e-6f));

    // engineFogCurve reproduces Renderer::setupFog's original linear fog value for value.
    const float color[3] = {0.479f, 0.485f, 0.499f};
    const FogCurve e = engineFogCurve(25.0f, 80.0f, color);
    float vis[kFogLutEntries];
    fogVisibilityLut(e, 0.15f, 160.0f, vis);
    float mine[256], original[256];
    fogLutArray(vis, mine);
    for (int i = 0; i <= 128; i++) {
        float z = fogLutDepth(i / 128.0f, 0.15f, 160.0f);
        float v = (80.0f - z) / (80.0f - 25.0f);
        v = v < 0 ? 0 : (v > 1 ? 1 : v);
        if (i < 128) original[i] = v;
        if (i > 0) original[i + 127] = v - original[i - 1];
    }
    bool same = true;
    for (int i = 0; i < 256; i++) same = same && near(mine[i], original[i], 1e-6f);
    CHECK(same);
    CHECK(near(fogAmount(e, 10.0f), 0.0f) && near(fogAmount(e, 52.5f), 0.5f) && near(fogAmount(e, 80.0f), 1.0f) &&
          near(fogAmount(e, 200.0f), 1.0f));
    CHECK(e.color[1] == color[1]);
    const FogCurve black = engineFogCurve(25.0f, 80.0f, nullptr);
    CHECK(black.color[0] == 0.0f && black.color[2] == 0.0f);

    // Source fog with a density below 1 plus the engine tail.
    FogCurve c;
    c.begin = 10.0f;
    c.end = 60.0f;
    c.density = 0.2f;
    c.tail_begin = 60.0f;
    c.tail_end = 80.0f;
    CHECK(near(fogAmount(c, 5.0f), 0.0f));
    CHECK(near(fogAmount(c, 35.0f), 0.1f));
    CHECK(near(fogAmount(c, 60.0f), 0.2f));
    CHECK(near(fogAmount(c, 70.0f), 0.5f));  // the tail takes over
    CHECK(near(fogAmount(c, 80.0f), 1.0f) && near(fogAmount(c, 500.0f), 1.0f));
    c.density = 2.0f;  // clamped
    CHECK(near(fogAmount(c, 60.0f), 1.0f));
    c.density = 0.5f;
    c.end = c.begin;  // degenerate ramp: only the tail
    CHECK(near(fogAmount(c, 50.0f), 0.0f) && near(fogAmount(c, 70.0f), 0.5f));
    c.tail_end = c.tail_begin;  // no tail, no ramp: no fog
    CHECK(near(fogAmount(c, 1000.0f), 0.0f));

    // Visibility is monotonic in depth for a monotonic curve (LUT position 0 = far plane).
    c = FogCurve();
    c.begin = -20.0f;
    c.end = 300.0f;
    c.density = 1.0f;
    c.tail_begin = 60.0f;
    c.tail_end = 80.0f;
    fogVisibilityLut(c, 0.15f, 160.0f, vis);
    bool mono = true;
    for (int i = 1; i < kFogLutEntries; i++) mono = mono && vis[i] >= vis[i - 1];
    CHECK(mono);
    CHECK(near(vis[0], 0.0f) && vis[128] > 0.93f && vis[128] < 0.94f);

    // FogLut_FromArray layout.
    for (int i = 0; i < kFogLutEntries; i++) vis[i] = float(i * i);
    fogLutArray(vis, mine);
    CHECK(mine[0] == 0.0f && mine[127] == 127.0f * 127.0f);
    CHECK(mine[128] == 1.0f && mine[255] == 128.0f * 128.0f - 127.0f * 127.0f);
}

// ---- sampler ---------------------------------------------------------------------------------------

static void testShDirectional() {
    float sh[3][4] = {};
    const float rgb[3] = {1.0f, 2.0f, 3.0f};
    lighting::shAddDirectional(sh, rgb, Vec3(0, 1, 0), 0.5f);
    for (int c = 0; c < 3; c++) {
        const float k = rgb[c] * 0.5f;
        CHECK(near(sh[c][0], 0.0f) && near(sh[c][1], 0.5f * k) && near(sh[c][2], 0.0f) && near(sh[c][3], 0.25f * k));
        CHECK(near(sh[c][1] + sh[c][3], 0.75f * k));   // facing the light
        CHECK(near(-sh[c][1] + sh[c][3], -0.25f * k));  // facing away (L1 ringing, as the original SH path)
    }

    // 0.25 + 0.5 n.L is the least-squares L1 fit of max(0, n.L) over the sphere (Fibonacci quadrature).
    const int n = 20000;
    double a = 0, b = 0, aa = 0, ab = 0, bb = 0, ya = 0, yb = 0;
    for (int i = 0; i < n; i++) {
        const double y = 1.0 - 2.0 * (i + 0.5) / n;  // n.L for L = up
        const double f = y > 0 ? y : 0;
        a = 1.0;
        b = y;
        aa += a * a;
        ab += a * b;
        bb += b * b;
        ya += f * a;
        yb += f * b;
    }
    const double det = aa * bb - ab * ab;
    const double c0 = (ya * bb - yb * ab) / det, c1 = (yb * aa - ya * ab) / det;
    CHECK(std::fabs(c0 - 0.25) < 1e-3 && std::fabs(c1 - 0.5) < 1e-3);
}

static void testAttenuation() {
    CHECK(lighting::pointAttenuation(0.0f, 0.5f, 3.5f) == 1.0f);
    CHECK(lighting::pointAttenuation(0.5f, 0.5f, 3.5f) == 1.0f);
    CHECK(near(lighting::pointAttenuation(2.0f, 0.5f, 3.5f), 0.5f));
    CHECK(lighting::pointAttenuation(3.5f, 0.5f, 3.5f) == 0.0f);
    CHECK(lighting::pointAttenuation(9.0f, 0.5f, 3.5f) == 0.0f);
    CHECK(lighting::pointAttenuation(NAN, 0.5f, 3.5f) == 0.0f);
    CHECK(lighting::pointAttenuation(1.0f, 2.0f, 2.0f) == 1.0f);  // no fade band: a hard edge, no division
    CHECK(lighting::pointAttenuation(2.0f, 2.0f, 2.0f) == 0.0f);
    float prev = 1.0f;
    bool mono = true;
    for (int i = 0; i <= 400; i++) {
        const float w = lighting::pointAttenuation(i * 0.01f, 0.5f, 3.5f);
        mono = mono && w <= prev && w >= 0.0f;
        prev = w;
    }
    CHECK(mono);
}

static uint32_t g_rng = 12345;
static float rnd() {
    g_rng = g_rng * 1664525u + 1013904223u;
    return float(g_rng >> 8) / float(1u << 24);
}

static void testSelection() {
    const fixture::Lighting l = fixture::standard();
    lighting::PointSample s[lighting::kMaxPointLights];
    uint32_t considered = 99;
    int n = lighting::selectPointLights(l.points.data(), uint32_t(l.points.size()), Vec3(0, 1, 0), 4, s, &considered);
    CHECK(n == 2 && considered == 2);
    CHECK(n == 2 && s[0].index == 0 && s[1].index == 1);  // equal strength: lower index first
    CHECK(n == 2 && s[0].weight == 1.0f && s[1].weight == 1.0f);
    CHECK(n == 2 && s[0].to_light.y == 1.0f);              // at the light: no direction, "up"
    CHECK(n == 2 && near(s[1].to_light.x, 1.0f) && near(s[1].to_light.y, 0.0f));
    CHECK(lighting::selectPointLights(l.points.data(), 3, Vec3(0, 1, 0), 1, s) == 1 && s[0].index == 0);
    CHECK(lighting::selectPointLights(l.points.data(), 3, Vec3(0, 1, 0), 0, s) == 0);
    CHECK(lighting::selectPointLights(l.points.data(), 3, Vec3(0, 1, 0), -3, s) == 0);
    CHECK(lighting::selectPointLights(nullptr, 0, Vec3(0, 1, 0), 4, s) == 0);
    CHECK(lighting::selectPointLights(l.points.data(), 3, Vec3(25, 1, 0), 4, s, &considered) == 0 && considered == 0);
    // Weight follows the distance: 3 m from light 1 (fade 2..5) -> 2/3.
    n = lighting::selectPointLights(l.points.data(), 3, Vec3(5, 1, 0), 4, s);
    CHECK(n == 1 && s[0].index == 1 && near(s[0].weight, 2.0f / 3.0f));

    // Equal lights at one spot: the bound holds and the order is the index order.
    std::vector<dsl::PointLightRecord> same(12, fixture::point(1, 1, 1, 0.5f, 1.0f, 4.0f));
    n = lighting::selectPointLights(same.data(), 12, Vec3(1, 1, 2), 100, s);
    CHECK(n == lighting::kMaxPointLights);
    bool order = true;
    for (int i = 0; i < n; i++) order = order && s[i].index == uint32_t(i);
    CHECK(order);

    // Random scenes against a brute-force reference: the k strongest, strongest first, ties by index.
    std::vector<dsl::PointLightRecord> lights;
    for (int i = 0; i < 64; i++) {
        dsl::PointLightRecord p = fixture::point(rnd() * 20 - 10, rnd() * 4, rnd() * 20 - 10, 0.1f + rnd(), 0, 0);
        p.fade_begin = rnd() * 2.0f;
        p.fade_end = p.fade_begin + 0.5f + rnd() * 4.0f;
        if (i % 7 == 0 && i) p = lights[size_t(i - 1)];  // exact duplicates for ties
        lights.push_back(p);
    }
    bool all = true;
    int total = 0;
    for (int q = 0; q < 300; q++) {
        const Vec3 p(rnd() * 24 - 12, rnd() * 4, rnd() * 24 - 12);
        const int k = 1 + q % 10;  // 1..10; > kMaxPointLights is clamped
        struct Ref {
            uint32_t index;
            float weight, strength;
        };
        std::vector<Ref> ref;
        for (uint32_t i = 0; i < lights.size(); i++) {
            const dsl::PointLightRecord& r = lights[i];
            const Vec3 d(r.pos[0] - p.x, r.pos[1] - p.y, r.pos[2] - p.z);
            const float w = lighting::pointAttenuation(std::sqrt(dot(d, d)), r.fade_begin, r.fade_end);
            if (w <= 0) continue;
            const float cmax = std::max(r.color[0], std::max(r.color[1], r.color[2]));
            ref.push_back({i, w, w * cmax});
        }
        std::stable_sort(ref.begin(), ref.end(), [](const Ref& a, const Ref& b) { return a.strength > b.strength; });
        const int want = std::min<int>(int(ref.size()), std::min(k, lighting::kMaxPointLights));
        n = lighting::selectPointLights(lights.data(), uint32_t(lights.size()), p, k, s);
        all = all && n == want;
        for (int i = 0; all && i < n; i++) all = s[i].index == ref[size_t(i)].index && s[i].weight == ref[size_t(i)].weight;
        total += n;
    }
    CHECK(all);
    CHECK(total > 100);  // the random scenes actually exercised the selection
}

static void testZoneMath() {
    lighting::ZoneLight a{}, b{}, o{};
    a.key_dir[0] = 1.0f;
    b.key_dir[1] = 1.0f;
    for (int c = 0; c < 3; c++) {
        a.sh[c][3] = 0.2f;
        b.sh[c][3] = 0.6f;
        a.key_color[c] = 1.0f;
        b.key_color[c] = 3.0f;
        a.env_scale[c] = 0.0f;
        b.env_scale[c] = 1.0f;
    }
    lighting::lerpZone(a, b, 0.0f, &o);
    CHECK(o.sh[0][3] == 0.2f && o.key_dir[0] == 1.0f && o.key_color[2] == 1.0f);
    lighting::lerpZone(a, b, 1.0f, &o);
    CHECK(o.sh[1][3] == 0.6f && o.key_dir[1] == 1.0f && o.env_scale[0] == 1.0f);
    lighting::lerpZone(a, b, 0.5f, &o);
    CHECK(near(o.sh[2][3], 0.4f) && near(o.key_color[0], 2.0f) && near(o.env_scale[1], 0.5f));
    CHECK(near(o.key_dir[0], std::sqrt(0.5f)) && near(o.key_dir[1], std::sqrt(0.5f)));  // renormalised
    lighting::lerpZone(a, b, 7.0f, &o);  // clamped
    CHECK(o.sh[0][3] == 0.6f);
    lighting::lerpZone(a, b, -1.0f, &o);
    CHECK(o.sh[0][3] == 0.2f);
    b.key_dir[0] = -1.0f;  // opposite directions: the midpoint degenerates, b's direction is used
    b.key_dir[1] = 0.0f;
    lighting::lerpZone(a, b, 0.5f, &o);
    CHECK(o.key_dir[0] == -1.0f && o.key_dir[1] == 0.0f);

    // compose: zone SH + env_scale * scene SH + the selected lights.
    const fixture::Lighting l = fixture::standard();
    lighting::ZoneLight z;
    lighting::zoneFromRecord(l.chars[0], &z);
    lighting::PointSample s[lighting::kMaxPointLights];
    const int n = lighting::selectPointLights(l.points.data(), 3, Vec3(0, 1, 0), 4, s);
    lighting::CharacterLight out;
    lighting::composeCharacterLight(z, kEnvSh, l.points.data(), s, n, &out);
    const float r = l.points[0].color[0];
    CHECK(near(out.sh[0][0], 0.5f * r));                          // light 1 is along +x
    CHECK(near(out.sh[0][1], 0.02f + 0.5f * 0.2f + 0.5f * r));    // zone + env + light 0 ("up")
    CHECK(near(out.sh[0][3], 0.2f + 0.5f * 0.3f + 2 * 0.25f * r));
    CHECK(near(out.sh[2][3], 0.2f + 0.5f * 0.3f + 2 * 0.25f * l.points[0].color[2]));
    CHECK(out.key_dir[1] == 1.0f && out.key_color[0] == 0.6f);
    lighting::composeCharacterLight(z, kEnvSh, l.points.data(), s, 0, &out);
    CHECK(near(out.sh[0][3], 0.35f) && near(out.sh[0][0], 0.0f));
}

// ---- file ------------------------------------------------------------------------------------------

static void testFileValid() {
    const fixture::Lighting l = fixture::standard();
    const std::vector<uint8_t> f = fixture::build(l);
    CHECK(f.size() % 4 == 0);
    LightingData d;
    CHECK(parse(f, &d) == LoadError::None);
    CHECK(d.zone_count == 3 && d.char_light_count == 2 && d.fog_count == 2 && d.point_count == 3);
    CHECK(d.info && near(d.info->exposure, 0.12f) && !strcmp(d.info->map_id, "m00_00_00_00"));
    CHECK(d.zones && !strcmp(d.zones[1].part_name, "hB") && d.zones[1].world_fog == dsl::kNoRecord);
    CHECK(d.char_lights && d.char_lights[1].src_row == 35);
    CHECK(d.points && !strcmp(d.points[0].name, "torch"));
    CHECK(d.size == f.size() && d.data);
    freeLighting(&d);
    CHECK(!d.data && !d.info && d.zone_count == 0);
    freeLighting(&d);  // twice is harmless

    // Empty tables are valid (a map without zones or lights).
    CHECK(parseEdited([](fixture::Lighting& x) {
              x.zones.clear();
              x.points.clear();
          }) == LoadError::None);
    CHECK(parseEdited([](fixture::Lighting& x) { x.info.default_light = 1; }) == LoadError::None);
    CHECK(parseEdited([](fixture::Lighting& x) {
              x.fogs[1].end = x.fogs[1].begin;
              x.fogs[1].flags = 0;
          }) == LoadError::None);  // an inactive fog may be degenerate
}

static void testFileContainer() {
    const std::vector<uint8_t> good = fixture::build(fixture::standard());
    std::vector<uint8_t> f = good;
    editAt<uint32_t>(f, 0, [](uint32_t& m) { m = dsf::fourcc('D', 'S', 'M', '1'); });
    CHECK(parseBytes(f) == LoadError::BadMagic);
    f = good;
    editAt<uint16_t>(f, 4, [](uint16_t& v) { v = 2; });
    CHECK(parseBytes(f) == LoadError::BadVersion);
    f = good;
    editAt<uint16_t>(f, 6, [](uint16_t& v) { v = 36; });
    CHECK(parseBytes(f) == LoadError::BadSectionTable);
    f = good;
    f.resize(f.size() - 4);
    CHECK(parseBytes(f) == LoadError::Truncated);
    f = good;
    f.push_back(0);
    CHECK(parseBytes(f) == LoadError::Truncated);
    f.assign(good.begin(), good.begin() + 20);
    CHECK(parseBytes(f) == LoadError::Truncated);
    f.clear();
    CHECK(parseBytes(f) == LoadError::Truncated);
    LightingData d;
    CHECK(parseLighting(nullptr, 100, &d) == LoadError::Truncated);

    f = good;
    f[payload(f, dsl::kSecZones) + 1] ^= 0x20;  // payload byte: the CRC catches it
    CHECK(parseBytes(f) == LoadError::CrcMismatch);
    f = good;
    editAt<uint32_t>(f, 24, [](uint32_t& c) { c ^= 1; });
    CHECK(parseBytes(f) == LoadError::CrcMismatch);
    f = good;
    editAt<uint32_t>(f, 12, [](uint32_t& n) { n = 17; });
    CHECK(parseBytes(f) == LoadError::BadSectionTable);
    f = good;
    editAt<uint32_t>(f, 20, [&](uint32_t& e) { e = uint32_t(good.size()) + 4; });  // meta_end past the file
    CHECK(parseBytes(f) == LoadError::BadSectionTable);

    // Section table damage (CRC recomputed so the structure checks are what fails).
    f = good;
    editAt<dsf::SectionEntry>(f, tableEntry(f, dsl::kSecZones), [](dsf::SectionEntry& e) { e.offset += 2; });
    fixture::fixCrc(f);
    CHECK(parseBytes(f) == LoadError::BadSectionTable);
    f = good;
    editAt<dsf::SectionEntry>(f, tableEntry(f, dsl::kSecZones), [](dsf::SectionEntry& e) { e.count += 1; });
    fixture::fixCrc(f);
    CHECK(parseBytes(f) == LoadError::BadSectionTable);
    f = good;
    editAt<dsf::SectionEntry>(f, tableEntry(f, dsl::kSecPoints), [&](dsf::SectionEntry& e) {
        e.offset = header(good).meta_end;
    });
    fixture::fixCrc(f);
    CHECK(parseBytes(f) == LoadError::BadSectionTable);
    f = good;
    editAt<dsf::SectionEntry>(f, tableEntry(f, dsl::kSecFogs), [](dsf::SectionEntry& e) { e.offset = 32; });
    fixture::fixCrc(f);
    CHECK(parseBytes(f) == LoadError::BadSectionTable);  // overlaps the table
    f = good;
    editAt<dsf::SectionEntry>(f, tableEntry(f, dsl::kSecInfo), [](dsf::SectionEntry& e) {
        e.count = 0;
        e.size = 0;
    });
    fixture::fixCrc(f);
    CHECK(parseBytes(f) == LoadError::BadSectionTable);
    f = good;
    editAt<dsf::SectionEntry>(f, tableEntry(f, dsl::kSecPoints), [](dsf::SectionEntry& e) {
        e.type = dsf::fourcc('X', 'X', 'X', 'X');
    });
    fixture::fixCrc(f);
    CHECK(parseBytes(f) == LoadError::MissingSection);
    CHECK(parseEdited([](fixture::Lighting& x) { x.drop_points_section = true; }) == LoadError::MissingSection);
    f = good;
    editAt<dsl::LightingInfo>(f, payload(f, dsl::kSecInfo), [](dsl::LightingInfo& i) { i.zone_count = 2; });
    fixture::fixCrc(f);
    CHECK(parseBytes(f) == LoadError::BadSectionTable);
}

static void testFileValues() {
    using L = fixture::Lighting;
    const LoadError R = LoadError::BadReference;
    // references
    CHECK(parseEdited([](L& x) { x.zones[0].char_light = 2; }) == R);
    CHECK(parseEdited([](L& x) { x.zones[1].char_fog = 7; }) == R);
    CHECK(parseEdited([](L& x) { x.zones[1].world_fog = 2; }) == R);
    CHECK(parseEdited([](L& x) { x.info.default_light = 2; }) == R);
    CHECK(parseEdited([](L& x) { x.info.default_fog = 5; }) == R);
    CHECK(parseEdited([](L& x) { memset(x.zones[2].part_name, 'h', sizeof(x.zones[2].part_name)); }) == R);
    CHECK(parseEdited([](L& x) { memset(x.points[1].name, 't', sizeof(x.points[1].name)); }) == R);
    // header values
    CHECK(parseEdited([](L& x) { x.info.exposure = NAN; }) == R);
    CHECK(parseEdited([](L& x) { x.info.exposure = 0.0f; }) == R);
    CHECK(parseEdited([](L& x) { x.info.exposure = -1.0f; }) == R);
    CHECK(parseEdited([](L& x) { x.info.env_gain = INFINITY; }) == R);
    CHECK(parseEdited([](L& x) { x.info.blend_seconds = -0.5f; }) == R);
    CHECK(parseEdited([](L& x) { x.info.blend_seconds = 61.0f; }) == R);
    CHECK(parseEdited([](L& x) { x.info.fog_tail_fraction = 1.5f; }) == R);
    CHECK(parseEdited([](L& x) { x.info.max_point_lights = 17; }) == R);
    // character records
    CHECK(parseEdited([](L& x) { x.chars[0].sh[1][2] = NAN; }) == R);
    CHECK(parseEdited([](L& x) { x.chars[0].sh[0][3] = -0.1f; }) == R);
    CHECK(parseEdited([](L& x) { x.chars[0].sh[2][0] = -1e30f; }) == R);
    CHECK(parseEdited([](L& x) { x.chars[0].sh[2][0] = -1.5f; }) == LoadError::None);
    CHECK(parseEdited([](L& x) { x.chars[1].key_dir[1] = 0.0f; }) == R);
    CHECK(parseEdited([](L& x) { x.chars[1].key_dir[1] = 2.0f; }) == R);
    CHECK(parseEdited([](L& x) { x.chars[1].key_color[2] = -1.0f; }) == R);
    CHECK(parseEdited([](L& x) { x.chars[1].env_scale[0] = 100.0f; }) == R);
    // fog records
    CHECK(parseEdited([](L& x) { x.fogs[0].density = 1.5f; }) == R);
    CHECK(parseEdited([](L& x) { x.fogs[0].density = -0.1f; }) == R);
    CHECK(parseEdited([](L& x) { x.fogs[0].color[1] = 1.2f; }) == R);
    CHECK(parseEdited([](L& x) { x.fogs[1].end = x.fogs[1].begin; }) == R);
    CHECK(parseEdited([](L& x) { x.fogs[1].begin = NAN; }) == R);
    // point lights
    CHECK(parseEdited([](L& x) { x.points[0].fade_end = 0.0f; }) == R);
    CHECK(parseEdited([](L& x) { x.points[0].fade_begin = -1.0f; }) == R);
    CHECK(parseEdited([](L& x) { x.points[0].fade_begin = 9.0f; }) == R);
    CHECK(parseEdited([](L& x) { x.points[0].fade_end = 2000.0f; }) == R);
    CHECK(parseEdited([](L& x) { x.points[2].pos[1] = INFINITY; }) == R);
    CHECK(parseEdited([](L& x) { x.points[2].color[0] = NAN; }) == R);
}

static void testFileLoad() {
    LightingData d;
    CHECK(loadLighting("lighting_tests_missing.dsl", &d) == LoadError::FileNotFound && !d.data);
    const std::vector<uint8_t> good = fixture::build(fixture::standard());
    CHECK(writeFile("lighting_tests_tmp.dsl", good));
    CHECK(loadLighting("lighting_tests_tmp.dsl", &d) == LoadError::None && d.zone_count == 3);
    freeLighting(&d);
    CHECK(writeFile("lighting_tests_tmp.dsl", std::vector<uint8_t>(good.begin(), good.begin() + 10)));
    CHECK(loadLighting("lighting_tests_tmp.dsl", &d) == LoadError::Truncated && !d.data);
    CHECK(writeFile("lighting_tests_tmp.dsl", std::vector<uint8_t>((1u << 20) + 4, 0)));
    CHECK(loadLighting("lighting_tests_tmp.dsl", &d) == LoadError::Truncated && !d.data);
    std::vector<uint8_t> bad = good;
    bad[100] ^= 1;
    CHECK(writeFile("lighting_tests_tmp.dsl", bad));
    CHECK(loadLighting("lighting_tests_tmp.dsl", &d) == LoadError::CrcMismatch && !d.data);
    remove("lighting_tests_tmp.dsl");
}

// Every single-bit flip either fails validation or yields data the runtime handles without memory
// errors (ASan) and without non-finite output.
static void testFileFuzz() {
    const std::vector<uint8_t> good = fixture::build(fixture::standard());
    Parts parts;
    int accepted = 0, rejected = 0;
    bool finite = true;
    for (size_t at = 0; at < good.size(); at++) {
        for (int bit = 0; bit < 8; bit++) {
            std::vector<uint8_t> f = good;
            f[at] ^= uint8_t(1u << bit);
            if (at >= sizeof(dsf::FileHeader)) fixture::fixCrc(f);
            LightingData d;
            if (parse(f, &d) != LoadError::None) {
                rejected++;
                continue;
            }
            accepted++;
            LightingSystem sys;
            if (sys.init(&d, partName, &parts, 5, testConfig())) {
                for (int step = 0; step < 8; step++) {
                    sys.update(step % 5, 0.3f);
                    lighting::CharacterLight out;
                    if (sys.characterLight(Vec3(1, 1, 0), kEnvSh, &out)) finite = finite && finiteLight(out);
                    const FogOverride* w = sys.worldFog();
                    if (w)
                        for (int i = 0; i < kFogLutEntries; i++) finite = finite && std::isfinite(w->visibility[i]);
                }
            }
            sys.shutdown();
            freeLighting(&d);
        }
    }
    CHECK(finite);
    CHECK(accepted > 0 && rejected > 0);
    printf("  fuzz: %d bit flips accepted (harmless values), %d rejected\n", accepted, rejected);
}

// ---- system ----------------------------------------------------------------------------------------

struct Fixture {
    fixture::Lighting src = fixture::standard();
    LightingData data;
    Parts parts;
    LightingSystem sys;
    LightingConfig cfg = testConfig();
    bool ok = false;
    explicit Fixture(void (*edit)(fixture::Lighting&) = nullptr, void (*conf)(LightingConfig&) = nullptr) {
        if (edit) edit(src);
        if (conf) conf(cfg);
        ok = parse(fixture::build(src), &data) == LoadError::None &&
             sys.init(&data, partName, &parts, 5, cfg);
    }
    ~Fixture() {
        sys.shutdown();
        freeLighting(&data);
    }
    lighting::CharacterLight light(const Vec3& at = Vec3(10, 1, 10), bool* got = nullptr) {
        lighting::CharacterLight out{};
        const bool r = sys.characterLight(at, kEnvSh, &out);
        if (got) *got = r;
        return out;
    }
};

static void testSystemZones() {
    Fixture fx;
    CHECK(fx.ok && fx.sys.ready());
    CHECK(fx.sys.zoneOfPart(0) == 0 && fx.sys.zoneOfPart(1) == 1 && fx.sys.zoneOfPart(2) == 2);
    CHECK(fx.sys.zoneOfPart(3) == -1 && fx.sys.zoneOfPart(4) == -1);  // unknown name, no name
    CHECK(fx.sys.zoneOfPart(-1) == -1 && fx.sys.zoneOfPart(5) == -1 && fx.sys.zoneOfPart(1000) == -1);
    CHECK(fx.sys.zone(1) && !strcmp(fx.sys.zone(1)->part_name, "hB") && !fx.sys.zone(3) && !fx.sys.zone(-1));
    CHECK(fx.sys.maxPointLights() == 4);

    // Before any zone: no override anywhere (the original path).
    bool got = true;
    fx.light(Vec3(10, 1, 10), &got);
    CHECK(!got && !fx.sys.worldFog() && !fx.sys.characterFog());
    fx.sys.update(3, 1.0f / 30);  // unknown part
    fx.sys.update(-1, 1.0f / 30);
    fx.light(Vec3(10, 1, 10), &got);
    CHECK(!got && fx.sys.currentZone() == -1 && fx.sys.stats().unknown_parts == 1);
    CHECK(!fx.sys.worldFog());

    // First zone: snaps (no blend from nothing).
    fx.sys.update(0, 1.0f / 30);
    CHECK(fx.sys.currentZone() == 0 && fx.sys.blend() == 1.0f && fx.sys.stats().zone_changes == 1);
    lighting::CharacterLight l = fx.light(Vec3(10, 1, 10), &got);
    CHECK(got);
    CHECK(near(l.sh[0][1], 0.02f + 0.1f) && near(l.sh[1][3], 0.2f + 0.15f) && near(l.sh[2][0], 0.0f));
    CHECK(l.key_dir[1] == 1.0f && l.key_color[0] == 0.6f);
    float want[kFogLutEntries], orig[kFogLutEntries], fog1[kFogLutEntries], mid[kFogLutEntries];
    lut(recordCurve(fx.src.fogs[0], fx.cfg, 0.25f), fx.cfg, want);
    lut(engineFogCurve(fx.cfg.fog_near, fx.cfg.fog_far, fx.cfg.scene_fog_color), fx.cfg, orig);
    lut(recordCurve(fx.src.fogs[1], fx.cfg, 0.25f), fx.cfg, fog1);
    const FogOverride* w = fx.sys.worldFog();
    CHECK(w && lutNear(w->visibility, want) && w->color[0] == fx.src.fogs[0].color[0]);
    CHECK(fx.sys.characterFog() && lutNear(fx.sys.characterFog()->visibility, want));

    // Zone B: blends over blend_seconds (1 s); the world goes back to the renderer's fog.
    fx.sys.update(1, 0.5f);
    CHECK(fx.sys.currentZone() == 1 && near(fx.sys.blend(), 0.5f));
    l = fx.light();
    CHECK(near(l.key_color[0], 0.5f) && near(l.sh[0][3], 0.25f + 0.15f));
    w = fx.sys.worldFog();
    for (int i = 0; i < kFogLutEntries; i++) mid[i] = 0.5f * (want[i] + orig[i]);
    CHECK(w && lutNear(w->visibility, mid) && near(w->color[1], 0.5f * (fx.src.fogs[0].color[1] + 0.485f)));
    const FogOverride* c = fx.sys.characterFog();
    for (int i = 0; i < kFogLutEntries; i++) mid[i] = 0.5f * (want[i] + fog1[i]);
    CHECK(c && c != w && lutNear(c->visibility, mid));
    const uint32_t rev = c ? c->revision : 0;

    fx.sys.update(1, 0.6f);  // settles (clamped to 1)
    CHECK(fx.sys.blend() == 1.0f);
    l = fx.light();
    CHECK(near(l.key_color[0], 0.4f) && near(l.sh[0][3], 0.3f + 0.15f));
    CHECK(!fx.sys.worldFog());  // settled on the renderer's own fog: no override
    c = fx.sys.characterFog();
    CHECK(c && lutNear(c->visibility, fog1) && c->revision != rev);

    // Settled: no LUT work, the revision stays (the renderer keeps its cached C3D_FogLut).
    const uint32_t rebuilds = fx.sys.stats().fog_rebuilds;
    const uint32_t rev2 = c ? c->revision : 0;
    for (int i = 0; i < 10; i++) fx.sys.update(1, 1.0f / 30);
    CHECK(fx.sys.stats().fog_rebuilds == rebuilds && fx.sys.characterFog() &&
          fx.sys.characterFog()->revision == rev2);
    CHECK(fx.sys.stats().zone_changes == 2);

    // A zone without records keeps the current light (no jump back to an earlier zone).
    fx.sys.update(2, 0.0f);
    l = fx.light();
    CHECK(fx.sys.currentZone() == 2 && near(l.key_color[0], 0.4f) && near(l.sh[0][3], 0.3f + 0.15f));
    fx.sys.update(2, 2.0f);
    CHECK(!fx.sys.worldFog() && !fx.sys.characterFog());  // both back to the renderer's fog
    CHECK(near(fx.light().key_color[0], 0.4f));

    // An unknown part keeps the zone.
    fx.sys.update(3, 1.0f / 30);
    CHECK(fx.sys.currentZone() == 2);
}

static void testSystemInterruptedBlend() {
    Fixture fx;
    CHECK(fx.ok);
    fx.sys.update(1, 0.1f);  // first zone B, snapped
    fx.sys.update(0, 0.25f);  // towards A, a quarter of the way
    CHECK(near(fx.sys.blend(), 0.25f));
    const lighting::CharacterLight before = fx.light();
    CHECK(near(before.key_color[0], 0.45f));
    const FogOverride* w = fx.sys.worldFog();
    CHECK(w != nullptr);
    float vis[kFogLutEntries], color[3];
    if (w) {
        memcpy(vis, w->visibility, sizeof(vis));
        memcpy(color, w->color, sizeof(color));
    }
    fx.sys.update(1, 0.0f);  // back to B before the blend ended: continues from what is on screen
    CHECK(fx.sys.blend() == 0.0f);
    const lighting::CharacterLight after = fx.light();
    bool cont = true;
    for (int i = 0; i < 12; i++) cont = cont && near((&after.sh[0][0])[i], (&before.sh[0][0])[i], 1e-7f);
    for (int k = 0; k < 3; k++)
        cont = cont && near(after.key_color[k], before.key_color[k], 1e-7f) &&
               near(after.key_dir[k], before.key_dir[k], 1e-7f);
    CHECK(cont);
    w = fx.sys.worldFog();
    CHECK(w && !memcmp(w->visibility, vis, sizeof(vis)) && !memcmp(w->color, color, sizeof(color)));
    fx.sys.update(1, 0.5f);
    CHECK(near(fx.light().key_color[0], 0.45f + (0.4f - 0.45f) * 0.5f));
    fx.sys.update(1, 0.5f);
    CHECK(near(fx.light().key_color[0], 0.4f) && !fx.sys.worldFog());
}

static void testSystemPointLights() {
    {
        Fixture fx;
        fx.sys.update(0, 0.1f);
        const lighting::CharacterLight l = fx.light(Vec3(0, 1, 0));
        const float r = fx.src.points[0].color[0];
        CHECK(near(l.sh[0][0], 0.5f * r) && near(l.sh[0][3], 0.35f + 0.5f * r));
        CHECK(fx.sys.stats().char_queries == 1 && fx.sys.stats().lights_applied == 2 &&
              fx.sys.stats().max_lights_one_char == 2 && fx.sys.stats().lights_considered == 2);
        fx.light(Vec3(30, 1, 0));
        CHECK(fx.sys.stats().char_queries == 2 && fx.sys.stats().lights_applied == 2);
        fx.sys.update(0, 0.1f);  // per-frame counters reset
        CHECK(fx.sys.stats().char_queries == 0 && fx.sys.stats().lights_applied == 0);
    }
    {
        Fixture fx(nullptr, [](LightingConfig& c) { c.max_point_lights = 1; });
        fx.sys.update(0, 0.1f);
        fx.light(Vec3(0, 1, 0));
        CHECK(fx.sys.maxPointLights() == 1 && fx.sys.stats().lights_applied == 1);
    }
    {
        Fixture fx(nullptr, [](LightingConfig& c) { c.max_point_lights = 50; });
        CHECK(fx.sys.maxPointLights() == uint32_t(lighting::kMaxPointLights));
    }
    {
        Fixture fx(nullptr, [](LightingConfig& c) { c.point_lights = false; });
        fx.sys.update(0, 0.1f);
        const lighting::CharacterLight l = fx.light(Vec3(0, 1, 0));
        CHECK(near(l.sh[0][3], 0.35f) && fx.sys.stats().lights_applied == 0);
    }
    {
        Fixture fx([](fixture::Lighting& x) { x.info.max_point_lights = 0; });
        fx.sys.update(0, 0.1f);
        fx.light(Vec3(0, 1, 0));
        CHECK(fx.sys.stats().lights_applied == 0);
    }
}

// Cast Light: the lamp of the floor's point light row, at the caster's side.
static void withLamp(fixture::Lighting& x) {
    x.zones[0].src_point = 4;
    x.zones[1].src_point = 9;
    x.lamps = {fixture::point(0, 0, 0, 0.8f, 1.0f, 5.0f)};
    x.lamps[0].src_row = 4 + dsl::kLampRow;
    x.points.clear();
}
static void testSystemLamp() {
    Fixture fx(withLamp);
    fx.sys.update(0, 0.1f);
    const float dark = fx.light(Vec3(0, 1, 0)).sh[0][3];
    const Vec3 at(0, 1, 0);
    fx.sys.setLamp(&at);
    CHECK(fx.sys.lampLit());
    CHECK(near(fx.light(Vec3(0, 1, 0)).sh[0][3], dark + 0.25f * 0.8f));  // the constant of a clamped cosine; fade 1 up to a metre
    const float side = fx.light(Vec3(3, 1, 0)).sh[0][3];
    CHECK(side > dark && side < dark + 0.25f * 0.8f);
    CHECK(near(fx.light(Vec3(6, 1, 0)).sh[0][3], dark));
    fx.sys.setLamp(nullptr);
    CHECK(!fx.sys.lampLit() && near(fx.light(Vec3(0, 1, 0)).sh[0][3], dark));
    // A floor whose lamp the file does not hold, and a file without lamps.
    fx.sys.update(1, 0.1f);
    fx.sys.setLamp(&at);
    CHECK(!fx.sys.lampLit());
    Fixture none;
    none.sys.update(0, 0.1f);
    none.sys.setLamp(&at);
    CHECK(!none.sys.lampLit());
    CHECK(parseEdited([](fixture::Lighting& x) { withLamp(x); x.lamps[0].fade_end = -1; }) == LoadError::BadReference);
}

// A second set of lights: what the lightmaps are multiplied by, one value per drawn part.
static void withTints(fixture::Lighting& x) {
    x.world = {x.zones[0], x.zones[0]};
    std::snprintf(x.world[1].part_name, sizeof(x.world[1].part_name), "m0001B0_0000");
    x.tints = {0xFF808080u, 0xFF907030u};
}
static void testSystemTints() {
    Fixture fx(withTints);
    CHECK(fx.sys.worldTint(fx.sys.worldZone("m0001B0_0000")) == 0xFF907030u && fx.sys.worldTint(nullptr) == 0);
    fx.sys.setEnabled(false);
    CHECK(fx.sys.worldTint(fx.data.world_zones + 1) == 0);
    Fixture first([](fixture::Lighting& x) { withTints(x); x.tints.clear(); });
    CHECK(first.sys.worldZone("m0001B0_0000") && first.sys.worldTint(first.data.world_zones + 1) == 0);
    CHECK(parseEdited([](fixture::Lighting& x) { withTints(x); x.tints.pop_back(); }) == LoadError::BadSectionTable);
}

static void testSystemSwitches() {
    {
        Fixture fx;
        fx.sys.update(0, 0.1f);
        fx.sys.setEnabled(false);
        bool got = true;
        fx.light(Vec3(10, 1, 10), &got);
        CHECK(!got && !fx.sys.worldFog() && !fx.sys.characterFog() && !fx.sys.enabled());
        fx.sys.update(1, 0.5f);  // keeps tracking zones while disabled
        fx.sys.setEnabled(true);
        CHECK(fx.sys.currentZone() == 1 && near(fx.light().key_color[0], 0.5f) && fx.sys.worldFog());
        lighting::CharacterLight out;
        CHECK(!fx.sys.characterLight(Vec3(), nullptr, &out));
    }
    {
        Fixture fx(nullptr, [](LightingConfig& c) { c.characters = false; });
        fx.sys.update(0, 0.1f);
        bool got = true;
        fx.light(Vec3(10, 1, 10), &got);
        CHECK(!got && fx.sys.worldFog());
    }
    {
        Fixture fx(nullptr, [](LightingConfig& c) { c.world_fog = false; });
        fx.sys.update(0, 0.1f);
        CHECK(!fx.sys.worldFog() && fx.sys.characterFog());
    }
    {
        Fixture fx(nullptr, [](LightingConfig& c) { c.char_fog = false; });
        fx.sys.update(0, 0.1f);
        CHECK(fx.sys.characterFog() == fx.sys.worldFog() && fx.sys.worldFog());
        fx.sys.update(1, 2.0f);  // B: character fog only in the file, switched off -> world (none)
        CHECK(!fx.sys.characterFog());
    }
    {
        // A default record lights characters before the first zone.
        Fixture fx([](fixture::Lighting& x) { x.info.default_light = 1; });
        bool got = false;
        lighting::CharacterLight l = fx.light(Vec3(10, 1, 10), &got);
        CHECK(got && near(l.key_color[0], 0.4f) && !fx.sys.worldFog());
        fx.sys.update(0, 0.1f);  // the first zone still snaps
        CHECK(near(fx.light().key_color[0], 0.6f));
    }
    {
        Fixture fx([](fixture::Lighting& x) { x.info.blend_seconds = 0.0f; });
        fx.sys.update(0, 0.1f);
        fx.sys.update(1, 0.01f);  // no blend time: switches at once
        CHECK(fx.sys.blend() == 1.0f && near(fx.light().key_color[0], 0.4f));
    }
    {
        Fixture fx;
        fx.sys.update(0, 0.1f);
        fx.sys.update(1, -1.0f);  // a bad dt finishes the blend instead of running backwards
        CHECK(fx.sys.blend() == 1.0f);
        fx.sys.update(0, NAN);
        CHECK(fx.sys.blend() == 1.0f && std::isfinite(fx.light().key_color[0]));
    }
}

static void testSystemLifecycle() {
    fixture::Lighting src = fixture::standard();
    LightingData d;
    CHECK(parse(fixture::build(src), &d) == LoadError::None);
    Parts parts;
    LightingConfig cfg = testConfig();
    LightingSystem sys;
    CHECK(!sys.ready() && !sys.worldFog() && !sys.characterFog());
    lighting::CharacterLight out;
    CHECK(!sys.characterLight(Vec3(), kEnvSh, &out));
    sys.update(0, 0.1f);  // no data: harmless
    CHECK(!sys.init(nullptr, partName, &parts, 5, cfg) && !sys.ready());
    CHECK(!sys.init(&d, nullptr, &parts, 5, cfg));
    LightingConfig bad = cfg;
    bad.zfar = bad.znear;
    CHECK(!sys.init(&d, partName, &parts, 5, bad));
    bad = cfg;
    bad.znear = 0.0f;
    CHECK(!sys.init(&d, partName, &parts, 5, bad));
    LightingData empty;
    CHECK(!sys.init(&empty, partName, &parts, 5, cfg));

    CHECK(sys.init(&d, partName, &parts, 5, cfg));
    sys.update(0, 0.1f);
    CHECK(sys.characterLight(Vec3(), kEnvSh, &out) && sys.worldFog());
    CHECK(sys.init(&d, partName, &parts, 5, cfg));  // re-init resets the state (and frees the old map)
    CHECK(sys.currentZone() == -1 && !sys.characterLight(Vec3(), kEnvSh, &out) && !sys.worldFog());
    CHECK(sys.stats().zone_changes == 0);
    sys.shutdown();
    CHECK(!sys.ready() && !sys.characterLight(Vec3(), kEnvSh, &out) && !sys.worldFog() && sys.zoneOfPart(0) == -1);
    sys.shutdown();
    CHECK(sys.init(&d, partName, &parts, 0, cfg));  // no collision parts: valid, never finds a zone
    sys.update(0, 0.1f);
    CHECK(sys.currentZone() == -1);
    sys.shutdown();
    freeLighting(&d);
}

static void testSystemDeterminism() {
    Fixture a, b;
    CHECK(a.ok && b.ok);
    uint32_t seed = 777;
    bool same = true;
    for (int i = 0; i < 400; i++) {
        seed = seed * 1103515245u + 12345u;
        const int part = int((seed >> 16) % 6) - 1;  // -1..4
        const float dt = float((seed >> 8) % 100) / 1000.0f;
        a.sys.update(part, dt);
        b.sys.update(part, dt);
        const Vec3 p(float(i % 7) - 3.0f, 1.0f, float(i % 5) - 2.0f);
        bool ga = false, gb = false;
        const lighting::CharacterLight la = a.light(p, &ga), lb = b.light(p, &gb);
        same = same && ga == gb && !memcmp(&la, &lb, sizeof(la));
        const FogOverride *wa = a.sys.worldFog(), *wb = b.sys.worldFog();
        same = same && (wa == nullptr) == (wb == nullptr);
        if (wa && wb) same = same && !memcmp(wa->visibility, wb->visibility, sizeof(wa->visibility));
    }
    CHECK(same);
}

// ---- real converted map ----------------------------------------------------------------------------

static const char* collPartName(const void* ctx, uint32_t i) {
    return static_cast<const CollisionData*>(ctx)->parts[i].name;
}

static int partIndex(const CollisionData& c, const char* name) {
    for (uint32_t i = 0; i < c.part_count; i++)
        if (!strncmp(c.parts[i].name, name, sizeof(c.parts[i].name))) return int(i);
    return -1;
}

static void testRealMap(const char* dsl_path, const char* dsc_path) {
    LightingData d;
    CollisionData coll;
    const LoadError e = loadLighting(dsl_path, &d);
    CHECK(e == LoadError::None);
    CHECK(loadCollision(dsc_path, &coll) == LoadError::None);
    if (e != LoadError::None || !coll.parts) {
        freeLighting(&d);
        freeCollision(&coll);
        return;
    }
    CHECK(!strcmp(d.info->map_id, "m18_01_00_00"));
    // Full Asylum source fixture includes the character and fog records retained
    // by the accepted world-lighting converter, not the earlier reduced fixture.
    CHECK(d.zone_count == 48 && d.char_light_count == 19 && d.fog_count == 10 && d.point_count == 30);
    CHECK(d.info->max_point_lights == 4 && d.info->blend_seconds == 1.0f);

    LightingConfig cfg = testConfig();
    LightingSystem sys;
    CHECK(sys.init(&d, collPartName, &coll, coll.part_count, cfg));
    // Every zone names a collision part of this map (the converter's name check, again at runtime).
    std::vector<int> hits(d.zone_count, 0);
    int mapped = 0;
    for (uint32_t i = 0; i < coll.part_count; i++) {
        const int z = sys.zoneOfPart(int(i));
        if (z >= 0) hits[size_t(z)]++, mapped++;
    }
    CHECK(std::count(hits.begin(), hits.end(), 0) == 0);

    // The first cell: LightBank row 33 ("first cell", character), FogBank row 20 on world and characters.
    const int cell = partIndex(coll, "h0000B1");
    CHECK(cell >= 0);
    const dsl::LightZone* zc = sys.zone(sys.zoneOfPart(cell));
    CHECK(zc && zc->char_light != dsl::kNoRecord && d.char_lights[zc->char_light].src_row == 33);
    CHECK(zc && zc->world_fog != dsl::kNoRecord && d.fogs[zc->world_fog].src_row == 20);
    sys.update(cell, 1.0f / 30);
    const float env[3][4] = {{0.05f, 0.1f, 0.0f, 0.3f}, {0.05f, 0.1f, 0.0f, 0.3f}, {0.05f, 0.1f, 0.0f, 0.3f}};
    lighting::CharacterLight start;
    CHECK(sys.characterLight(Vec3(-13.75f, 187.45f, 44.5f), env, &start) && finiteLight(start));
    CHECK(start.key_dir[1] > 0.5f);  // the key light (degRotX 60) comes from above
    CHECK(sys.stats().lights_applied == 0);  // the nearest torch is 7.5 m away (fade ends at 3.5 m)
    const FogOverride* w = sys.worldFog();
    CHECK(w && w->visibility[128] > 0.9f && w->visibility[0] < 0.01f);

    // A character 1 m from torch 松明_00 in the corridor (h0001B1) gets its light.
    const int corridor = partIndex(coll, "h0001B1");
    CHECK(corridor >= 0);
    sys.update(corridor, 2.0f);
    lighting::CharacterLight dark, lit;
    CHECK(sys.characterLight(Vec3(-14.65f, 187.73f, 33.4f), env, &dark));  // out of reach of 松明_00/01
    CHECK(sys.characterLight(Vec3(-14.65f, 187.73f, 36.07f), env, &lit));
    CHECK(sys.stats().max_lights_one_char >= 1);
    CHECK(lit.sh[0][3] > dark.sh[0][3] && lit.sh[0][3] - dark.sh[0][3] > lit.sh[2][3] - dark.sh[2][3]);  // warm
    CHECK(lit.sh[0][2] > dark.sh[0][2]);  // the torch is towards +z of the character

    // Terrace (h0011B1): FogBank row 35 is character-only, the world keeps the renderer's fog.
    const int terrace = partIndex(coll, "h0011B1");
    CHECK(terrace >= 0);
    sys.update(terrace, 2.0f);
    CHECK(!sys.worldFog() && sys.characterFog());

    // Walk every part twice: finite output, bounded light count.
    bool finite = true;
    uint32_t most = 0;
    for (int pass = 0; pass < 2; pass++)
        for (uint32_t i = 0; i < coll.part_count; i++) {
            sys.update(int(i), 0.4f);
            const dsf::CollPart& p = coll.parts[i];
            const Vec3 c((p.aabb_min[0] + p.aabb_max[0]) * 0.5f, p.aabb_min[1] + 1.0f,
                         (p.aabb_min[2] + p.aabb_max[2]) * 0.5f);
            lighting::CharacterLight l;
            if (sys.characterLight(c, env, &l)) finite = finite && finiteLight(l);
            if (sys.stats().max_lights_one_char > most) most = sys.stats().max_lights_one_char;
        }
    CHECK(finite && most <= d.info->max_point_lights);

    // The standalone preview has a fixed 48-state A/B buffer; every view needs two slots.
    CHECK(preview::viewCount() * 2 <= 48);
    CHECK(!strcmp(preview::view(23).id, "stair-artifact"));
    // The preview's viewpoints: each anchor stands on its collision part, every character on a floor.
    CollisionWorld world;
    CHECK(world.init(&coll));
    for (int v = 0; v < preview::viewCount(); v++) {
        const preview::LightingView& pv = preview::view(v);
        const Vec3 anchor(pv.anchor[0], pv.anchor[1], pv.anchor[2]);
        const int part = preview::mapPartBelow(world, anchor + Vec3(0, 1.6f, 0));
        const bool on_part = part >= 0 && (pv.expect_lighting ? !strncmp(coll.parts[part].name, pv.part, sizeof(coll.parts[part].name)) : !visuals::zoneOverlay(coll.parts[part]));
        CHECK(on_part);
        if(!pv.expect_lighting) {
            const int solid=preview::mapPartBelow(world,anchor+Vec3(0,1.6f,0),true);
            CHECK(solid>=0 && solid==part);
            if(solid>=0) {
                CHECK(coll.parts[solid].env_index>=0);
                CHECK(!visuals::zoneOverlay(coll.parts[solid]));
                const int zone=sys.zoneOfPart(solid);
                const auto* zr=sys.zone(zone);
                CHECK(zr && zr->char_light!=dsl::kNoRecord);
                printf("  source water zone %s -> %s (env %d)\n",pv.id,coll.parts[solid].name,coll.parts[solid].env_index);
            }
        }

        if (!on_part) fprintf(stderr, "  view %s: anchor over part %s, not %s\n", pv.id, part >= 0 ? coll.parts[part].name : "-", pv.part);
        sys.init(&d, collPartName, &coll, coll.part_count, cfg);
        sys.update(part, 0.0f);
        const dsl::LightZone* z = sys.zone(sys.currentZone());
        CHECK(z && z->char_light != dsl::kNoRecord);  // since 1af9f55 the floor under a water/exit overlay gives the light
        printf("  view %-9s part %-8s light %d fog %d world fog %s;", pv.id, part >= 0 ? coll.parts[part].name : "-",
               z ? z->src_light : -1, z ? z->src_fog : -1, sys.worldFog() ? "source" : "renderer");
        for (int c = 0; c < pv.char_count; c++) {
            const preview::ViewCharacter& vc = pv.chars[c];
            const Vec3 hint(vc.pos[0], vc.pos[1], vc.pos[2]);
            const float floor = preview::floorBelow(world, hint, 4.0f, NAN);
            const bool grounded = std::isfinite(floor) && std::fabs(floor - hint.y) < 0.35f;
            CHECK(grounded);
            if (!grounded) fprintf(stderr, "  view %s: %s at %.2f %.2f %.2f has no floor (%.2f)\n", pv.id, vc.model,
                                   hint.x, hint.y, hint.z, floor);
            // the camera sees the character's centre (no collision in between: not framed from inside a wall)
            const bool boss = !strcmp(vc.model, "c2232");
            const Vec3 eye(pv.eye[0], pv.eye[1], pv.eye[2]);
            const Vec3 centre(hint.x, (grounded ? floor : hint.y) + (boss ? 2.5f : 0.9f), hint.z);
            const float dist = length(centre - eye);
            RayHit block;
            const bool seen = dist > 0.5f && !world.raycast(eye, (centre - eye) * (1.0f / dist), dist, &block,
                [](const dsf::CollPart& q) { return (q.flags & dsf::kCollPartBreakable) != 0; });  // pillars are props since 2cd841f
            CHECK(seen);
            if (!seen) fprintf(stderr, "  view %s: %s hidden from the camera by %s at %.2f m\n", pv.id, vc.model,
                               block.part < coll.part_count ? coll.parts[block.part].name : "-", block.t);
            const uint32_t before = sys.stats().lights_applied;
            lighting::CharacterLight l;
            sys.characterLight(Vec3(hint.x, (grounded ? floor : hint.y) + 0.9f, hint.z), env, &l);
            printf(" %s y %.2f torches %u", vc.model, grounded ? floor : hint.y, sys.stats().lights_applied - before);
        }
        printf("\n");
    }
    world.shutdown();
    printf("  real map: %u collision parts, %d mapped to %u zones, %u zone changes, %u point lights\n",
           coll.part_count, mapped, d.zone_count, sys.stats().zone_changes, d.point_count);
    sys.shutdown();
    freeLighting(&d);
    freeCollision(&coll);
}

int main(int argc, char** argv) {
    if (argc != 1 && argc != 3) {
        fprintf(stderr, "usage: %s [lighting.dsl collision.dsc]\n", argv[0]);
        return 2;
    }
    testFogCurve();
    testShDirectional();
    testAttenuation();
    testSelection();
    testZoneMath();
    testFileValid();
    testFileContainer();
    testFileValues();
    testFileLoad();
    testFileFuzz();
    testSystemZones();
    testSystemInterruptedBlend();
    testSystemPointLights();
    testSystemLamp();
    testSystemTints();
    testSystemSwitches();
    testSystemLifecycle();
    testSystemDeterminism();
    if (argc == 3) testRealMap(argv[1], argv[2]);
    else printf("  real map: skipped (no lighting.dsl / collision.dsc given)\n");
    printf("lighting tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
