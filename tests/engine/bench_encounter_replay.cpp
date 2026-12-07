// Host replay of a console run's player and camera collision work (out/hw/<run>/gameplay_*.csv): the
// gameplay CharacterController and ThirdPersonCamera driven along the recorded path, with the recorded
// fixed steps per frame, through EngineWorldCollision on a CollisionQuery with
//   - the file grid: what runs asylum-boss-acceptance 01/02 used, collision.bvh having been rejected
//     because h0550B1_0000 was switched off before it was validated, and
//   - the BVH: validated first, then h0550B1_0000 switched off, as main.cpp does now.
// Same inputs for both; the player's positions must agree. One more, untimed pass records every query
// (who asked, what, and whether a bit-identical query was already answered in the same frame). Optimised,
// no sanitizers: host timings are relative only, the Old 3DS needs a console run.
//   encounter_replay_bench <map_dir> <gameplay csv> [repeats [per-frame csv out]]
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "engine/assets/scene_file.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "gameplay/camera/third_person_camera.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/core/fixed_step.h"
#include "gameplay/core/world_collision.h"

using namespace ds;
using namespace ds::gameplay;

namespace {

uint64_t nowNs() {
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now().time_since_epoch()).count());
}

struct Row {
    uint32_t frame = 0;
    int steps = 0;
    float frame_ms = 0;
    Vec3 pos;
    float yaw = 0;
};

bool readCsv(const std::string& path, std::vector<Row>* rows) {
    std::ifstream f(path);
    std::string line;
    if (!std::getline(f, line)) return false;
    std::vector<std::string> head;
    std::stringstream hs(line);
    for (std::string h; std::getline(hs, h, ',');) head.push_back(h);
    auto col = [&](const char* name) {
        for (size_t i = 0; i < head.size(); i++)
            if (head[i] == name) return int(i);
        return -1;
    };
    const int c_frame = col("frame"), c_steps = col("steps"), c_ms = col("frame_ms"), c_x = col("player_x"),
              c_y = col("player_y"), c_z = col("player_z"), c_yaw = col("yaw");
    if (c_frame < 0 || c_steps < 0 || c_ms < 0 || c_x < 0 || c_y < 0 || c_z < 0 || c_yaw < 0) return false;
    while (std::getline(f, line)) {
        std::vector<std::string> v;
        std::stringstream ls(line);
        for (std::string x; std::getline(ls, x, ',');) v.push_back(x);
        if (v.size() < head.size()) continue;  // a torn last row
        Row r;
        r.frame = uint32_t(strtoul(v[size_t(c_frame)].c_str(), nullptr, 10));
        r.steps = atoi(v[size_t(c_steps)].c_str());
        r.frame_ms = strtof(v[size_t(c_ms)].c_str(), nullptr);
        r.pos = Vec3(strtof(v[size_t(c_x)].c_str(), nullptr), strtof(v[size_t(c_y)].c_str(), nullptr),
                     strtof(v[size_t(c_z)].c_str(), nullptr));
        r.yaw = strtof(v[size_t(c_yaw)].c_str(), nullptr);
        rows->push_back(r);
    }
    return !rows->empty();
}

// Forwards to the engine adapter and records each query of a frame: who asked, what, how long, and
// whether the same query with bit-identical inputs was already answered this frame (its answer would be
// the same: static collision does not change within a frame).
class RecordingCollision final : public WorldCollision {
public:
    enum Who { kController, kCamera, kWho };
    enum What { kRay, kCapsule, kWhat };
    struct Tally {
        uint32_t calls[kWho][kWhat] = {};
        uint64_t ns[kWho][kWhat] = {};
        uint32_t repeats[kWho][kWhat] = {};
        uint64_t repeat_ns = 0;
    };

    explicit RecordingCollision(const WorldCollision* inner) : inner_(inner) {}
    void beginFrame() {
        tally_ = Tally();
        seen_.clear();
    }
    void setWho(Who who) { who_ = who; }
    const Tally& tally() const { return tally_; }

