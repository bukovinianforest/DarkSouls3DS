#include "asylum_events.h"

#include <cmath>

namespace ds::gameplay {
namespace {
using namespace asylum_source;

constexpr uint32_t kFrontGate = 1811111;  // o8541, ObjAct 11810111
constexpr uint32_t kSideDoor = 1811115;   // o8542, event-driven only
constexpr uint32_t kFog = 1811990;        // o8950 (not converted: no model, no collision)
constexpr uint32_t kGroundRegion = 1812996;
constexpr uint32_t kArenaRegion = 1812990;
constexpr uint32_t kBalconyRegion = 1812350;

bool finite(Vec3 p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }

const Object* asylumObject(uint32_t id) {
    for (const Object& o : kObjects) if (o.id == id) return &o;
    return nullptr;
}
}  // namespace

const Region* asylumRegion(uint32_t id) {
    for (const Region& r : kRegions) if (r.id == id) return &r;
    return nullptr;
}

bool insideAsylumRegion(uint32_t id, Vec3 p) {
    const Region* r = asylumRegion(id);
    if (!r || !finite(p)) return false;
    if (r->shape == RegionShape::Sphere) {
        const float dx = p.x - r->x, dy = p.y - r->y, dz = p.z - r->z;
        return dx * dx + dy * dy + dz * dz <= r->radius * r->radius;
    }
    return std::fabs(p.x - r->x) <= r->half_x && std::fabs(p.z - r->z) <= r->half_z &&
           p.y >= r->y && p.y <= r->y + r->height;
}

bool asylumRegionAnchor(uint32_t id, Vec3* position, float* yaw) {
    const Region* r = asylumRegion(id);
    if (!r) return false;
    if (position) *position = Vec3(r->x, r->y, r->z);
    if (yaw) *yaw = msbYawToRuntime(r->msb_yaw_deg);
    return true;
}

void AsylumEventCoordinator::push(AsylumEffectKind kind, uint32_t a, uint32_t b, uint32_t c) {
    if (effect_count_ == kMaxEffects) { ++dropped_; return; }
    AsylumEffect& e = effects_[effect_count_++];
    e.kind = kind;
    e.a = a;
    e.b = b;
    e.c = c;
}

void AsylumEventCoordinator::award(uint32_t lot, ProgressionState& state) {
    push(AsylumEffectKind::LotAwarded, lot, uint32_t(state.awardLot(lot)));
}

void AsylumEventCoordinator::onMapLoad(ProgressionState& state, bool new_session) {
    (void)new_session; // the constructor runs identically for a session start and a reload
    loaded_ = true;
    battle_started_ = ai_enabled_ = hud_ = fog_used_ = false;
    humanity_timer_ = -1.0f; // common 970 returns on load once flag 16 is on: a pending lot 9000 is lost
    // Event 0.
    state.setFlag(11810315, false);
    state.setFlag(11810112, false);
    if (!state.flag(11810312)) {
        state.setFlag(11810310, false);
        state.setFlag(11810314, false);
    }
    const bool defeated = state.flag(16);
    if (defeated) state.setFlag(11810001); // the constructor skips 11810001 once 16 is on
    // Objects reload in their MSB state (closed) unless an event restores them.
    push(AsylumEffectKind::DoorState, kFrontGate, defeated ? 1u : 0u, 1);
    push(AsylumEffectKind::DoorState, kSideDoor, defeated ? 1u : 0u, 1);
    for (const Door& door : kDoors)
        if (state.flag(door.obj_act)) push(AsylumEffectKind::DoorState, door.object, 1, 1); // EndOfAnimation
    // Event 11810300: the normal-route item flags, once per save.
    if (!defeated && !state.flag(11810301)) {
        state.setFlag(50000081);
        state.setFlag(50001661);
        state.setFlag(11810301);
    }
}

void AsylumEventCoordinator::onRest() {
    // Of these events only 11815392 (AI) and 11810310 restart on rest; 11810310's flags persist.
    ai_enabled_ = false;
}

void AsylumEventCoordinator::update(const AsylumFrame& f, ProgressionState& state) {
    if (!loaded_) return;
    const float dt = std::isfinite(f.dt) && f.dt > 0.0f ? f.dt : 0.0f;
    const bool alive = f.player_alive && finite(f.player_feet);
    const bool ground = alive && insideAsylumRegion(kGroundRegion, f.player_feet);
    const bool arena = alive && insideAsylumRegion(kArenaRegion, f.player_feet);
    const bool balcony = alive && insideAsylumRegion(kBalconyRegion, f.player_feet);

    if (!state.flag(16)) {
        // 11810310: the boss leaves its standby point the first time the player reaches the floor.
        if (ground && !state.flag(11810314) && !state.flag(11810310)) {
            state.setFlag(11810314);
            state.setFlag(11810310);
            push(AsylumEffectKind::BossEntrance);
        }
        // 11810311: the front gate shuts and the side door opens. INFERRED: it repeats on every load
        // until the escape, because 11810312 waits for 11810315 that the constructor clears.
        if (ground && !state.flag(11810315) && !state.flag(11810312) && !fog_used_) {
            state.setFlag(11810315);
            state.setFlag(11810311);
            state.setFlag(11810112, false);
            push(AsylumEffectKind::DoorState, kFrontGate, 0, 0); // ForceAnimation(1811111, 3)
            push(AsylumEffectKind::DoorState, kSideDoor, 1, 0);  // ForceAnimation(1811115, 1)
        }
        // 11810312: standing on collision 1813120 behind the side door ends the first encounter.
        if (state.flag(11810315) && f.on_escape_collision) {
            state.setFlag(11810315, false);
            state.setFlag(11810312);
            push(AsylumEffectKind::RespawnPoint, 1812961);
            push(AsylumEffectKind::Save);
            push(AsylumEffectKind::DoorState, kSideDoor, 0, 0); // ForceAnimation(1811115, 3)
            push(AsylumEffectKind::Escaped);
        }
        // 11815393 and 11815392.
        if (!battle_started_ && (ground || balcony)) {
            battle_started_ = true;
            push(AsylumEffectKind::BattleStart);
        }
        if (!ai_enabled_ && ((!state.flag(11810310) && ground) || (state.flag(11810310) && arena) ||
                             battle_started_)) {
            ai_enabled_ = true;
            push(AsylumEffectKind::BossAiEnabled);
        }
        // 11810300: an early kill (before the light wall 11810090) moves the key to Oscar's chain and
        // the boss drop to the hammer.
        if (f.boss_hp_zero && !state.flag(11810090) && !state.flag(11810300)) {
            state.setFlag(50000081, false);
            state.setFlag(50001661, false);
            state.setFlag(50001660);
            state.setFlag(11810300);
        }
    }
    // 11810001, then common 970 slot 21. Guarded by the event's own flag: the boss runtime may already
    // have set 16 on the same frame (updateAsylumDemonBeforeAnimation's victory pulse).
    if (f.boss_dead && !state.flag(11810001)) {
        state.setFlag(16);
        state.setFlag(11810001);
        state.addSouls(asylum_source::kAsylumDemonSouls);
        push(AsylumEffectKind::BossDefeated);
        push(AsylumEffectKind::DoorState, kFrontGate, 1, 0);
        if (state.flag(11810312)) push(AsylumEffectKind::DoorState, kSideDoor, 1, 0);
        award(2660, state);
        humanity_timer_ = 5.0f;
    }
    // 11815394 / 11815395.
    const bool fight_scope = arena || balcony;
    if (!hud_ && !state.flag(16) && state.flag(11810310) && ai_enabled_ && fight_scope) hud_ = true;
    else if (hud_ && (state.flag(16) || f.boss_dead || !fight_scope)) hud_ = false;

    if (humanity_timer_ >= 0.0f) {
        humanity_timer_ -= dt;
        if (humanity_timer_ <= 0.0f) {
            humanity_timer_ = -1.0f;
            award(9000, state);
        }
    }
    // 11810000. The original then plays 180125 and 100225 and moves to Firelink Shrine
    // (respawn 1022960). The map runtime observes this flag and performs the supported
    // fade/loading transition; crow cinematics are not yet handled by the REMO runtime.
    if (alive && !state.flag(kAsylumCompletionFlag) && insideAsylumRegion(1812000, f.player_feet)) {
        state.setFlag(kAsylumCompletionFlag);
        push(AsylumEffectKind::LevelComplete);
        push(AsylumEffectKind::Save);
    }
}

bool AsylumEventCoordinator::fogPromptAvailable(Vec3 feet, Vec3 facing, const ProgressionState& state) const {
    if (!loaded_ || state.flag(16) || !insideAsylumRegion(1812998, feet)) return false;
    const Object* fog = asylumObject(kFog);
    if (!fog) return false;
    // line_intersects 1811990: the player looks through the fog plane (INFERRED as a facing test).
    const float dx = fog->x - feet.x, dz = fog->z - feet.z;
    const float d = std::sqrt(dx * dx + dz * dz);
    return d < 0.3f || (facing.x * dx + facing.z * dz) / d >= 0.35f;
}

bool AsylumEventCoordinator::traverseFog(ProgressionState& state) {
    if (!loaded_ || state.flag(16)) return false;
    fog_used_ = true;
    push(AsylumEffectKind::BossMove, 1812301);
    push(AsylumEffectKind::PlayerFace, 1812997);
    push(AsylumEffectKind::PlayerAnimation, 7410);
    push(AsylumEffectKind::DoorState, kSideDoor, 0, 0);
    if (state.flag(11810112)) push(AsylumEffectKind::DoorState, kFrontGate, 0, 0);
    return true; // RESTART: available again
}

void AsylumEventCoordinator::onObjectActivated(uint32_t object, ProgressionState& state) {
    if (object == kFrontGate) { state.setFlag(11810112); return; } // 11810111 (restarts)
    for (const Door& door : kDoors) {
        if (door.object != object) continue;
        state.setFlag(door.obj_act); // 11810100 slots / 11810110: EnableFlag(obj_act_id)
        if (door.dialog) push(AsylumEffectKind::Dialog, door.dialog);
        return;
    }
}

bool AsylumEventCoordinator::bossEngages(Vec3 feet) const {
    return ai_enabled_ && (insideAsylumRegion(kArenaRegion, feet) || insideAsylumRegion(kBalconyRegion, feet));
}

}  // namespace ds::gameplay
