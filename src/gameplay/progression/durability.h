#pragma once
#include <cstdint>
#include "durability_source_tables.h"

// Wear and repair of equipment, as the original game does it (native 0x74BA80 wear counter, 0x2D7F70 state,
// 0x746FF0 / 0x747150 change by an effect, repair menu price). Rules only: no inventory, no hits, no menu.
// What counts as a use (KB durability.contacts):
//  - a weapon: every character or solid thing it strikes, twice when it bounces off a guard or a wall; every shot of a
//    bow or crossbow; a critical attack;
//  - what the player guards with: a blow that is no missile, twice when it breaks the guard;
//  - all worn armour: a blow that does damage past the guard.
// Not covered: a weapon's uses are skipped while an effect of state 0x9C stands (no such effect in the port).
namespace ds::gameplay::durability {
enum class Kind : uint8_t { Weapon, Armour };
enum class State : uint8_t { Intact, Worn, Broken };

constexpr uint32_t kBareHands = 900000;     // never wears and is never repaired
constexpr int kUsesPerPoint = 10;            // the counter limit before standing effects
constexpr uint32_t kThriftyRing = 145;       // SpEffect 2270: maxDurability +10
constexpr int kThriftyUses = 10;
constexpr uint32_t kPowder = 280;            // Repair Powder: EquipParamGoods.refId 3100, on the right hand only
constexpr int kPowderChange = -100;          // SpEffect 3100 insideDurability, wepParamChange 1
constexpr uint32_t kPowderClip = 7560;       // goodsUseAnim 5 (c0000 ESD machine 1, state 8), its TAE65
constexpr float kPowderCommit = 1.93333328f;
constexpr int kMaxLimit = 250;               // the counter is a byte: a larger limit is cut to this (not from the sources)

// Durability of one item instance: the points left and the use counter (the original keeps both per instance).
struct Wear { uint16_t points; uint8_t uses; };

inline const durability_source::Row* row(Kind kind, uint32_t id) {
    return kind == Kind::Weapon ? durability_source::find_weapon(id) : durability_source::find_armour(id);
}

// durabilityMax of the item; 0 for an unknown id, an empty armour slot or a row the game does not wear.
inline uint16_t max(Kind kind, uint32_t id) {
    const durability_source::Row* r = row(kind, id);
    return r ? r->max : 0;
}

// A new item: the initial durability of every row equals its maximum.
inline Wear fresh(Kind kind, uint32_t id) { return Wear{max(kind, id), 0}; }

// One use. amount 1, or 2 when the caller's flag is set (any larger amount counts as 2). When the counter reaches
// 10 + bonus (bonus = sum of maxDurability of the standing effects) the item loses one point (not below 0) and the
// counter keeps the rest. Returns true when the counter ran over. Rows without a maximum never wear.
inline bool use(Wear& w, Kind kind, uint32_t id, int amount, int bonus) {
    if (max(kind, id) == 0) return false;
    int limit = kUsesPerPoint + bonus;
    if (limit < 1) limit = 1;
    if (limit > kMaxLimit) limit = kMaxLimit;
    const int counter = static_cast<int>(w.uses) + (amount >= 2 ? 2 : 1);
    if (counter < limit) { w.uses = static_cast<uint8_t>(counter); return false; }
    w.uses = static_cast<uint8_t>(counter - limit);
    if (w.points > 0) --w.points;
    return true;
}

// Ratio above 0.3: intact; at or below 0.3 and above 0: worn; 0: broken. Exact integer form of points / max > 0.3.
// A row without a maximum has nothing to wear and counts as intact.
inline State state(Kind kind, uint32_t id, const Wear& w) {
    const uint32_t m = max(kind, id);
    if (m == 0) return State::Intact;
    if (w.points == 0) return State::Broken;
    return 10u * w.points > 3u * m ? State::Intact : State::Worn;
}

// What the state does to the attack rating or the defence: 1.0, 0.7, 0.5.
inline float factor(State s) { return s == State::Intact ? 1.0f : s == State::Worn ? 0.7f : 0.5f; }

// An effect changes the points of one item; delta has the sign of SpEffect insideDurability, so a negative value
// repairs (Repair Powder -100, Repair -150) and a positive one wears. The result is clamped to 0..max.
inline void change(Wear& w, Kind kind, uint32_t id, int delta) {
    const int64_t m = max(kind, id);
    int64_t p = static_cast<int64_t>(w.points) - delta;
    if (p < 0) p = 0;
    if (p > m) p = m;
    w.points = static_cast<uint16_t>(p);
}

// The repair menu lists an item below its maximum, except bare hands, arrows and bolts (weapon categories 13, 14),
// a weapon with disableRepair, and empty armour slots (maximum 0).
inline bool repairable(Kind kind, uint32_t id, const Wear& w) {
    const durability_source::Row* r = row(kind, id);
    if (!r || r->max == 0) return false;
    if (kind == Kind::Weapon && (id / 100 * 100 == kBareHands || (r->flags & (durability_source::kNoRepair | durability_source::kAmmo)))) return false;
    return w.points < r->max;
}

// price = ceil((1 - points / max) * fixPrice), exact in integers; 0 when the item is not repairable. One purchase
// restores the maximum.
inline int32_t repairPrice(Kind kind, uint32_t id, const Wear& w) {
    if (!repairable(kind, id, w)) return 0;
    const durability_source::Row* r = row(kind, id);
    const int64_t missing = static_cast<int64_t>(r->max) - w.points;
    return static_cast<int32_t>((missing * r->price + r->max - 1) / r->max);
}
} // namespace ds::gameplay::durability