    bool valid() const override { return inner_->valid(); }
    bool raycast(const Vec3& origin, const Vec3& direction, float distance, SurfaceHit* hit) const override {
        const float in[7] = {origin.x, origin.y, origin.z, direction.x, direction.y, direction.z, distance};
        const uint64_t t0 = nowNs();
        const bool r = inner_->raycast(origin, direction, distance, hit);
        account(kRay, key(kRay, in, 7), nowNs() - t0);
        return r;
    }
    int resolveCapsule(Vec3* feet, float radius, float height) const override {
        const float in[5] = {feet->x, feet->y, feet->z, radius, height};
        const uint64_t t0 = nowNs();
        const int r = inner_->resolveCapsule(feet, radius, height);
        account(kCapsule, key(kCapsule, in, 5), nowNs() - t0);
        return r;
    }

private:
    static uint64_t key(What what, const float* in, int n) {  // FNV-1a over the inputs' bits
        uint64_t h = 1469598103934665603ull ^ uint64_t(what);
        for (int i = 0; i < n; i++) {
            uint32_t b;
            memcpy(&b, &in[i], 4);
            h = (h ^ b) * 1099511628211ull;
        }
        return h;
    }
    void account(What what, uint64_t k, uint64_t ns) const {
        tally_.calls[who_][what]++;
        tally_.ns[who_][what] += ns;
        if (std::find(seen_.begin(), seen_.end(), k) != seen_.end()) {
            tally_.repeats[who_][what]++;
            tally_.repeat_ns += ns;
        } else {
            seen_.push_back(k);
        }
    }

    const WorldCollision* inner_;
    Who who_ = kController;
    mutable Tally tally_;
    mutable std::vector<uint64_t> seen_;
};

struct Replay {
    std::vector<double> frame_us, query_us;  // per frame: controller + camera, and their queries alone
    std::vector<Vec3> feet;                  // the player after each frame
};

// One pass over the recorded frames. Each frame starts the player at its recorded feet (untimed: on
// the console the player is already there) and drives it with a stick towards the next recorded
// position for the recorded number of fixed steps, then updates the camera. With `tallies`, every query
// goes through a RecordingCollision (that pass is not timed).
void replay(const std::vector<Row>& rows, const CollisionQuery& q, Replay* out,
            std::vector<RecordingCollision::Tally>* tallies = nullptr) {
    EngineWorldCollision wc;
    wc.bind(&q);
    wc.setClock(nowNs);
    RecordingCollision rec(&wc);
    const WorldCollision* use = tallies ? static_cast<const WorldCollision*>(&rec) : &wc;
    CharacterController player;
    ThirdPersonCamera camera;
    player.setStart(rows[0].pos, rows[0].yaw, use);
    camera.reset(player.position(), player.yaw(), use);
    out->frame_us.assign(rows.size(), 0.0);
    out->query_us.assign(rows.size(), 0.0);
    out->feet.assign(rows.size(), Vec3());
    if (tallies) tallies->assign(rows.size(), RecordingCollision::Tally());
    for (size_t i = 0; i < rows.size(); i++) {
        const Row& r = rows[i];
        const Row& next = rows[i + 1 < rows.size() ? i + 1 : i];
        player.setStart(r.pos, r.yaw, use);
        PlayerInput in;
        const float dx = next.pos.x - r.pos.x, dz = next.pos.z - r.pos.z, d = std::sqrt(dx * dx + dz * dz);
        const float seconds = float(std::max(r.steps, 1)) * float(FixedStep::kStep);
        if (d > 0.005f) {
            in.move_x = dx / d;   // camera yaw 0: the stick's x is world +x, its z world -z
            in.move_z = -dz / d;
            in.run = d / seconds > 3.0f;
        }
        rec.beginFrame();
        wc.resetTiming();
        const uint64_t t0 = nowNs();
        rec.setWho(RecordingCollision::kController);
        for (int s = 0; s < r.steps; s++) player.update(in, 0.0f, float(FixedStep::kStep), use);
        CameraSubject subject;
        subject.feet = player.position();
        subject.yaw = player.yaw();
        subject.moving = d > 0.005f;
        rec.setWho(RecordingCollision::kCamera);
        camera.update(subject, OrbitInput(), std::max(r.frame_ms, 1.0f) / 1000.0f, use);
        out->frame_us[i] = double(nowNs() - t0) / 1e3;
        out->query_us[i] = double(wc.queryTicks()) / 1e3;
        out->feet[i] = player.position();
        if (tallies) (*tallies)[i] = rec.tally();
    }
}

double pct(std::vector<double> v, double p) {
    std::sort(v.begin(), v.end());
    return v.empty() ? 0.0 : v[std::min(v.size() - 1, size_t(p * double(v.size() - 1) + 0.5))];
}

