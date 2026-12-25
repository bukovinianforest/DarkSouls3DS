#pragma once
// Bounds of small runs of triangles inside the draw batches of a scene: maps/<map>/clusters.dct, made by the converter
// (dsconv/map_clusters.py) from the finished scene.dsm. A map piece is often tens of metres long, so the frustum test of
// its box keeps far more triangles than the camera sees; with the table a batch is drawn in the runs that are in view.
//
// A run holds `triangles` consecutive triangles of a batch (the last one the rest). Its box is six bytes, relative to the
// box of the batch's chunk and rounded outward, so nothing in view is ever left out. Optional: without the table, or
// with one made for another scene.dsm, whole batches are drawn.
#include <cmath>
#include <cstdint>
#include <utility>

#include "../assets/scene_file.h"
#include "../math3d.h"

namespace ds {

struct ClusterTable {
    static constexpr uint32_t kMagic = 0x54435344;  // "DSCT"
    static constexpr uint32_t kVersion = 1;
    struct Header { uint32_t magic, version, scene_crc, triangles, batches, clusters; };

    const uint32_t* first = nullptr;  // batches + 1: the first run of every batch
    const uint8_t* bounds = nullptr;  // six per run: x0 y0 z0 x1 y1 z1, 0..255 across the chunk's box
    uint32_t triangles = 0;           // per run

    explicit operator bool() const { return first != nullptr; }

    // `data` (4-byte aligned) must outlive the table. nullptr when it fits the scene, else why not.
    const char* parse(const void* data, uint32_t size, const SceneData& scene) {
        *this = ClusterTable();
        if (!data || size < sizeof(Header) || (reinterpret_cast<uintptr_t>(data) & 3u)) return "cut short";
        const Header& h = *static_cast<const Header*>(data);
        if (h.magic != kMagic || h.version != kVersion) return "bad header";
        const auto* own = reinterpret_cast<const dsf::FileHeader*>(scene.meta);
        if (!own || h.scene_crc != own->meta_crc32 || h.batches != scene.batch_count) return "made for another scene.dsm";
        if (!h.triangles || h.triangles > 4096 || h.triangles % 2 ||
            uint64_t(size) != sizeof(Header) + (uint64_t(h.batches) + 1) * 4 + uint64_t(h.clusters) * 6) return "bad size";
        const auto* f = reinterpret_cast<const uint32_t*>(static_cast<const uint8_t*>(data) + sizeof(Header));
        for (uint32_t b = 0; b < h.batches; ++b) {
            const uint32_t runs = (scene.batches[b].index_count / 3 + h.triangles - 1) / h.triangles;
            if (runs > kMaxRuns || uint64_t(f[b]) + runs != f[b + 1]) return "runs do not match the batches";
        }
        if (f[0] || f[h.batches] != h.clusters) return "runs do not match the batches";
        first = f;
        bounds = reinterpret_cast<const uint8_t*>(f + h.batches + 1);
        triangles = h.triangles;
        return nullptr;
    }
    static constexpr uint32_t kMaxRuns = 4095;          // DrawItem's field
    static constexpr uint32_t kMaxBytes = 256 * 1024;   // the converter's limit
};

// The planes of a frustum that cut the box of one chunk, in the table's bytes and in integers.
class ClusterView {
public:
    // False: the whole box is inside, nothing to test.
    bool begin(const Frustum& f, const float* mn, const float* mx) {
        count_ = 0;
        for (const auto& p : f.p) {
            const float inside = p[3] + p[0] * (p[0] >= 0 ? mn[0] : mx[0]) + p[1] * (p[1] >= 0 ? mn[1] : mx[1]) +
                                 p[2] * (p[2] >= 0 ? mn[2] : mx[2]);
            if (inside >= kSlack) continue;
            float reach = std::fabs(p[3]), step[3];
            for (int k = 0; k < 3; ++k) {
                step[k] = p[k] * (mx[k] - mn[k]);
                reach += std::fabs(p[k] * mn[k]) + std::fabs(step[k]);
            }
            const float unit = kUnits / (reach + 1.0f);
            Plane& q = planes_[count_++];
            float at = p[3] + kSlack;
            for (int k = 0; k < 3; ++k) {
                at += p[k] * mn[k];
                q.step[k] = int32_t(step[k] * unit * (1.0f / 255.0f));
                q.corner[k] = uint8_t(p[k] >= 0 ? k + 3 : k);
            }
            q.at = int32_t(at * unit) + 3 * 255 + 1;  // the rounding of the three steps never hides a run
        }
        return count_ != 0;
    }
    // Asks first the plane that hid the last run: a run's neighbours mostly lie behind the same one.
    bool visible(const uint8_t* box) {
        for (int i = 0; i < count_; ++i) {
            const Plane& q = planes_[i];
            if (q.at + q.step[0] * box[q.corner[0]] + q.step[1] * box[q.corner[1]] + q.step[2] * box[q.corner[2]] >= 0) continue;
            if (i) std::swap(planes_[0], planes_[i]);
            return false;
        }
        return true;
    }

private:
    static constexpr float kSlack = 0.01f;           // metres
    static constexpr float kUnits = 1000000000.0f;   // of 2^31: the sum of a plane's terms stays inside an int
    struct Plane { int32_t at, step[3]; uint8_t corner[3]; };
    Plane planes_[6];
    int count_ = 0;
};

}  // namespace ds
