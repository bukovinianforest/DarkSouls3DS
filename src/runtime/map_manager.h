#pragma once
#include <cstdint>
#include "engine/math3d.h"
namespace ds::runtime {
struct MapRequest {
    char id[16]{};
    uint32_t spawn_entity = 0; // 0: the map's normal startup/checkpoint policy
    bool has_position = false;
    Vec3 position{};
    float yaw = 0;
    bool rollback_on_failure = false;
    bool requires_collision = false;
    bool end_action = false; // adjacent handover that ends a running player action (lift doorway seam)
};
enum class MapChange : uint8_t { None, Ready, Unavailable, LoadFailed, SpawnFailed };
class MapHost {
public:
    virtual ~MapHost() = default;
    virtual bool available(const MapRequest&) = 0;
    virtual void suspend() = 0;
    virtual void unload() = 0;
    virtual bool load(const MapRequest&) = 0;
    virtual bool activate(const MapRequest&) = 0;
};
// One bounded pending request. No jobs, allocations or gameplay updates of its own.
class MapManager {
public:
    bool request(const char* id, uint32_t spawn_entity = 0);
    // Adjacent maps with a shared coordinate system: preserve the live anchor.
    // Also retain it for one bounded rollback if the new map cannot activate.
    bool requestAdjacent(const char* id, const Vec3& position, float yaw, const Vec3& departure, bool end_action = false);
    // Source cinematic transports use an explicit destination region and retain
    // the departure anchor for the existing single-map rollback lifecycle.
    bool requestTransition(const char* id,uint32_t destination,const Vec3& departure,float yaw);
    // Item returns preflight before starting their action and again at commit.
    // The host is borrowed from process() and outlives active map operations.
    bool returnAvailable(const char* id,uint32_t destination);
    bool requestReturn(const char* id,uint32_t destination,const Vec3& departure,float yaw);
    bool pending() const { return pending_; }
    bool active() const { return active_; }
    const char* current() const { return current_.id; }
    MapChange process(MapHost& host);
    void shutdown(MapHost& host);
private:
    MapRequest current_{}, next_{};
    MapHost* host_=nullptr;
    bool pending_ = false, active_ = false, changing_ = false;
};
} // namespace ds::runtime
