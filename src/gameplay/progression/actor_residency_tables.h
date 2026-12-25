// Character models that may sleep while the player is far from every placement of theirs.
// A sleeping model keeps its metadata (clips, events, placements, combat volumes) and every
// actor's slot and state; its animation keys and GPU mesh are released and read again on wake.
// Every placement of a listed model belongs to the unit, so a model shared across the map
// (c2500, c2550, the player, bosses) is never listed and is always resident. An object unit
// (Unit::object) is one placed object of a model with no actor: drawn only, no collision or AI.
#pragma once
#include <cstdint>
#include <cstring>
namespace ds::gameplay::actor_residency {
struct Unit {
    uint16_t map;          // world_maps id
    const char* model;
    // Distances from the player to a living member's MSB home (and current position):
    // nearer than load_radius wakes the unit, farther than release_radius (with every member
    // out of combat) lets it sleep. The view ends at 42 m inside full fog (draw distance 60).
    float load_radius;
    float release_radius;
    // Key bytes the map load puts in linear memory beyond contextMotion's clips (clips in order,
    // while they fit): normal heap they leave to the units awake beside them and to the Lua AI.
    uint32_t linear_keys;
    // An object (objs/, one MSB placement, no Actor): distances are taken to its bounds over every
    // pose; it follows distance even with the whole roster held (full_roster), takes no awake-limit
    // slot and only free room (no unit or group sleeps for it, no group waits for it), and Burg's
    // geometry budget leaves its bytes to the streamed world while it is far
    // (residencyGeometryClaim). Its map module poses it at each wake (residencyObjectsPlaced).
    bool object;
    // A boss of a hand-written arena (BossActor, no Actor): like an object it follows distance with the whole roster
    // held, takes no awake-limit slot and leaves its bytes to the streamed world while the player is far. Its claim
    // starts before its wake, which needs far more room than the streamed world leaves free.
    bool arena=false;
};
inline constexpr Unit kUnits[]={
    // Upper Burg: at least 74 m from the tower knight and 90 m from the Parish courtyard.
    // The 17 hollows are awake beside every other unit on the route. Console run r637c282c
    // (2026-12-05): with them awake the normal heap had 2 088 160 B free, 25 616 B short of the
    // boar's need and ~270 KB short of the tower knight's. 384 KiB of their keys in linear memory
    // make both pairs fit; the geometry budget leaves that much less (residencyLinearReserve).
    {1001,"c2540",55.f,70.f,384u<<10,false},
    {1001,"c2792",55.f,70.f,0,false},
    // n6001 (Solaire) is not a unit: BurgModule poses, names and enables him from map load on.
    // Parish tower and courtyard: the knight's tower is 33 m from the nearest altar hollow.
    {1001,"c2793",55.f,70.f,0,false},
    {1001,"c3460",55.f,70.f,0,false},
    // Parish: the two Balder Knights by the church (one DSA, two NpcParam motion families) and
    // the Berenike Knight under it. All 673 KiB of the Balders' keys in linear memory: the people of Burg (their
    // models without clips, their talk) take 0.5 MB of the normal heap, which kept this last unit asleep.
    {1001,"c2560",55.f,70.f,1u<<20,false},
    {1001,"c2570",55.f,70.f,0,false},
    // Andre, the smith under the church: he only speaks, one idle clip.
    {1001,"c2640",55.f,70.f,0,false},
    // The Firelink lift drawn in the Parish doorway (o1460_0000, posed from the lift flags; its
    // 351 KiB mesh): the radii of the Berenike Knight in the same room. Its bounds span
    // 150 m of height (y -44.5..105.8), so they, not its origin at the shaft's foot, give the distance.
    {1001,"o1460",55.f,70.f,0,true},
    // The Taurus Demon on his tower and the Bell Gargoyles on the church roof: 1.4 and 2.5 MB of linear memory. The fog
    // is opaque at 32 m; the rest is the time a wake takes at a run (Azahar: 4.1 and 7.5 s with the streamed world's
    // blocks to free first).
    {1001,"c2250",58.f,70.f,8u<<20,false,true},
    {1001,"c5350",62.f,74.f,8u<<20,false,true},
};
// Units awake at once on a map (a wake in progress counts; object units do not). The nearest
// needed units wake first; when the limit is reached, the farthest quiet unit sleeps for a nearer one.
struct MapLimit { uint16_t map; uint8_t max_awake; };
inline constexpr MapLimit kLimits[]={
    // No point of Burg is within 42 m (the fog's view) of members of more than two units (a 1 m
    // grid over the placements at every member height); three units meet only inside 55 m, beyond
    // the view. Two units keep everything in view awake.
    {1001,2},
};
// Placement groups: members of models the whole map keeps resident (c2500, c2550) that sleep by
// placement, nearest member first and one per update. A sleeping member has no instance, combat
// volume or Lua environment: about 10 KB of normal heap each (its copy of the shared AI functions)
// plus its pose. Its slot, HP, death and loot state stay. Units wake first: a group waits while a
// needed unit sleeps.
struct Group {
    uint16_t map;
    const char* name;
    const char* const* parts; // MSB parts
    uint8_t part_count;
    float load_radius;
    float release_radius;
};
// Lower Parish passage (8-12 m from the boar and the gate guard: awake with the courtyard) and
// the soldier above it.
inline constexpr const char* kParishPassage[]={"c2500_0002","c2500_0003","c2500_0004","c2500_0005",
    "c2500_0006","c2500_0007","c2500_0028","c2500_0029","c2550_0031"};
// The church's upper floor and the road soldiers. Its nearest hollow is 39.5 m from the boar on
// another floor: the shorter radius keeps it asleep during the courtyard fight. The view ends at
// 42 m inside full fog.
inline constexpr const char* kParishChurch[]={"c2500_0040","c2500_0041","c2500_0042","c2500_0043",
    "c2500_0044","c2500_0045","c2500_0047","c2500_0048","c2500_0049","c2500_0050",
    "c2550_0045","c2550_0046","c2550_0047","c2550_0048"};
inline constexpr Group kGroups[]={
    {1001,"parish-passage",kParishPassage,uint8_t(sizeof(kParishPassage)/sizeof(kParishPassage[0])),55.f,70.f},
    {1001,"parish-church",kParishChurch,uint8_t(sizeof(kParishChurch)/sizeof(kParishChurch[0])),35.f,45.f},
};
// kGroups index of a map's placement, or -1.
inline int groupFor(uint16_t map,const char* part) {
    if(part)for(unsigned g=0;g<sizeof(kGroups)/sizeof(kGroups[0]);++g)if(kGroups[g].map==map)
        for(unsigned i=0;i<kGroups[g].part_count;++i)if(!std::strcmp(kGroups[g].parts[i],part))return int(g);
    return -1;
}
inline const Unit* unitFor(uint16_t map,const char* model) {
    if(model)for(const auto& u:kUnits)if(u.map==map && !std::strcmp(u.model,model))return &u;
    return nullptr;
}
inline int maxAwake(uint16_t map) {
    for(const auto& l:kLimits)if(l.map==map)return l.max_awake;
    return int(sizeof(kUnits)/sizeof(kUnits[0]));
}
} // namespace ds::gameplay::actor_residency
