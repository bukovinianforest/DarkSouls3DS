// The nodes of a collision tree (collision.bvh) that a small box touches, copied side by side: a question that stays
// inside the box skips the way down from the root. For whoever asks many small questions around one place: the player's
// body, the camera behind it.
//
// Triangles, parts, filters and every exact test stay those of the CollisionQuery the window is given to
// (CollisionQuery::setWindow), and a kept node keeps its own bounds, so an answer from the window is the whole tree's
// answer. The tree never changes after it is loaded (a part that is switched off or rides a lift moves its vertices, not
// its leaves), so a window stays right until its box is left.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdlib>

#include "../assets/scene_file.h"
#include "../math3d.h"

namespace ds {

class CollisionWindow {
public:
    CollisionWindow() = default;
    ~CollisionWindow() { shutdown(); }
    CollisionWindow(const CollisionWindow&) = delete;
    CollisionWindow& operator=(const CollisionWindow&) = delete;

    // Takes the memory for `capacity` nodes; `tree` must outlive the window. False: no tree or no memory.
    bool init(const CollisionBvh& tree, uint32_t capacity) {
        shutdown();
        if (!tree.header || !tree.nodes || capacity < 2) return false;
        nodes_ = static_cast<dsf::BvhNode*>(std::malloc(sizeof(dsf::BvhNode) * capacity));
        if (!nodes_) return false;
        tree_ = &tree;
        capacity_ = capacity;
        return true;
    }
    void shutdown() {
        std::free(nodes_);
        nodes_ = nullptr;
        tree_ = nullptr;
        capacity_ = count_ = 0;
        lo_ = asked_lo_ = Vec3(1, 1, 1);
        hi_ = asked_hi_ = Vec3(-1, -1, -1);
    }

    // Makes sure that questions inside lo..hi can use the window. Moving it copies the nodes again, `margin` metres
    // farther to every side, so that a body on its way does not do that every frame. A box with more nodes than there
    // is room for stays with the whole tree.
    void keep(const Vec3& lo, const Vec3& hi, float margin) {
        if (!nodes_ || inside(lo, hi, asked_lo_, asked_hi_)) return;
        const Vec3 m(margin, margin, margin);
        asked_lo_ = lo - m;
        asked_hi_ = hi + m;
        if (copy(asked_lo_, asked_hi_)) {
            lo_ = asked_lo_;
            hi_ = asked_hi_;
        } else {
            lo_ = Vec3(1, 1, 1);  // covers nothing
            hi_ = Vec3(-1, -1, -1);
        }
    }
    bool covers(const Vec3& lo, const Vec3& hi) const { return inside(lo, hi, lo_, hi_); }
    const dsf::BvhNode* nodes() const { return nodes_; }
    uint32_t count() const { return count_; }
    uint32_t bytes() const { return capacity_ * uint32_t(sizeof(dsf::BvhNode)); }

private:
    static bool inside(const Vec3& lo, const Vec3& hi, const Vec3& in_lo, const Vec3& in_hi) {
        return lo.x >= in_lo.x && hi.x <= in_hi.x && lo.z >= in_lo.z && hi.z <= in_hi.z && lo.y >= in_lo.y && hi.y <= in_hi.y;
    }
    bool copy(const Vec3& lo, const Vec3& hi) {
        const dsf::BvhHeader& h = *tree_->header;
        const float l[3] = {lo.x, lo.y, lo.z}, u[3] = {hi.x, hi.y, hi.z};
        int32_t qlo[3], qhi[3];
        for (int k = 0; k < 3; k++) {  // outwards, as the bounds of the nodes were rounded
            const float a = std::floor((l[k] - h.origin[k]) / h.step[k]), b = std::ceil((u[k] - h.origin[k]) / h.step[k]);
            if (!(a > -1e9f && b < 1e9f)) return false;
            qlo[k] = int32_t(a);
            qhi[k] = int32_t(b);
        }
        const auto touches = [&](uint32_t i) {
            const dsf::BvhNode& n = tree_->nodes[i];
            return n.mn[0] <= qhi[0] && n.mx[0] >= qlo[0] && n.mn[2] <= qhi[2] && n.mx[2] >= qlo[2] && n.mn[1] <= qhi[1] &&
                   n.mx[1] >= qlo[1];
        };
        struct Side {
            uint32_t node, parent;  // a right child still to copy, and the copied node that points to it
        };
        Side later[64];
        uint32_t waiting = 0, node = 0, parent = 0;
        count_ = 0;
        for (;;) {
            // Down to the next node that parts the box or ends in triangles. One whose other side lies outside gives way
            // to the side that does not.
            const dsf::BvhNode* n = tree_->nodes + node;
            bool left = false, right = false;
            while (!(n->data & dsf::kBvhLeafBit)) {
                left = touches(node + 1);
                right = touches(n->data);
                if (left == right) break;
                node = left ? node + 1 : n->data;
                n = tree_->nodes + node;
            }
            if (count_ == capacity_) return false;
            if (parent) nodes_[parent - 1].data = count_;
            dsf::BvhNode& out = nodes_[count_++];
            out = *n;
            if (!(n->data & dsf::kBvhLeafBit)) {
                if (left) {  // both sides: the left one follows its parent, as in the file
                    if (waiting == 64) return false;
                    later[waiting++] = Side{n->data, count_};
                    ++node;
                    parent = 0;
                    continue;
                }
                out.data = dsf::kBvhLeafBit;  // the box lies between the two sides: a leaf without triangles
            }
            if (!waiting) return true;
            --waiting;
            node = later[waiting].node;
            parent = later[waiting].parent;
        }
    }

    const CollisionBvh* tree_ = nullptr;
    dsf::BvhNode* nodes_ = nullptr;
    uint32_t capacity_ = 0, count_ = 0;
    Vec3 lo_ = Vec3(1, 1, 1), hi_ = Vec3(-1, -1, -1);              // what the copied nodes answer for
    Vec3 asked_lo_ = Vec3(1, 1, 1), asked_hi_ = Vec3(-1, -1, -1);  // the last box that was copied, or did not fit
};

}  // namespace ds
