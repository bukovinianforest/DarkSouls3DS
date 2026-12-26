// First Bell of Awakening at the Undead Parish tower top (KB gameplay semantics 24).
// EMEVD 11010700: ObjAct 11010700 on lever o1202 1011110 -> multiplayer event 10010 -> cutscene 100100
// (100105 + flag 11500200 when the second bell 11400200 is already rung) -> the event's own flag
// 11010700; with that flag set the lever's activation is disabled. EMEVD 11015170 (on 10010): three
// object sounds 130300002 at the bell o1303 1011111, 0.5-2.0 s apart, heard during the cutscene.
// Cutscene 100100 plays through CrowTransfer (camera, player and bell o1303 poses from REMO; the
// lever holds still in it). Without its files the lever falls back to the ObjAct player clip 8000.
// 100105 is a scene from data (StoryScene); without its file 100100 plays instead. Not ported: the lever object's own
// clip 0 (o1202 is a static scene part), network sync and achievement 29.
#include "burg_module.h"
#include "runtime/game_runtime.h"
#include "gameplay/progression/parish_bell_source.h"

namespace ds::runtime {
using namespace ds::app;
namespace pb = gameplay::parish_bell_source;
namespace {
Vec3 vec(const float (&v)[3]) { return Vec3(v[0], v[1], v[2]); }
float nextUnit(uint32_t& state) {
    // xorshift32: WaitRandomSeconds needs a uniform draw, not a reproducible source sequence.
    state ^= state << 13; state ^= state >> 17; state ^= state << 5;
    return float(state >> 8) * (1.0f / 16777216.0f);
}
}

void BurgModule::useBellLever(GameRuntime& rt, RuntimeFrame& f) {
    auto& m = session(rt); auto& b = m.parish_bell; auto& player = playerCharacter(rt);
    auto& p = persistentSession(rt).progression;
    b.hint = false;
    if (p.flag(pb::kRung) || m.actors.player_model < 0 || !player.grounded() ||
        (uiReady(rt) && (dualScreen(rt).menuOpen() || dualScreen(rt).dialogueActive())) ||
        (!player.moving() && player.state() != CharacterState::Idle)) return;
    // ObjActParam 1202: validDist 90 cm from the action dummy, validPlayerAngle 45 deg. The source
    // measures to the dummy; the demake measures horizontally on the tower floor (|dy| <= 1 m).
    const Vec3 stand = vec(pb::kStand), facing = vec(pb::kFacing);
    const Vec3 d = player.position() - stand;
    if (std::sqrt(d.x * d.x + d.z * d.z) > pb::kValidDistance || std::fabs(d.y) > 1.0f) return;
    const Vec3 forward(-std::sin(player.yaw()), 0, -std::cos(player.yaw()));
    if (dot(forward, facing) < std::cos(pb::kPlayerAngleDeg * float(M_PI) / 180.0f)) return;
    b.hint = true;
    if (!(f.down & KEY_A)) return;
    CharacterController::ActionClip clip;
    if (!actionClip(playerView(&m.actors), pb::kPlayerClip, &clip)) {
        logf("Parish bell lever %lu: player clip %lu unavailable", (unsigned long)pb::kLever, (unsigned long)pb::kPlayerClip);
        return;
    }
    if (!p.setFlag(pb::kRung)) { logf("Parish bell lever: persistent flag capacity"); return; }
    // Quelaag's bell first: this one opens Sen's Fortress.
    if (p.flag(pb::kSecondBell) && !p.setFlag(pb::kBothBells)) logf("Parish bell lever: persistent flag capacity");
    b.sounds_left = uint8_t(pb::kSoundRepeats); b.sound_wait = 0;
    b.cutscene_pending = true;
    f.down &= ~KEY_A; combatInput(rt).clear();
    logf("Parish bell rung objact=%lu lever=%lu flag=%lu cutscene=%lu second_bell=%u sounds=%u",
         (unsigned long)pb::kObjAct, (unsigned long)pb::kLever, (unsigned long)pb::kRung, (unsigned long)pb::kCutscene,
         unsigned(p.flag(pb::kSecondBell)), unsigned(pb::kSoundRepeats));
    saveProgression(rt, false);
}

// After the frame that pulled the lever: the cutscene replaces the view; without it, the ObjAct clip.
void BurgModule::startBellCutscene(GameRuntime& rt) {
    auto& m = session(rt); auto& b = m.parish_bell;
    if (!b.cutscene_pending) return;
    b.cutscene_pending = false;
    const auto& p = persistentSession(rt).progression;
    if (p.flag(pb::kSecondBell) && beginStoryScene(rt, pb::kCutsceneBothBells)) return;
    if (beginCrowScene(rt, pb::kCutscene)) return;
    auto& player = playerCharacter(rt);
    CharacterController::ActionClip clip;
    const Vec3 stand = vec(pb::kStand), facing = vec(pb::kFacing);
    // chrSorbType 0: the user is moved to the action point; keep the feet on the floor it stands on.
    const bool acted = m.actors.player_model >= 0 &&
        actionClip(playerView(&m.actors), pb::kPlayerClip, &clip) &&
        player.startAction(clip, Vec3(stand.x, player.position().y, stand.z), std::atan2(-facing.x, -facing.z));
    logf("Parish bell cutscene %lu unavailable; ObjAct player clip %lu %s", (unsigned long)pb::kCutscene,
         (unsigned long)pb::kPlayerClip, acted ? "played" : "unavailable");
}

void BurgModule::cinematicFrame(GameRuntime& rt, float dt) { updateBell(rt, dt); }

void BurgModule::updateBell(GameRuntime& rt, float dt) {
    auto& b = session(rt).parish_bell;
    if (!b.sounds_left) return;
    b.sound_wait -= dt;
    if (b.sound_wait > 0) return;
    const bool played = session(rt).audio.play(pb::kSoundType, pb::kSound, dsf::kSoundAnyMaterial, vec(pb::kBellPosition));
    --b.sounds_left;
    b.sound_wait = pb::kSoundWaitMin + (pb::kSoundWaitMax - pb::kSoundWaitMin) * nextUnit(b.rng);
    logf("Parish bell sound %lu at %lu played=%u remaining=%u", (unsigned long)pb::kSound, (unsigned long)pb::kBell,
         unsigned(played), unsigned(b.sounds_left));
}
} // namespace ds::runtime
