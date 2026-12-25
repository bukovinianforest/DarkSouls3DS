// Runs of triangles in view (engine/scene/cluster_table.h, Scene::loadClusters, dsconv/map_clusters.py).
//   cluster_draw_tests [<bundle>/maps/<map> ...]
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

#include "engine/renderer/draw_ranges.h"
#include "engine/scene/scene.h"
using namespace ds;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"cluster draws line %d: %s\n",__LINE__,#x);std::exit(1);}}while(0)

namespace {
struct Backend : SceneBackend {
    void* allocGeometry(uint32_t n) override { void* p = nullptr; return posix_memalign(&p, 16, n) ? nullptr : p; }
    void freeGeometry(void* p) override { free(p); }
    bool acquireTexture(uint32_t) override { return true; }
    void releaseTexture(uint32_t) override {}
};

// A box the exact test keeps is always kept: the bytes round outward, and so do the integers.
void testView() {
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> place(-300, 300), size(.05f, 80), angle(-3.1f, 3.1f), tilt(-1.4f, 1.4f), unit(0, 1);
    uint32_t kept = 0, exact = 0, all = 0;
    for (int n = 0; n < 20000; ++n) {
        float mn[3], mx[3];
        for (int k = 0; k < 3; ++k) { mn[k] = place(rng); mx[k] = mn[k] + size(rng); }
        Vec3 eye;
        for (int k = 0; k < 3; ++k) (&eye.x)[k] = mn[k] + (unit(rng) * 3 - 1) * (mx[k] - mn[k]);
        Frustum f;
        f.build(eye, angle(rng), tilt(rng), 43.f * float(M_PI) / 180, 400.f / 240, .1f, 34);
        ClusterView view;
        const bool cut = view.begin(f, mn, mx);
        for (int i = 0; i < 20; ++i) {
            uint8_t box[6];
            float lo[3], hi[3];
            for (int k = 0; k < 3; ++k) {
                box[k] = uint8_t(rng() % 256);
                box[k + 3] = uint8_t(box[k] + rng() % (256 - box[k]));
                lo[k] = mn[k] + (mx[k] - mn[k]) * float(box[k]) / 255;
                hi[k] = mn[k] + (mx[k] - mn[k]) * float(box[k + 3]) / 255;
            }
            const bool real = f.intersectsAabb(lo, hi), seen = !cut || view.visible(box);
            CHECK(!real || seen);
            kept += seen; exact += real; ++all;
        }
    }
    CHECK(kept - exact < all / 200);  // and little else
    std::printf("view test: %u boxes, %u in view, %u kept\n", all, exact, kept);
}

void testParse() {
    dsf::FileHeader own{};
    own.meta_crc32 = 0x1234;
    dsf::Batch batches[2]{};
    batches[0].index_count = 65 * 3;
    batches[1].index_count = 3;
    SceneData scene;
    scene.meta = reinterpret_cast<uint8_t*>(&own);
    scene.batches = batches;
    scene.batch_count = 2;
    struct { ClusterTable::Header h; uint32_t first[3]; uint8_t bounds[20]; } file{
        {ClusterTable::kMagic, ClusterTable::kVersion, 0x1234, 64, 2, 3}, {0, 2, 3}, {}};
    const uint32_t size = sizeof(ClusterTable::Header) + 3 * 4 + 3 * 6;
    ClusterTable t;
    CHECK(!t.parse(&file, size, scene) && t && t.triangles == 64);
    CHECK(t.parse(&file, size - 1, scene) && !t);
    CHECK(t.parse(&file, 8, scene) && !t);
    auto bad = file; bad.h.scene_crc = 1; CHECK(t.parse(&bad, size, scene) && !t);
    bad = file; bad.h.version = 2; CHECK(t.parse(&bad, size, scene) && !t);
    bad = file; bad.h.triangles = 0; CHECK(t.parse(&bad, size, scene) && !t);
    bad = file; bad.h.triangles = 63; CHECK(t.parse(&bad, size, scene) && !t);
    bad = file; bad.first[1] = 1; CHECK(t.parse(&bad, size, scene) && !t);
    bad = file; bad.first[0] = 1; CHECK(t.parse(&bad, size, scene) && !t);
    bad = file; bad.h.clusters = 0xffffffffu; CHECK(t.parse(&bad, size, scene) && !t);
}

void testMap(const std::string& dir) {
    Backend backend;
    Scene scene;
    CHECK(scene.open((dir + "/scene.dsm").c_str(), &backend) == LoadError::None);
    const SceneData& d = scene.data();
    StreamConfig stream;
    stream.load_radius = stream.lod0_radius = 1e6f;
    stream.geometry_budget = ~0u;
    StreamStats stats;
    scene.preload({0, 0, 0}, stream, &stats);
    DrawList whole, runs;
    CHECK(Scene::allocDrawList(&whole, d.batch_count * 2) && Scene::allocDrawList(&runs, d.batch_count * 2));
    std::vector<VisParams> views;
    std::mt19937 rng(3);
    std::vector<uint32_t> solid;
    for (uint32_t i = 0; i < d.chunk_count; ++i) if (d.chunks[i].category != dsf::kCatBackground) solid.push_back(i);
    for (int i = 0; i < 60; ++i) {
        const auto& ch = d.chunks[solid[rng() % solid.size()]];
        VisParams v;
        for (int k = 0; k < 3; ++k) (&v.eye.x)[k] = (ch.aabb_min[k] + ch.aabb_max[k]) / 2;
        v.use_draw_groups = false;
        v.draw_distance = 45;
        v.lod1_distance = float(8 + rng() % 30);
        v.frustum.build(v.eye, float(rng() % 628) / 100, float(rng() % 100) / 100 - .5f, .75f, 400.f / 240, .1f, 34);
        views.push_back(v);
    }
    CHECK(scene.loadClusters((dir + "/no such file").c_str()) && !scene.clusterBytes());
    uint64_t before = 0, after = 0, draws_before = 0, draws_after = 0, seen_total = 0;
    double ms[2] = {0, 0};
    for (int pass = 0; pass < 2; ++pass) {
        if (pass) {
            const char* why = scene.loadClusters((dir + "/clusters.dct").c_str());
            if (why) { std::fprintf(stderr, "%s: %s\n", dir.c_str(), why); std::exit(1); }
        }
        for (const VisParams& v : views) {
            scene.buildDrawList(v, &whole);
            const auto start = std::chrono::steady_clock::now();
            for (int k = 0; k < 20; ++k) scene.buildDrawList(v, &whole);
            ms[pass] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() / 20;
            (pass ? after : before) += whole.triangles;
            (pass ? draws_after : draws_before) += whole.count;
        }
    }
    const uint32_t run = whole.run_triangles;
    Scene plain;  // the same scene without the table says what has to be drawn
    CHECK(plain.open((dir + "/scene.dsm").c_str(), &backend) == LoadError::None);
    plain.preload({0, 0, 0}, stream, &stats);
    std::vector<std::vector<uint8_t>> drawn(d.batch_count);
    for (const VisParams& v : views) {
        plain.buildDrawList(v, &whole);
        scene.buildDrawList(v, &runs);
        for (uint32_t i = 0; i < whole.count; ++i) {
            CHECK(!whole.items[i].runs && !whole.items[i].first);
            drawn[whole.items[i].batch].assign(d.batches[whole.items[i].batch].index_count / 3, 0);
        }
        uint32_t triangles = 0;
        for (uint32_t i = 0; i < runs.count; ++i) {
            const DrawItem& item = runs.items[i];
            CHECK(validSceneDraw(d, item, run) && !drawn[item.batch].empty());
            CHECK(!i || runs.items[i - 1].key <= item.key);
            auto& flags = drawn[item.batch];
            const size_t from = item.runs ? size_t(item.first) * run : 0;
            const size_t to = item.runs ? std::min(from + size_t(item.runs) * run, flags.size()) : flags.size();
            for (size_t t = from; t < to; ++t) { CHECK(!flags[t]); flags[t] = 1; }
            triangles += uint32_t(to - from);
        }
        CHECK(triangles == runs.triangles);
        uint32_t at = 0;  // the order of whole batches stays
        for (uint32_t i = 0; i < runs.count; ++i) {
            while (at < whole.count && whole.items[at].batch != runs.items[i].batch) ++at;
            CHECK(at < whole.count);
        }
        for (uint32_t i = 0; i < whole.count; ++i) {
            const auto& b = d.batches[whole.items[i].batch];
            const auto& ch = d.chunks[whole.items[i].chunk];
            const uint8_t* blob = plain.cellBlob(ch.cell, b.lod);
            const auto* index = reinterpret_cast<const uint16_t*>(blob + b.index_offset);
            auto& flags = drawn[whole.items[i].batch];
            for (uint32_t t = 0; t < b.index_count / 3; ++t) {
                float lo[3] = {1e9f, 1e9f, 1e9f}, hi[3] = {-1e9f, -1e9f, -1e9f};
                for (int c = 0; c < 3; ++c) {
                    const auto* q = reinterpret_cast<const int16_t*>(blob + b.vertex_offset + index[t * 3 + c] * dsf::kVertexStride[b.vertex_format]);
                    for (int k = 0; k < 3; ++k) {
                        const float x = float(q[k]) * ch.dq_scale[k] + ch.dq_offset[k];
                        lo[k] = std::min(lo[k], x); hi[k] = std::max(hi[k], x);
                    }
                }
                if (ch.category != dsf::kCatBackground && !v.frustum.intersectsAabb(lo, hi)) continue;
                ++seen_total;
                CHECK(flags[t]);
            }
            flags.clear();
        }
    }
    const double n = double(views.size());
    std::printf("%s: %u runs of %u triangles, %u KiB; per view: triangles %.0f -> %.0f (in view %.0f), draws %.0f -> %.0f, list %.3f -> %.3f ms\n",
                d.info->map_id, scene.clusterBytes() / 6, run, scene.clusterBytes() / 1024, double(before) / n, double(after) / n,
                double(seen_total) / n, double(draws_before) / n, double(draws_after) / n, ms[0] / n, ms[1] / n);
    Scene::freeDrawList(&whole);
    Scene::freeDrawList(&runs);
}
}  // namespace

int main(int argc, char** argv) {
    testView();
    testParse();
    for (int i = 1; i < argc; ++i) testMap(argv[i]);
    std::puts("cluster draws passed");
}
