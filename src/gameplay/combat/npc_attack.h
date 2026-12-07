#pragma once

#include <cstdint>

#include "../core/world_collision.h"

namespace ds::gameplay {

// Example combat numbers (no original tables): damage per attack and the NPCs' health.
struct CombatRules {
    float light_damage = 34.0f, heavy_damage = 55.0f;  // the player's attacks
    float npc_damage = 20.0f;                          // an NPC's swing
    float npc_health = 100.0f;
};

// Example NPC attack rule (no original AI): an NPC stands where it is; when the player comes within
// `reach` it turns to the player and swings, then waits a cooldown. No chasing.
struct NpcAttackSettings {
    static constexpr int kMaxAttacks = 15; // c2793 local attack family 3000..3014
    float reach = 2.0f;             // m (horizontal) within which it turns and attacks
    float leave_reach = 2.5f;       // m beyond which it stops turning to the player
    float height_range = 1.0f;      // m: the player's feet within this height of its own
    float turn_rate = 3.14159265f;  // rad/s (180 deg/s)
    float face_tolerance = 0.35f;   // rad: facing the player this closely starts a swing
    float cooldown_min = 1.5f, cooldown_max = 2.5f;  // s after a swing (a fixed sequence per NPC)
    int max_attackers = 3;          // swings at once within crowd_radius of the player
    float crowd_radius = 3.0f;
    int attack_count = 0;           // the app's attack clips: their lengths in seconds
    float attack_seconds[kMaxAttacks] = {};
};

enum class NpcAttackPhase : uint8_t { Idle, Turning, Attacking, Cooldown };

// One bounded pre-turn step. Also used for the last observed target while attack
// admission is disabled by LOS/FOV; never follows an unobserved live position.
float npcAttackPreTurn(float yaw,float target_yaw,float remaining,float tolerance,float rate,float dt);

struct NpcState {           // what the rule reads about an NPC each frame
    Vec3 feet;
    float yaw = 0;          // facing as CharacterWorld: atan2(x, z) of the forward direction
    bool alive = true;
    bool busy = false;      // a hit reaction plays: no turning, no new swing (the cooldown still runs)
    int requested_attack = -1; // optional source policy index; -1 retains legacy cyclic selection
    bool combo_continue = false; // owns the existing attack slot; never starts a new independent attacker
    bool source_combo_window = false; // source-confirmed early successor, otherwise full clip duration
    bool source_attack_facing = false; // use original child-GOAL pre-turn rather than legacy proximity facing
    bool source_recovery = false; // original GOAL queue owns recovery/Wait; no extra demo cooldown
    float attack_turn_remaining = 0, attack_turn_tolerance = 0; // seconds / radians, supplied by the AI clock
};

// Observational admission result, separate from the requested source action.
enum class NpcAdmission : uint8_t { None, Dead, Active, Busy, Cooldown, PlayerDead,
    Height, Range, Turn, Slots, InvalidTurn, Admitted, Occluded, Unavailable, Ineligible, Count };
const char* npcAdmissionName(NpcAdmission reason);
struct NpcCommand {         // what the rule wants this frame
    float yaw = 0;          // the facing to set
    int start = -1;         // attack index to start now (0 .. attack_count - 1), -1 = none
    NpcAdmission admission=NpcAdmission::None;
};

// All NPCs of a map. Deterministic: each NPC cycles through the attacks starting at its index modulo
// attack_count, its cooldowns come from a fixed sequence seeded by its index; reset() restarts both.
class NpcAttackGroup {
public:
    static constexpr int kMaxNpcs = 96;  // every map actor (runtime kMaxActors 88)
    bool init(int count, const NpcAttackSettings& settings);  // false: bad count or no attacks
    void reset();
    const NpcAttackSettings& settings() const { return settings_; }
    int count() const { return count_; }
    // Source animation clips can have different durations per NPC even when they share an attack
    // index. Set once during actor initialization; invalid values are rejected without mutation.
    bool setAttackSeconds(int npc, int attack, float seconds);
    bool setAttackRange(int npc,float reach,float leave_reach,float height_range);
    bool setAttackCount(int npc,int count);
    float leaveReach(int npc)const{return valid(npc)?npc_[npc].leave_reach:settings_.leave_reach;}

    void update(const NpcState* npcs, const Vec3& player, bool player_alive, float dt, NpcCommand* out);
    void interrupt(int i);  // the NPC was hit: its swing ends and its cooldown starts

    NpcAttackPhase phase(int i) const { return valid(i) ? npc_[i].phase : NpcAttackPhase::Idle; }
    int attack(int i) const { return valid(i) ? npc_[i].attack : -1; }          // current or last swing
    float phaseTime(int i) const { return valid(i) ? npc_[i].time : 0.0f; }     // s in the current phase
    int attackers() const { return attackers_; }  // swinging within crowd_radius after the last update

private:
    struct Npc {
        NpcAttackPhase phase = NpcAttackPhase::Idle;
        float time = 0, cooldown = 0;
        int attack = -1, next_attack = 0;
        int attack_count=0;
        float attack_seconds[NpcAttackSettings::kMaxAttacks] = {};
        float reach=0,leave_reach=0,height_range=0;
        bool source_recovery=false;
        uint32_t rng = 1;
    };
    bool valid(int i) const { return i >= 0 && i < count_; }
    float nextCooldown(Npc& n) const;
    void enter(Npc& n, NpcAttackPhase phase) const { n.phase = phase; n.time = 0; }
    NpcAttackSettings settings_;
    Npc npc_[kMaxNpcs];
    int count_ = 0, attackers_ = 0;
};

}  // namespace ds::gameplay
