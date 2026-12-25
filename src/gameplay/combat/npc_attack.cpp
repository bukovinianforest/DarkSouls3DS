#include "npc_attack.h"

#include <cmath>

namespace ds::gameplay {

float npcAttackPreTurn(float yaw,float target_yaw,float remaining,float tolerance,float rate,float dt) {
    if(!std::isfinite(yaw)||!std::isfinite(target_yaw)||!std::isfinite(remaining)||remaining<0||
       !std::isfinite(tolerance)||tolerance<0||!std::isfinite(rate)||rate<0||!std::isfinite(dt)||dt<0)return yaw;
    const float diff=std::remainder(target_yaw-yaw,6.2831853f);
    const float excess=std::fmax(0.0f,std::fabs(diff)-tolerance);
    const float turn=std::fmin(rate*std::fmin(dt,remaining),excess);
    return turn>0?std::remainder(yaw+std::copysign(turn,diff),6.2831853f):yaw;
}

bool NpcAttackGroup::init(int count, const NpcAttackSettings& settings) {
    count_ = 0;
    if (count < 0 || count > kMaxNpcs || settings.attack_count < 1 || settings.attack_count > NpcAttackSettings::kMaxAttacks)
        return false;
    for (int k = 0; k < settings.attack_count; k++)
        if (!(settings.attack_seconds[k] > 0) || !std::isfinite(settings.attack_seconds[k])) return false;
    settings_ = settings;
    count_ = count;
    for (int i = 0; i < count_; i++) npc_[i] = Npc();
    reset();
    return true;
}

bool NpcAttackGroup::setAttackSeconds(int npc, int attack, float seconds) {
    if (!valid(npc) || attack < 0 || attack >= settings_.attack_count || !(seconds > 0) || !std::isfinite(seconds))
        return false;
    npc_[npc].attack_seconds[attack] = seconds;
    return true;
}

bool NpcAttackGroup::setAttackCount(int npc,int count) {
    if(!valid(npc)||count<1||count>settings_.attack_count||npc_[npc].phase==NpcAttackPhase::Attacking)return false;
    npc_[npc].attack_count=count;npc_[npc].next_attack%=count;return true;
}

void NpcAttackGroup::reset() {
    for (int i = 0; i < count_; i++) {
        float durations[NpcAttackSettings::kMaxAttacks];
        for (int k = 0; k < settings_.attack_count; k++) durations[k] = npc_[i].attack_seconds[k];
        const float reach=npc_[i].reach,leave=npc_[i].leave_reach,height=npc_[i].height_range;
        const int attack_count=npc_[i].attack_count;
        npc_[i] = Npc();
        npc_[i].reach=reach>0?reach:settings_.reach;
        npc_[i].leave_reach=leave>0?leave:settings_.leave_reach;
        npc_[i].height_range=height>0?height:settings_.height_range;
        npc_[i].attack_count=attack_count>0 ? attack_count : settings_.attack_count;
        npc_[i].next_attack = i % npc_[i].attack_count;
        for (int k = 0; k < settings_.attack_count; k++)
            npc_[i].attack_seconds[k] = durations[k] > 0 ? durations[k] : settings_.attack_seconds[k];
        npc_[i].rng = 0x9E3779B9u * uint32_t(i + 1);
    }
    attackers_ = 0;
}

bool NpcAttackGroup::setAttackRange(int npc,float reach,float leave,float height) {
    if(!valid(npc)||!std::isfinite(reach)||!std::isfinite(leave)||!std::isfinite(height)||
       reach<=0||leave<reach||height<=0)return false;
    npc_[npc].reach=reach;npc_[npc].leave_reach=leave;npc_[npc].height_range=height;return true;
}

float NpcAttackGroup::nextCooldown(Npc& n) const {
    if(n.source_recovery)return 0; // the original queue supplies its own recovery goals
    n.rng = n.rng * 1664525u + 1013904223u;  // LCG: the same sequence after every reset
    const float u = float(n.rng >> 8) / float(1u << 24);
    return settings_.cooldown_min + (settings_.cooldown_max - settings_.cooldown_min) * u;
}

void NpcAttackGroup::interrupt(int i) {
    if (!valid(i) || npc_[i].phase != NpcAttackPhase::Attacking) return;
    Npc& n = npc_[i];
    n.cooldown = nextCooldown(n);
    enter(n, NpcAttackPhase::Cooldown);
}

const char* npcAdmissionName(NpcAdmission reason) {
    static const char* names[]={"none","dead","active","busy","cooldown","player-dead",
        "height","range","turn","slots","invalid-turn","admitted","occluded","unavailable-clip","ineligible"};
    const unsigned i=unsigned(reason);return i<unsigned(NpcAdmission::Count)?names[i]:"invalid";
}
void NpcAttackGroup::update(const int16_t* who, int listed, const NpcState* npcs, const Vec3& the_player, bool the_player_alive,
                            float dt, NpcCommand* out) {
    if (!(dt >= 0) || !std::isfinite(dt)) dt = 0;
    const NpcAttackSettings& s = settings_;
    Vec3 player = the_player;  // or whom the NPC at hand fights instead
    bool player_alive = the_player_alive;
    // swings now within crowd_radius of the player: a new one starts only below max_attackers
    auto near_player = [&](const Vec3& feet, float radius,float height) {
        const float dx = player.x - feet.x, dz = player.z - feet.z;
        return dx * dx + dz * dz <= radius * radius && std::fabs(player.y - feet.y) <= height;
    };
    const auto valid_pose = [&](const NpcState& n) {
        const Vec3 d=player-n.feet;
        return std::isfinite(player.x)&&std::isfinite(player.y)&&std::isfinite(player.z)&&
               std::isfinite(n.feet.x)&&std::isfinite(n.feet.y)&&std::isfinite(n.feet.z)&&std::isfinite(n.yaw)&&
               std::isfinite(dot(d,d));
    };
    attackers_ = 0;
    for (int k = 0; k < listed; k++) {
        const Npc& n = npc_[who ? who[k] : k];
        if (n.phase == NpcAttackPhase::Attacking && npcs[k].alive && !npcs[k].own_target && valid_pose(npcs[k]) &&
            (npcs[k].source_attack_facing || near_player(npcs[k].feet,std::fmax(s.crowd_radius,n.reach),n.height_range)))
            attackers_++;
    }
    for (int k = 0; k < listed; k++) {
        Npc& n = npc_[who ? who[k] : k];
        const NpcState& in = npcs[k];
        n.source_recovery=in.source_recovery;
        player = in.own_target ? in.target : the_player;
        player_alive = in.own_target ? in.target_alive : the_player_alive;
        NpcCommand& cmd = out[k];
        cmd.yaw = in.yaw;
        cmd.start = -1;
        cmd.admission=NpcAdmission::None;
        n.time += dt;
        if (!in.alive) {
            cmd.admission=NpcAdmission::Dead;
            if (n.phase != NpcAttackPhase::Idle) enter(n, NpcAttackPhase::Idle);
            continue;
        }
        if(!valid_pose(in)) {
            cmd.admission=NpcAdmission::Ineligible;
            enter(n,NpcAttackPhase::Idle);
            continue;
        }
        if (n.phase == NpcAttackPhase::Attacking) {
            cmd.admission=NpcAdmission::Active;
            if (n.time < n.attack_seconds[n.attack] && !(in.combo_continue && in.source_combo_window)) continue;
            if(in.combo_continue && !in.busy && player_alive &&
               std::fabs(player.y-in.feet.y)<=n.height_range &&
               (in.source_attack_facing || near_player(in.feet,n.leave_reach,n.height_range)) &&
               in.requested_attack>=0 && in.requested_attack<n.attack_count) {
                n.attack=in.requested_attack;
                enter(n,NpcAttackPhase::Attacking);
                cmd.start=n.attack;
                cmd.admission=NpcAdmission::Admitted;
                continue; // same actor, same concurrency slot, no recovery bypass for another NPC
            }
            if(n.time<n.attack_seconds[n.attack])continue; // rejected early successor cannot truncate this swing
            n.cooldown = nextCooldown(n);
            enter(n, NpcAttackPhase::Cooldown);
            // Let the owner consume completion before admitting another clip.
            // Zero source cooldown must never replay this stale requested_attack.
            if(n.source_recovery)continue;
        }
        if (n.phase == NpcAttackPhase::Cooldown && n.time >= n.cooldown) enter(n, NpcAttackPhase::Idle);
        if (in.busy) {cmd.admission=NpcAdmission::Busy;continue;}
        const float dx = player.x - in.feet.x, dz = player.z - in.feet.z;
        const float dist = std::sqrt(dx * dx + dz * dz);
        const bool level = std::fabs(player.y - in.feet.y) <= n.height_range;
        // The verified CommonAttack request already passed the source decision /
        // explicit Approach. Keep native pre-turn, life, source combo and LOS at
        // the owner; do not add a second legacy proximity gate to its animation.
        const bool in_reach = player_alive && level && (in.source_attack_facing || dist <= n.reach);
        const bool in_view = player_alive && level && (in.source_attack_facing || dist <= n.leave_reach);
        if (n.phase == NpcAttackPhase::Idle && in_reach) enter(n, NpcAttackPhase::Turning);
        if (n.phase == NpcAttackPhase::Turning && !in_view) {
            enter(n, NpcAttackPhase::Idle);
            continue;
        }
        if (n.phase == NpcAttackPhase::Idle || !in_view || (!in.source_attack_facing && dist < 1e-3f)) {
            cmd.admission=!player_alive?NpcAdmission::PlayerDead:!level?NpcAdmission::Height:NpcAdmission::Range;
            continue;
        }
        // Legacy Turning/Cooldown follows the player. Original source attacks may
        // turn only during their own pre-turn budget; waiting for a crowd slot must
        // not restart it or make a zero-turn attack swivel toward a moving target.
        const float want = std::atan2(dx, dz);
        const float diff = std::remainder(want - in.yaw, 6.2831853f);
        bool facing_ready;
        if(in.source_attack_facing) {
            if(!std::isfinite(in.attack_turn_remaining) || in.attack_turn_remaining<0 ||
               !std::isfinite(in.attack_turn_tolerance) || in.attack_turn_tolerance<0) {
                cmd.admission=NpcAdmission::InvalidTurn;continue;
            }
            // Stop at the source tolerance instead of rotating all the way to the
            // target. The existing per-NPC turn speed remains a port convention.
            cmd.yaw=npcAttackPreTurn(in.yaw,want,in.attack_turn_remaining,in.attack_turn_tolerance,s.turn_rate,dt);
            facing_ready=in.attack_turn_remaining<=dt ||
                std::fabs(std::remainder(want-cmd.yaw,6.2831853f))<=in.attack_turn_tolerance+1e-6f;
        } else {
            const float step = s.turn_rate * dt;
            cmd.yaw = std::remainder(in.yaw + std::fmax(-step, std::fmin(step, diff)), 6.2831853f);
            facing_ready=std::fabs(std::remainder(want-cmd.yaw,6.2831853f))<=s.face_tolerance;
        }
        if (n.phase != NpcAttackPhase::Turning || !in_reach || (!in.own_target && attackers_ >= s.max_attackers)) {
            cmd.admission=n.phase==NpcAttackPhase::Cooldown?NpcAdmission::Cooldown:
                          !in_reach?NpcAdmission::Range:NpcAdmission::Slots;continue;
        }
        if (!facing_ready) {cmd.admission=NpcAdmission::Turn;continue;}
        n.attack = in.requested_attack>=0 && in.requested_attack<n.attack_count ? in.requested_attack : n.next_attack;
        n.next_attack = (n.next_attack + 1) % n.attack_count;
        enter(n, NpcAttackPhase::Attacking);
        cmd.start = n.attack;
        cmd.admission=NpcAdmission::Admitted;
        if (!in.own_target && (in.source_attack_facing || near_player(in.feet,std::fmax(s.crowd_radius,n.reach),n.height_range))) attackers_++;
    }
}

}  // namespace ds::gameplay
