// What a skinned character shows (engine/renderer/character_lod.h) and the optional sections LOD1 and BSP1 of a .dsa file
// it is chosen from (converter: dsconv/character_levels.py). With files as arguments: their levels too.
#include "engine/renderer/character_lod.h"
#include "engine/core/crc32.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <random>
#include <vector>
using namespace ds;
static unsigned checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

namespace {
constexpr float kHalfTan = 0.520567f;  // of 55 degrees
constexpr uint32_t kVertices = 8, kNear = 6, kFar = 3;

// Two bones, two draws of eight vertices; nearby two triangles each, farther off one in the first draw alone.
struct Model {
    std::vector<dsf::CharLevel> levels;
    std::vector<dsf::CharBoneSphere> spheres{{{0, 1, 0}, 0.5f}, {{0, 2, 0}, 0.25f}};
    std::vector<uint16_t> indices{0, 1, 2, 2, 1, 3, 0, 1, 2, 4, 5, 6, 7, 1, 2, 0};  // near, near, far, padding
    uint32_t indexBase() const { return 2 * kVertices * dsf::kSkinnedStride; }
    dsf::CharLevel far(uint32_t first, uint32_t count, float stray) const { return {indexBase() + first * 2, count, stray}; }

    std::vector<uint8_t> file(bool with_levels, bool with_spheres) const {
        dsf::CharInfo info{};
        info.bone_count = 2;
        info.track_count = 1;
        info.vertex_bytes = indexBase();
        for (int k = 0; k < 3; k++) info.aabb_max[k] = info.dq_scale[k] = 1;
        dsf::CharBone bones[2]{};
        bones[0].parent = bones[1].track = -1;
        dsf::CharAnim clip{};
        clip.frame_count = 1;
        clip.fps = 30;
        const dsf::AnimKey key{};
        dsf::TextureEntry texture{};
        texture.width = texture.height = 8;
        dsf::Material material{};
        dsf::SkinBatch batches[2]{};
        for (uint32_t i = 0; i < 2; i++) {
            batches[i].palette_count = 2;
            batches[i].palette[1] = 1;
            batches[i].vertex_offset = i * kVertices * dsf::kSkinnedStride;
            batches[i].vertex_count = kVertices;
            batches[i].index_offset = indexBase() + i * kNear * 2;
            batches[i].index_count = kNear;
        }
        std::vector<uint8_t> vdat(indexBase() + indices.size() * 2);
        std::memcpy(vdat.data() + indexBase(), indices.data(), indices.size() * 2);
        struct Part { uint32_t type; const void* data; size_t size; uint32_t count; };
        std::vector<Part> parts{{dsf::kSecCharInfo, &info, sizeof info, 1}, {dsf::kSecCharBones, bones, sizeof bones, 2},
            {dsf::kSecCharTextures, &texture, sizeof texture, 1}, {dsf::kSecCharMaterials, &material, sizeof material, 1},
            {dsf::kSecCharBatches, batches, sizeof batches, 2}, {dsf::kSecCharAnims, &clip, sizeof clip, 1}, {dsf::kSecCharKeys, &key, sizeof key, 1},
            {dsf::kSecCharEvents, nullptr, 0, 0}, {dsf::kSecCharInstances, nullptr, 0, 0}};
        if (with_levels) parts.push_back({dsf::kSecCharLevels, levels.data(), levels.size() * sizeof levels[0], uint32_t(levels.size())});
        if (with_spheres) parts.push_back({dsf::kSecCharBoneSpheres, spheres.data(), spheres.size() * sizeof spheres[0], uint32_t(spheres.size())});
        parts.push_back({dsf::kSecCharVertexData, vdat.data(), vdat.size(), 1});
        dsf::FileHeader h{};
        h.magic = dsf::kCharMagic;
        h.version = dsf::kCharVersion;
        h.header_size = h.section_table_offset = sizeof h;
        h.section_count = uint32_t(parts.size());
        std::vector<dsf::SectionEntry> table;
        uint32_t at = uint32_t(sizeof h + parts.size() * sizeof(dsf::SectionEntry));
        for (const Part& p : parts) {
            table.push_back({p.type, at, uint32_t(p.size), p.count});
            at += uint32_t(p.size + 3) & ~3u;
        }
        std::vector<uint8_t> out(at);
        std::memcpy(out.data() + sizeof h, table.data(), table.size() * sizeof table[0]);
        for (size_t i = 0; i < parts.size(); i++)
            if (parts[i].size) std::memcpy(out.data() + table[i].offset, parts[i].data, parts[i].size);
        h.file_size = h.meta_end = at;
        h.meta_crc32 = crc32(out.data() + sizeof h, at - sizeof h);
        std::memcpy(out.data(), &h, sizeof h);
        return out;
    }
};

LoadError load(const std::vector<uint8_t>& file, CharacterData* out) {
    auto* copy = static_cast<uint8_t*>(std::malloc(file.size()));  // the loaded character owns it
    std::memcpy(copy, file.data(), file.size());
    const LoadError error = parseCharacter(copy, uint32_t(file.size()), out);
    if (error != LoadError::None) std::free(copy);
    return error;
}
LoadError loaded(const Model& m) {
    CharacterData c;
    const LoadError error = load(m.file(true, true), &c);
    if (error == LoadError::None) freeCharacter(&c);
    return error;
}

Mat34 place(float x, float y, float z, float scale = 1, float yaw = 0) {
    const float s = scale * std::sin(yaw), c = scale * std::cos(yaw);
    return {{{c, 0, s, x}, {0, scale, 0, y}, {-s, 0, c, z}}};
}
const Mat34 kRest[2] = {place(0, 0, 0), place(0, 0, 0)};

void fileSections() {
    Model m;
    CharacterData plain;
    CHECK(load(m.file(false, false), &plain) == LoadError::None);  // a file from before the levels
    CHECK(!plain.levels && !plain.level_count && !plain.bone_spheres);
    CHECK(characterLevel(plain, kRest, place(0, 0, 0), {0, 0, 1000}, kHalfTan) == 0);
    CHECK(characterInView(plain, kRest, place(0, 0, 0), viewMatrix({0, 0, -100}, 0, 0), kHalfTan, 40));  // always drawn
    RenderSettings s;
    const auto seen = characterView(plain, kRest, place(0, 0, 0), {0, 0, -100}, viewMatrix({0, 0, -100}, 0, 0), s);
    CHECK(seen.visible && seen.level == 0);
    CHECK(characterIndices(plain, 1, 0).offset == plain.batches[1].index_offset && characterIndices(plain, 1, 0).count == kNear);
    freeCharacter(&plain);

    m.levels = {m.far(12, kFar, .02f), m.far(16, 0, .02f)};
    CharacterData c;
    CHECK(load(m.file(true, true), &c) == LoadError::None);
    CHECK(c.level_count == 1 && c.levels && c.bone_spheres && c.bone_spheres[1].center[1] == 2);
    CHECK(characterIndices(c, 0, 0).count == kNear && characterIndices(c, 0, 1).count == kFar);
    CHECK(characterIndices(c, 0, 1).offset == m.indexBase() + 24 && characterIndices(c, 1, 1).count == 0);
    // The tables follow the file's bytes into a copy without keys and past the release of the vertices.
    CharacterData copy;
    CHECK(cloneSegmentedCharacter(c, &copy) == LoadError::None);
    const auto inside = [](const CharacterData& of, const void* p) {
        return static_cast<const uint8_t*>(p) >= of.data && static_cast<const uint8_t*>(p) < of.data + of.size;
    };
    const auto same = [&](const CharacterData& of) {
        return of.level_count == 1 && inside(of, of.levels) && inside(of, of.bone_spheres) &&
               !std::memcmp(of.levels, m.levels.data(), 2 * sizeof m.levels[0]) &&
               !std::memcmp(of.bone_spheres, m.spheres.data(), 2 * sizeof m.spheres[0]);
    };
    CHECK(same(copy) && copy.levels != c.levels);
    releaseCharacterUploadData(&copy);
    CHECK(same(copy));
    freeCharacter(&copy);
    freeCharacter(&c);
}

void damagedSections() {
    const Model whole = [] { Model m; m.levels = {m.far(12, kFar, .02f), m.far(16, 0, .02f)}; return m; }();
    CHECK(loaded(whole) == LoadError::None);
    const auto refused = [&](const std::function<void(Model&)>& damage) {
        Model m = whole;
        damage(m);
        return loaded(m) != LoadError::None;
    };
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(refused([](Model& m) { m.levels.pop_back(); }));                       // not one per draw
    CHECK(refused([](Model& m) { m.levels[0].index_offset = 0; }));              // among the vertices
    CHECK(refused([](Model& m) { m.levels[0].index_offset += 2; }));             // not aligned for the GPU's buffers
    CHECK(refused([](Model& m) { m.levels[0].index_offset = 0xFFFFFFFC; }));
    CHECK(refused([](Model& m) { m.levels[0].index_count = 300; }));             // past the end
    CHECK(refused([](Model& m) { m.levels[0].index_count = 2; }));               // no whole triangle
    CHECK(refused([](Model& m) { m.indices[13] = kVertices; }));                 // a vertex the draw has not
    CHECK(refused([](Model& m) { m.levels[1].stray = .03f; }));                  // one distance per level
    CHECK(refused([&](Model& m) { m.levels[0].stray = m.levels[1].stray = nan; }));
    CHECK(refused([](Model& m) { m.levels[0].stray = m.levels[1].stray = -1; }));
    CHECK(refused([](Model& m) { m.levels.push_back(m.far(12, kFar, .01f)); m.levels.push_back(m.far(12, 0, .01f)); }));  // nearer than the finer one
    CHECK(!refused([](Model& m) { m.levels.push_back(m.far(12, kFar, .05f)); m.levels.push_back(m.far(12, 0, .05f)); }));
    CHECK(refused([](Model& m) { m.spheres.pop_back(); }));
    CHECK(refused([&](Model& m) { m.spheres[0].radius = nan; }));
    CHECK(refused([&](Model& m) { m.spheres[1].center[2] = nan; }));
}

void levels() {
    Model m;
    m.levels = {m.far(12, kFar, .02f), m.far(16, 0, .02f), m.far(12, kFar, .05f), m.far(16, 0, .05f)};
    CharacterData c;
    CHECK(load(m.file(true, true), &c) == LoadError::None);
    // 20 mm are a pixel 4.6 m away and 50 mm 11.5 m, from the nearest sphere: here 0.5 m round (0, 1, 0).
    const float pixel = 2 * kHalfTan / 240, first = .02f / pixel + .5f, second = .05f / pixel + .5f;
    CHECK(first > 5 && first < 5.2f);
    const auto at = [&](float way, const Mat34* skin = kRest, float scale = 1) {
        return characterLevel(c, skin, place(3, 0, 7, scale, .6f), {3 + way, scale, 7}, kHalfTan);
    };
    CHECK(at(0) == 0 && at(first - .02f) == 0 && at(first + .02f) == 1 && at(second - .02f) == 1 && at(second + .02f) == 2);
    CHECK(at(2 * first - .04f, kRest, 2) == 0 && at(2 * first + .04f, kRest, 2) == 1);  // twice the size, twice as far
    // The pose counts, not the place the model stands at: a platform that has gone off with the camera on it is near.
    const Mat34 gone[2] = {place(0, 0, -20), place(0, 0, -20)};
    CHECK(at(0, gone) == 2 && characterLevel(c, gone, place(0, 0, 0), {0, 1, -20}, kHalfTan) == 0);
    m.spheres[0].radius = -1;  // a bone without vertices does not
    CharacterData light;
    CHECK(load(m.file(true, true), &light) == LoadError::None);
    CHECK(characterLevel(light, kRest, place(0, 0, 0), {0, 2, first - .5f + .25f - .02f}, kHalfTan) == 0);
    CHECK(characterLevel(light, kRest, place(0, 0, 0), {0, 2, first - .5f + .25f + .02f}, kHalfTan) == 1);
    freeCharacter(&light);
    freeCharacter(&c);
}

void views() {
    Model m;
    m.levels = {m.far(12, kFar, .02f), m.far(16, 0, .02f)};
    CharacterData c;
    CHECK(load(m.file(true, true), &c) == LoadError::None);
    const Vec3 eye(5, 1, -2);
    const float yaw = 1.1f;
    const Vec3 ahead = forwardFromAngles(yaw, 0), right = normalize(cross(ahead, Vec3(0, 1, 0)));
    RenderSettings s;
    s.zfar = 60;
    const auto shown = [&](float depth, float aside, const Mat34* skin = kRest) {
        const Vec3 p = eye + ahead * depth + right * aside;
        return characterView(c, skin, place(p.x, 0, p.z), eye, viewMatrix(eye, yaw, 0), s);
    };
    CHECK(shown(3, 0).visible && shown(3, 0).level == 0 && shown(12, 0).visible && shown(12, 0).level == 1);
    CHECK(!shown(-1, 0).visible && shown(-.3f, 0).visible);          // behind the camera; round it
    CHECK(shown(10, 9).visible && shown(10, -9).visible);            // the edge lies 8.7 m aside there
    CHECK(!shown(10, 9.6f).visible && !shown(10, -9.6f).visible);
    CHECK(shown(60, 0).visible && !shown(61, 0).visible);
    s.fog = s.fog_wall = true;
    s.fog_far = 30;
    CHECK(shown(30, 0).visible && !shown(32, 0).visible);            // in the opaque part of the fog wall
    s.fog = false;
    CHECK(shown(32, 0).visible);
    const Mat34 lifted[2] = {place(0, 30, 0), place(0, 30, 0)};      // the pose takes it out of the view and into it
    CHECK(!shown(10, 0, lifted).visible);
    const Mat34 half[2] = {place(0, 30, 0), place(0, 0, 0)};
    CHECK(shown(10, 0, half).visible);
    freeCharacter(&c);

    // Whatever part of a posed surface one of the two eyes can see keeps the character.
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> any(-1, 1), share(0, 1);
    unsigned drawn = 0, dropped = 0, partly = 0;
    for (int round = 0; round < 4000; round++) {
        struct Vertex { Vec3 p; float w; };
        std::vector<Vertex> vertices;
        Model model;
        const Vec3 joint[2] = {{any(rng), any(rng), any(rng)}, {any(rng) * 2, any(rng) * 2, any(rng) * 2}};
        for (int i = 0; i < 12; i++) {
            const float w = i < 4 ? 1.f : i < 8 ? 0.f : share(rng);
            vertices.push_back({joint[0] * w + joint[1] * (1 - w) + Vec3(any(rng), any(rng), any(rng)) * .3f, w});
        }
        for (int b = 0; b < 2; b++) {
            float radius = 0;
            for (const Vertex& v : vertices)
                if (b ? v.w < 1 : v.w > 0) radius = std::max(radius, length(v.p - joint[b]));
            model.spheres[b] = {{joint[b].x, joint[b].y, joint[b].z}, radius + .001f};
        }
        CharacterData data;
        CHECK(load(model.file(false, true), &data) == LoadError::None);
        const Mat34 skin[2] = {place(any(rng) * 2, any(rng), any(rng) * 2, 1, any(rng) * 3), place(any(rng) * 2, any(rng), any(rng) * 2, 1, any(rng) * 3)};
        const Mat34 world = place(any(rng) * 20, any(rng) * 5, any(rng) * 20, 1 + any(rng) * .5f, any(rng) * 3);
        const Vec3 from(any(rng) * 4, any(rng) * 2, any(rng) * 4);
        const Mat4 view = viewMatrix(from, any(rng) * 3.1f, any(rng) * .8f);
        unsigned inside = 0;
        const auto carried = [](const Mat34& by, const Vec3& p) {
            dsf::CharBoneSphere s{{p.x, p.y, p.z}, 0};
            return posedCenter(s, by);
        };
        for (const Vertex& v : vertices) {
            const Vec3 p = carried(world, carried(skin[0], v.p) * v.w + carried(skin[1], v.p) * (1 - v.w));
            const float x = view.m[0][0] * p.x + view.m[0][1] * p.y + view.m[0][2] * p.z + view.m[0][3];
            const float y = view.m[1][0] * p.x + view.m[1][1] * p.y + view.m[1][2] * p.z + view.m[1][3];
            const float depth = -(view.m[2][0] * p.x + view.m[2][1] * p.y + view.m[2][2] * p.z + view.m[2][3]);
            bool seen = false;  // world_projection_3ds.h
            for (const float eye_x : {-stereoHalfSeparation(1), 0.f, stereoHalfSeparation(1)}) {
                const auto shift = stereoShift(eye_x, 1);
                seen |= depth > .15f && depth < 25 && std::fabs(y) <= depth * kHalfTan &&
                        std::fabs(x + shift.translation - depth * shift.shear) <= depth * kHalfTan * kCharacterScreenAspect;
            }
            inside += seen;
        }
        const bool kept = characterInView(data, skin, world, view, kHalfTan, 25);
        CHECK(kept || !inside);
        drawn += kept;
        dropped += !kept;
        partly += inside && inside < vertices.size();
        freeCharacter(&data);
    }
    CHECK(partly > 100 && dropped > 2000 && drawn > 500);  // the edge was met, and the test drops most of the rest
    std::printf("in view: %u drawn, %u not, %u across an edge\n", drawn, dropped, partly);
}
}  // namespace

int main(int argc, char** argv) {
    fileSections();
    damagedSections();
    levels();
    views();
    for (int i = 1; i < argc; i++) {
        CharacterData c;
        CHECK(loadCharacter(argv[i], &c) == LoadError::None);
        std::printf("%s: %u draws, %u lighter levels, spheres %s\n", argv[i], c.batch_count, c.level_count, c.bone_spheres ? "yes" : "no");
        uint64_t last = std::numeric_limits<uint64_t>::max();
        for (uint32_t level = 0; level <= c.level_count; level++) {
            uint64_t count = 0;
            for (uint32_t b = 0; b < c.batch_count; b++) count += characterIndices(c, b, level).count;
            CHECK(count < last && (count || !c.batch_count));  // a pack of clips alone has no surface
            last = count;
            std::printf("  level %u: %llu triangles, strays %.1f mm\n", level, static_cast<unsigned long long>(count / 3),
                        level ? 1000 * c.levels[(level - 1) * c.batch_count].stray : 0.0);
        }
        freeCharacter(&c);
    }
    std::printf("%u checks passed\n", checks);
}