double mean(const std::vector<double>& v) {
    double s = 0;
    for (double x : v) s += x;
    return v.empty() ? 0.0 : s / double(v.size());
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <map_dir> <gameplay csv> [repeats [per-frame csv out]]\n", argv[0]);
        return 2;
    }
    const std::string map = argv[1];
    const int repeats = argc > 3 ? std::max(1, atoi(argv[3])) : 3;
    std::vector<Row> rows;
    if (!readCsv(argv[2], &rows)) {
        fprintf(stderr, "cannot read %s\n", argv[2]);
        return 1;
    }
    rows.erase(std::remove_if(rows.begin(), rows.end(), [](const Row& r) { return r.steps <= 0; }), rows.end());
    CollisionData c;
    if (loadCollision((map + "/collision.dsc").c_str(), &c) != LoadError::None) return 1;
    CollisionWorld world;
    world.init(&c);
    CollisionBvh bvh;
    const LoadError be = loadCollisionBvh((map + "/collision.bvh").c_str(), c, &bvh);
    uint32_t panel = c.part_count;
    for (uint32_t p = 0; p < c.part_count; p++)
        if (!strcmp(c.parts[p].name, "h0550B1_0000")) panel = p;
    if (be != LoadError::None || panel == c.part_count || !world.setPartEnabled(panel, false)) {
        fprintf(stderr, "collision.bvh %s, h0550B1_0000 %s\n", loadErrorString(be), panel < c.part_count ? "found" : "missing");
        return 1;
    }
    CollisionQueryConfig gcfg, bcfg;
    gcfg.broad_phase = CollisionBroadPhase::FileGrid;
    bcfg.broad_phase = CollisionBroadPhase::Bvh;
    bcfg.bvh = &bvh;
    CollisionQuery grid, tree;
    if (!grid.init(&world, gcfg) || !tree.init(&world, bcfg)) return 1;
    int steps = 0;
    for (const Row& r : rows) steps += r.steps;
    printf("replay of %zu frames (%u..%u), %d fixed steps, map %s; host, -O2, best of %d passes per frame\n", rows.size(),
           rows.front().frame, rows.back().frame, steps, map.c_str(), repeats);
    Replay best[2], pass;
    for (int k = 0; k < repeats; k++)
        for (int b = 0; b < 2; b++) {  // alternate: grid, BVH, grid, BVH, ...
            replay(rows, b ? tree : grid, &pass);
            if (k == 0) {
                best[b] = pass;
                continue;
            }
            for (size_t i = 0; i < rows.size(); i++) {
                best[b].frame_us[i] = std::min(best[b].frame_us[i], pass.frame_us[i]);
                best[b].query_us[i] = std::min(best[b].query_us[i], pass.query_us[i]);
            }
        }
    // same inputs, same collision: the broad phase must not change where the player ends up
    double max_dev = 0;
    size_t differ = 0;
    for (size_t i = 0; i < rows.size(); i++) {
        const double dev = length(best[0].feet[i] - best[1].feet[i]);
        max_dev = std::max(max_dev, dev);
        differ += dev > 1e-4 ? 1 : 0;
    }
    const char* names[2] = {"file grid (runs 01/02)", "BVH (fixed order)"};
    printf("%-24s %9s %9s %9s %9s %9s %11s\n", "per frame, us", "mean", "p50", "p95", "p99", "max", "queries/all");
    for (int b = 0; b < 2; b++)
        printf("%-24s %9.1f %9.1f %9.1f %9.1f %9.1f %10.0f%%\n", names[b], mean(best[b].frame_us),
               pct(best[b].frame_us, 0.5), pct(best[b].frame_us, 0.95), pct(best[b].frame_us, 0.99),
               pct(best[b].frame_us, 1.0), 100.0 * mean(best[b].query_us) / std::max(1e-9, mean(best[b].frame_us)));
    printf("file grid / BVH: mean %.2fx, p95 %.2fx, p99 %.2fx, max %.2fx\n", mean(best[0].frame_us) / mean(best[1].frame_us),
           pct(best[0].frame_us, 0.95) / pct(best[1].frame_us, 0.95),
           pct(best[0].frame_us, 0.99) / pct(best[1].frame_us, 0.99), pct(best[0].frame_us, 1.0) / pct(best[1].frame_us, 1.0));
    // the most expensive 4 m cells of the file grid run (where the console's per-step cost peaked)
    struct Cell { int x, z; double grid = 0, tree = 0; int n = 0; };
    std::vector<Cell> cells;
    for (size_t i = 0; i < rows.size(); i++) {
        const int cx = int(std::floor(rows[i].pos.x / 4.0f)), cz = int(std::floor(rows[i].pos.z / 4.0f));
        auto it = std::find_if(cells.begin(), cells.end(), [&](const Cell& e) { return e.x == cx && e.z == cz; });
        if (it == cells.end()) it = cells.insert(cells.end(), Cell{cx, cz});
        it->grid += best[0].frame_us[i];
        it->tree += best[1].frame_us[i];
        it->n++;
    }
    std::sort(cells.begin(), cells.end(), [](const Cell& a, const Cell& b) { return a.grid / a.n > b.grid / b.n; });
    printf("costliest 4 m cells (>= 20 frames), mean us per frame: file grid -> BVH\n");
    int shown = 0;
    for (const Cell& e : cells) {
        if (e.n < 20) continue;
        printf("  x %+4d z %+4d: %5d frames %8.1f -> %7.1f (%.2fx)\n", e.x * 4, e.z * 4, e.n, e.grid / e.n, e.tree / e.n,
               e.grid / std::max(1e-9, e.tree));
        if (++shown == 5) break;
    }
    printf("player positions: %zu of %zu frames differ by > 0.1 mm between the broad phases (max %.6f m)\n", differ,
           rows.size(), max_dev);

    // the query mix (one untimed recording pass per broad phase): who asks what, and repeats
    std::vector<RecordingCollision::Tally> tallies, bvh_tallies;
    for (int b = 0; b < 2; b++) {
        std::vector<RecordingCollision::Tally>& tl = b ? bvh_tallies : tallies;
        replay(rows, b ? tree : grid, &pass, &tl);
        uint64_t calls[2][2] = {}, ns[2][2] = {}, reps[2][2] = {}, rep_ns = 0, all_ns = 0;
        size_t frames_with_repeats = 0;
        for (const RecordingCollision::Tally& t : tl) {
            uint32_t frame_reps = 0;
            for (int w = 0; w < 2; w++)
                for (int q = 0; q < 2; q++) {
                    calls[w][q] += t.calls[w][q];
                    ns[w][q] += t.ns[w][q];
                    reps[w][q] += t.repeats[w][q];
                    all_ns += t.ns[w][q];
                    frame_reps += t.repeats[w][q];
                }
            rep_ns += t.repeat_ns;
            frames_with_repeats += frame_reps ? 1 : 0;
        }
        const double nf = double(rows.size()), ns_steps = double(std::max(steps, 1));
        printf("query mix (%s, recording pass): per fixed step, controller %.2f rays + %.2f capsules; per frame, "
               "camera %.2f rays + %.2f capsules\n",
               names[b], double(calls[0][0]) / ns_steps, double(calls[0][1]) / ns_steps, double(calls[1][0]) / nf,
               double(calls[1][1]) / nf);
        printf("  time share: controller rays %.0f%%, controller capsules %.0f%%, camera rays %.0f%%, camera capsules "
               "%.0f%%\n",
               100.0 * double(ns[0][0]) / double(all_ns), 100.0 * double(ns[0][1]) / double(all_ns),
               100.0 * double(ns[1][0]) / double(all_ns), 100.0 * double(ns[1][1]) / double(all_ns));
        printf("  bit-identical repeats within a frame: controller %lu rays + %lu capsules, camera %lu rays + %lu "
               "capsules (%.1f%% of query time, in %zu of %zu frames)\n",
               (unsigned long)reps[0][0], (unsigned long)reps[0][1], (unsigned long)reps[1][0],
               (unsigned long)reps[1][1], 100.0 * double(rep_ns) / double(all_ns), frames_with_repeats, rows.size());
    }

    if (argc > 4) {  // per frame, for joining with the console CSVs by frame
        FILE* f = fopen(argv[4], "w");
        if (!f) return 1;
        fprintf(f, "frame,steps,grid_us,grid_query_us,bvh_us,bvh_query_us,ctrl_rays,ctrl_capsules,cam_rays,"
                   "repeats,repeat_us\n");
        for (size_t i = 0; i < rows.size(); i++) {
            const RecordingCollision::Tally& t = tallies[i];
            fprintf(f, "%u,%d,%.2f,%.2f,%.2f,%.2f,%u,%u,%u,%u,%.2f\n", rows[i].frame, rows[i].steps, best[0].frame_us[i],
                    best[0].query_us[i], best[1].frame_us[i], best[1].query_us[i], t.calls[0][0], t.calls[0][1],
                    t.calls[1][0], t.repeats[0][0] + t.repeats[0][1] + t.repeats[1][0] + t.repeats[1][1],
                    double(t.repeat_ns) / 1e3);
        }
        fclose(f);
    }
    world.shutdown();
    freeCollisionBvh(&bvh);
    freeCollision(&c);
    return differ == 0 ? 0 : 3;
}
