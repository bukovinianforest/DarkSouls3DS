#pragma once
// Which walls of a map's collision nobody can see through: maps/<map>/sight.dss, one bit per collision triangle, made by
// the converter (dsconv/map_sight.py) from the collision and the picture. The collision alone also closes barred
// windows, fences and gaps, so a ray through it says "cannot walk there", not "cannot see there".
//
// Optional: a map without the file, or with one made for another collision.dsc, has no mask. Header only, one allocation
// at load, none afterwards.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "engine/assets/scene_file.h"
#include "engine/collision/collision_query.h"

namespace ds {

class SightMask {
public:
    SightMask() = default;
    ~SightMask() { clear(); }
    SightMask(const SightMask&) = delete;
    SightMask& operator=(const SightMask&) = delete;

    // `collision`: the file as loaded. nullptr when loaded, else why not.
    const char* load(const char* path, const CollisionData& collision) {
        clear();
        if (!collision.data || !collision.triangle_count) return "no collision";
        std::FILE* f = std::fopen(path, "rb");
        if (!f) return "no file";
        const char* error = read(f, collision);
        std::fclose(f);
        if (error) clear();
        return error;
    }
    void clear() { std::free(bits_); bits_ = nullptr; triangles_ = 0; }
    bool ready() const { return bits_ != nullptr; }
    uint32_t bytes() const { return (triangles_ + 7) / 8; }
    bool opaque(uint32_t triangle) const { return triangle < triangles_ && (bits_[triangle >> 3] >> (triangle & 7) & 1); }

    // Does a wall that nobody sees through stand between the two points? False without a mask.
    // `wall` (optional): the triangle that did last time, asked first (CollisionQuery::blocked).
    bool between(const CollisionQuery& world, const Vec3& from, const Vec3& to, uint32_t* wall = nullptr) const {
        const Vec3 way = to - from;
        if (!ready() || !(dot(way, way) > .05f * .05f)) return false;
        CollisionFilter filter;
        filter.accept = [](uint32_t triangle, void* mask) { return static_cast<const SightMask*>(mask)->opaque(triangle); };
        filter.user = const_cast<SightMask*>(this);
        return world.blocked(from, to, filter, wall);
    }

private:
    const char* read(std::FILE* f, const CollisionData& collision) {
        struct { char magic[4]; uint32_t version, collision_crc, triangles; } h;
        if (std::fread(&h, sizeof h, 1, f) != 1 || std::memcmp(h.magic, "DSST", 4) != 0) return "bad header";
        if (h.version != 1) return "unsupported version";
        const auto* own = reinterpret_cast<const dsf::FileHeader*>(collision.data);
        if (h.collision_crc != own->meta_crc32 || h.triangles != collision.triangle_count) return "made for another collision.dsc";
        const uint32_t size = (h.triangles + 7) / 8;
        bits_ = static_cast<uint8_t*>(std::malloc(size));
        if (!bits_) return "no memory";
        triangles_ = h.triangles;
        return std::fread(bits_, 1, size, f) == size ? nullptr : "cut short";
    }
    uint8_t* bits_ = nullptr;
    uint32_t triangles_ = 0;
};

}  // namespace ds
