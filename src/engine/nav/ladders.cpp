#include "ladders.h"

#include <cmath>
#include <cstdlib>

namespace ds {

uint32_t LadderSet::build(const NavMesh& nav, const LadderConfig& cfg) {
    cfg_ = cfg;
    count_ = 0;
    const uint32_t n = nav.polyCount();
    if (!nav.valid() || n == 0) return 0;
    uint8_t* seen = static_cast<uint8_t*>(calloc(n, 1));
    int* members = static_cast<int*>(malloc(sizeof(int) * n));
    if (!seen || !members) {
        free(seen);
        free(members);
        return 0;
    }
    for (uint32_t start = 0; start < n && count_ < kMaxLadders; start++) {
        if (seen[start] || nav.polyTransition(int(start)) != NavTransition::Ladder) continue;
        // the strip: Ladder polygons connected to `start` through Ladder polygons
        uint32_t m = 0, head = 0;
        members[m++] = int(start);
        seen[start] = 1;
        while (head < m) {
            const int p = members[head++];
            for (uint32_t k = nav.linkBegin(p); k < nav.linkEnd(p); k++) {
                const int q = nav.link(k).to;
                if (q < 0 || seen[q] || nav.polyTransition(q) != NavTransition::Ladder) continue;
                seen[q] = 1;
                members[m++] = q;
            }
        }
        // its face: the polygons' normals (made to agree in sign), centre, height range
        Vec3 normal, centre, first;
        float y0 = 1e30f, y1 = -1e30f;
        for (uint32_t i = 0; i < m; i++) {
            NavPolyInfo info;
            nav.polyInfo(members[i], &info);
            Vec3 c = cross(info.v[1] - info.v[0], info.v[2] - info.v[0]);
            c.y = 0;
            if (i == 0) first = c;
            normal += dot(c, first) < 0 ? c * -1.0f : c;
            for (int v = 0; v < 3; v++) {
                centre += info.v[v] * (1.0f / float(3 * m));
                y0 = std::fmin(y0, info.v[v].y);
                y1 = std::fmax(y1, info.v[v].y);
            }
        }
        if (length(normal) < 1e-6f) continue;
        normal = normalize(normal);
        const Vec3 side(normal.z, 0, -normal.x);
        float w0 = 1e30f, w1 = -1e30f;
        for (uint32_t i = 0; i < m; i++) {
            NavPolyInfo info;
            nav.polyInfo(members[i], &info);
            for (int v = 0; v < 3; v++) {
                const float s = dot(info.v[v] - centre, side);
                w0 = std::fmin(w0, s);
                w1 = std::fmax(w1, s);
            }
        }
        centre += side * (0.5f * (w0 + w1));  // mid-width
        // the floors at its ends: Ladder-flagged polygons joined to the strip at its bottom and top
        Vec3 bottom, top;
        int nb = 0, nt = 0;
        for (uint32_t i = 0; i < m; i++)
            for (uint32_t k = nav.linkBegin(members[i]); k < nav.linkEnd(members[i]); k++) {
                const int q = nav.link(k).to;
                if (q < 0 || !(nav.flags(q) & kNavFlagLadder) || nav.polyTransition(q) == NavTransition::Ladder) continue;
                const Vec3& c = nav.centroid(q);
                if (std::fabs(c.y - y0) <= 0.3f) {
                    bottom += c;
                    nb++;
                } else if (std::fabs(c.y - y1) <= 0.3f) {
                    top += c;
                    nt++;
                }
            }
        if (!nb || !nt) continue;
        bottom = bottom * (1.0f / float(nb));
        top = top * (1.0f / float(nt));
        const Vec3 facing = dot(bottom - centre, normal) < 0 ? normal : normal * -1.0f;
        // a climber gets off over the top: the floors lie on opposite sides of the face
        if (!(dot(bottom - centre, facing) < -0.02f && dot(top - centre, facing) > 0.02f) || top.y - bottom.y < 1.0f) continue;
        Ladder& l = ladders_[count_++];
        l.foot = Vec3(centre.x, bottom.y, centre.z);
        l.facing = facing;
        l.top = top.y;
        l.width = w1 - w0;
    }
    free(seen);
    free(members);
    return count_;
}

int LadderSet::findStart(const Vec3& feet, const Vec3& facing, bool* from_top) const {
    Vec3 f(facing.x, 0, facing.z);
    if (!(length(f) > 1e-4f)) return -1;
    f = normalize(f);
    const float cos_max = std::cos(cfg_.max_angle_deg * 0.017453293f);
    int best = -1;
    float best_dist = 1e30f;
    bool best_top = false;
    for (uint32_t i = 0; i < count_; i++) {
        const Ladder& l = ladders_[i];
        const Vec3 side(l.facing.z, 0, -l.facing.x);
        const Vec3 d(feet.x - l.foot.x, 0, feet.z - l.foot.z);
        const float along = dot(d, l.facing), lateral = std::fabs(dot(d, side));
        const float dist = std::sqrt(along * along + lateral * lateral);
        if (dist > cfg_.reach || lateral > 0.5f * l.width + cfg_.side_slack || dist >= best_dist) continue;
        for (int end = 0; end < 2; end++) {
            const bool up_there = end == 1;
            const float floor_y = up_there ? l.top : l.foot.y;
            const bool on_side = up_there ? along > 0.0f : along < 0.0f;
            const float toward = dot(f, l.facing) * (up_there ? -1.0f : 1.0f);
            if (!on_side || std::fabs(feet.y - floor_y) > cfg_.height_slack || toward < cos_max) continue;
            best = int(i);
            best_dist = dist;
            best_top = up_there;
        }
    }
    if (best >= 0 && from_top) *from_top = best_top;
    return best;
}

}  // namespace ds
