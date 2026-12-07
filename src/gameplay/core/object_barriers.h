#pragma once
#include "engine/collision/collision_world.h"
#include "engine/core/finite.h"
#include <cstring>

namespace ds::gameplay {
// Source identity is a name/entity pair, never a resident part index. Bounds and triangle
// count constrain the required converter payload. No renderer or progression ownership.
struct ObjectBarrierSource {
    uint32_t entity;
    const char* part;
    float minimum[3], maximum[3];
    uint32_t triangles;
};

class ObjectBarriers {
public:
    static constexpr unsigned kCapacity = 4;
    bool bind(CollisionWorld& world, const ObjectBarrierSource* sources, unsigned count) {
        clear();
        const auto* data = world.data();
        if (!data || !data->parts || !data->triangles || !sources || !count || count > kCapacity)
            return fail("invalid collision input", 0);
        for (unsigned i = 0; i < count; ++i) {
            const auto& source = sources[i];
            if (!source.entity || !source.part || !source.triangles)
                return fail("invalid source binding", source.entity);
            for (unsigned j = 0; j < i; ++j)
                if (sources[j].entity == source.entity || !std::strcmp(sources[j].part, source.part))
                    return fail("duplicate source binding", source.entity);
            unsigned found = 0;
            uint32_t index = 0;
            for (uint32_t p = 0; p < data->part_count; ++p)
                if (!std::strncmp(data->parts[p].name, source.part, sizeof(data->parts[p].name))) {
                    index = p; ++found;
                }
            if (found != 1 || index >= 0xFFFE)
                return fail(found ? "duplicate collision part" : "missing collision part", source.entity);
            const auto& part = data->parts[index];
            if (part.flags != dsf::kCollPartObject)
                return fail("unexpected object collision role", source.entity);
            const auto* lo = source.minimum;
            const auto* hi = source.maximum;
            for (unsigned k = 0; k < 3; ++k) {
                // Float32 DSC coordinates; tolerance is serialization precision, not admission.
                const float dl = part.aabb_min[k] - lo[k], dh = part.aabb_max[k] - hi[k];
                if (!ds::isFinite(dl) || !ds::isFinite(dh) || lo[k] > hi[k] ||
                    dl < -.0001f || dl > .0001f || dh < -.0001f || dh > .0001f)
                    return fail("object bounds differ from source", source.entity);
            }
            uint32_t triangles = 0;
            for (uint32_t t = 0; t < data->triangle_count; ++t)
                triangles += data->triangles[t].part == index;
            if (triangles != source.triangles)
                return fail("object triangles differ from source", source.entity);
            parts_[i] = uint16_t(index);
        }
        // No geometry changes until every identity has passed. This is load-time allocation,
        // including the world's per-vertex ownership index and each future vertex backup.
        for (unsigned i = 0; i < count; ++i)
            if (!world.preparePartDisable(parts_[i]))
                return fail("exclusive vertices or disable reservation unavailable", sources[i].entity);
        world_ = &world; sources_ = sources; count_ = count;
        return true;
    }
    bool apply(bool enabled) {
        if (!world_ || !sources_) return false;
        // Preflight all potentially allocating operations before the first mutation. The map
        // reserves at bind; its source completion only goes enabled -> disabled, with no new
        // request. A caller re-enabling then disabling pays for a new backup explicitly here.
        if (!enabled)
            for (unsigned i = 0; i < count_; ++i)
                if (!world_->preparePartDisable(parts_[i]))
                    return failApply("disable reservation unavailable", sources_[i].entity);
        for (unsigned i = 0; i < count_; ++i)
            if (!world_->setPartEnabled(parts_[i], enabled))
                return failApply("validated object toggle failed", sources_[i].entity);
        return true;
    }
    int part(uint32_t entity) const {
        for (unsigned i = 0; i < count_; ++i) if (sources_[i].entity == entity) return parts_[i];
        return -1;
    }
    unsigned count() const { return count_; }
    const char* error() const { return error_; }
    uint32_t errorEntity() const { return error_entity_; }
    void clear() { world_ = nullptr; sources_ = nullptr; count_ = 0; error_ = ""; error_entity_ = 0; }
private:
    bool fail(const char* error, uint32_t entity) { clear(); return failApply(error, entity); }
    bool failApply(const char* error, uint32_t entity) { error_ = error; error_entity_ = entity; return false; }
    CollisionWorld* world_ = nullptr;
    const ObjectBarrierSource* sources_ = nullptr; // static source table outlives the map
    uint16_t parts_[kCapacity]{};
    unsigned count_ = 0;
    const char* error_ = "";
    uint32_t error_entity_ = 0;
};
} // namespace ds::gameplay
