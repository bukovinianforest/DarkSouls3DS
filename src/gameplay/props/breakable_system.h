// BreakableSystem: decides which breakable props break. Pure gameplay logic (no rendering, no IO).
// Hits arrive as overlap spheres, swept capsules, collision-part hits and player/NPC contact. A prop
// breaks when atkObj > defense (each qualifying hit costs one point of a runtime hp counter, the prop
// breaks at <= 0); contacts follow the flag rules. A break sets the prop's bit in the caller-owned
// bitset (the save) and queues one BreakEvent for the runtime (hide mesh, remove collision, debris,
// sound). init may allocate (one block); nothing after it does.
#pragma once

#include <cstdint>

#include "engine/assets/breakable_file.h"
#include "engine/math3d.h"

namespace ds {

enum class BreakSource : uint8_t { PlayerMelee, PlayerRoll, PlayerProjectile, PlayerContact,
                                   NpcAttack, NpcProjectile, NpcContact, Hazard };

struct BreakEvent {
    uint32_t index;       // record index in the table
    BreakSource source;
    uint8_t atk_obj;
    Vec3 point, direction;
};

class BreakableSystem {
public:
    static constexpr uint32_t kEventCapacity = 32;

    BreakableSystem() = default;
    ~BreakableSystem() { shutdown(); }
    BreakableSystem(const BreakableSystem&) = delete;
    BreakableSystem& operator=(const BreakableSystem&) = delete;

    // `table` and `broken_bits` (ceil(record_count / 8) bytes, caller-owned, the save) must outlive the
    // system. A prop whose bit is already set counts as broken. Load-time allocation (one block).
    bool init(const BreakableTable* table, uint8_t* broken_bits, float grid_cell = 4.0f);
    void shutdown();

    bool broken(uint32_t index) const;
    void restore(uint32_t index);  // whole again, with its full hp
    void destroy(uint32_t index);  // broken without a hit: no event
    int partToBreakable(uint32_t coll_part) const;  // -1 if none

    // Each returns the number of props newly broken and appends one BreakEvent per break. When the
    // event queue is full the break is refused (bit unset, not counted); a later hit breaks the prop.
    uint32_t sweepCapsule(const Vec3& a0, const Vec3& b0, const Vec3& a1, const Vec3& b1, float radius,
                          uint8_t atk_obj, BreakSource source);
    uint32_t overlapSphere(const Vec3& centre, float radius, uint8_t atk_obj, BreakSource source);
    uint32_t hitPart(uint32_t coll_part, const Vec3& point, const Vec3& direction, uint8_t atk_obj,
                     BreakSource source);
    uint32_t playerContact(const Vec3& feet, float radius, float height);  // kBrkPlayerCollide only
    uint32_t npcContact(const Vec3& feet, float radius, float height, const Vec3& velocity);  // defense 0 only

    uint32_t takeEvents(BreakEvent* out, uint32_t capacity);  // drains the queue
    uint32_t pendingEvents() const { return event_count_; }

private:
    struct Prop;
    struct PartEntry { uint32_t part; uint32_t index; };

    bool beginHit(uint32_t index, uint8_t atk_obj, BreakSource source, const Vec3& point,
                  const Vec3& direction);
    template <class Gate>
    uint32_t capsuleQuery(uint32_t stamp, const Vec3& a, const Vec3& b, float radius, uint8_t atk_obj,
                          BreakSource source, const Vec3& direction, Gate gate);
    uint32_t nextStamp();

    const BreakableTable* table_ = nullptr;
    uint8_t* bits_ = nullptr;
    void* block_ = nullptr;
    Prop* props_ = nullptr;
    int16_t* hp_ = nullptr;
    uint32_t* stamp_ = nullptr;
    PartEntry* parts_ = nullptr;
    uint32_t* cell_first_ = nullptr;
    uint32_t* cell_items_ = nullptr;
    uint32_t count_ = 0, part_count_ = 0, cur_stamp_ = 0;
    float min_x_ = 0, min_z_ = 0, cell_ = 4.0f, inv_cell_ = 0.25f;
    int nx_ = 0, nz_ = 0;
    BreakEvent events_[kEventCapacity];
    uint32_t event_count_ = 0;
};

}  // namespace ds
