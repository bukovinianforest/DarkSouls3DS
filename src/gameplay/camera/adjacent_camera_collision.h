#pragma once
#include "gameplay/core/world_collision.h"
#include "engine/collision/collision_world.h"

namespace ds::gameplay {
// One bounded, source-verified static patch owned by the current MapSession.
// Only ThirdPersonCamera receives this view. Movement, navigation and combat
// continue using the active world. No pointer to a previous map is retained.
class AdjacentCameraCollision final : public WorldCollision {
public:
    struct Asset {
        uint32_t active_map;
        const char* relative_path;
        uint32_t bytes, crc, vertices, triangles, parts;
    };
    struct Contacts {
        uint32_t queries=0, adjacent_hits=0;
        float nearest=0;
        int part=-1;
    };
    AdjacentCameraCollision() = default;
    ~AdjacentCameraCollision() override { shutdown(); }
    AdjacentCameraCollision(const AdjacentCameraCollision&) = delete;
    AdjacentCameraCollision& operator=(const AdjacentCameraCollision&) = delete;
    LoadError load(const char* root, const Asset& asset);
    void shutdown();
    // Called before each reset/update, including initial placement. Borrowed
    // active adapter belongs to the same runtime and is detached at shutdown.
    const WorldCollision& view(const WorldCollision& active) {
        active_=&active; contacts_={}; return *this;
    }
    bool loaded() const { return world_.valid(); }
    bool valid() const override { return active_ && active_->valid(); }
    bool raycast(const Vec3&,const Vec3&,float,SurfaceHit*) const override;
    int resolveCapsule(Vec3* feet,float radius,float height) const override {
        return active_ ? active_->resolveCapsule(feet,radius,height) : 0;
    }
    bool groundSupport(const Vec3& origin,float distance,float radius,SurfaceHit* hit) const override {
        return active_ && active_->groundSupport(origin,distance,radius,hit);
    }
    void prepare(const Vec3& lo,const Vec3& hi) const override { if(active_)active_->prepare(lo,hi); }
    uint32_t residentBytes() const { return data_.size + (loaded()?data_.triangle_count*4:0); }
    const CollisionData& data() const { return data_; }
    const Contacts& contacts() const { return contacts_; }
private:
    CollisionData data_{};
    CollisionWorld world_{};
    const WorldCollision* active_=nullptr;
    mutable Contacts contacts_{};
};
} // namespace ds::gameplay
