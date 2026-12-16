// Firelink Shrine <-> Undead Parish lift o1460 (m10_02 EMEVD 0, 11020300, 11020301). The driver of
// gameplay::firelink_lift::Machine: one clock (MapSession::firelink_lift.time) seeks the drawn object,
// moves the two bound platform parts, switches the gate parts and carries the rider. The Burg draws
// the same object in the Parish doorway, posed from the flags only. Values: firelink_lift_source.h.
#include "firelink_module.h"
#include "runtime/game_runtime.h"
#include "gameplay/progression/firelink_lift.h"

namespace ds::runtime {
using namespace ds::app;
namespace fs = gameplay::firelink_lift_source;
namespace fl = gameplay::firelink_lift;
namespace {
constexpr uint32_t kReferencePose = UINT32_MAX;  // FirelinkLift::clip before the first activation (bind pose)
constexpr uint32_t kMaxLiftTracks = 16;          // o1460 has 12 bones, all tracked

bool isRide(uint32_t clip) {
    return clip == fs::kClipFirstDown || clip == fs::kClipAUp || clip == fs::kClipADown;
}

int findPart(const CollisionData& c, const char* name) {
    int found = -1;
    for (uint32_t i = 0; i < c.part_count; ++i)
        if (!std::strcmp(c.parts[i].name, name)) {
            if (found >= 0) return -1;  // ambiguous: refuse
            found = int(i);
        }
    return found;
}

int findBone(const CharacterData& d, const char* name) {
    for (uint32_t i = 0; i < d.bone_count; ++i)
        if (!std::strncmp(d.bones[i].name, name, sizeof(d.bones[i].name))) return int(i);
    return -1;
}

// Model-space y of `bone` at clip time t with its parent chain composed (parish_gate::gateHeight reads
// one track under an identity root; here every o1460 bone hangs below the root o1460).
bool boneHeight(const CharacterData& d, int clip, float t, int bone, float* y) {
    if (!d.info || !d.bones || bone < 0 || uint32_t(bone) >= d.bone_count || d.info->track_count > kMaxLiftTracks ||
        !ds::isFinite(t))
        return false;
    ClipSample sample;
    if (!sampleClip(d, clip, t, false, &sample)) return false;
    LocalTq local[kMaxLiftTracks];
    sampleLocals(sample, d.info->track_count, local);
    Mat34 m{};
    bool first = true;
    for (int b = bone; b >= 0; b = d.bones[b].parent) {
        const auto& src = d.bones[b];
        if (src.parent >= b || src.track >= int(d.info->track_count)) return false;  // parents precede children
        const Mat34 l = src.track >= 0 ? mat34FromTq(local[src.track].t, local[src.track].q)
                                       : mat34FromTq(src.local_t, src.local_q);
        m = first ? l : mul34(l, m);
        first = false;
    }
    *y = m.m[1][3];
    return ds::isFinite(*y);
}

// Platform offsets (bone y - kBindY) of `clip` at `t`; the reference pose is the bind (offset 0).
bool platformOffsets(const CharacterData& d, const int bone[2], int clip, float t, float out[2]) {
    for (int i = 0; i < 2; ++i) {
        if (clip < 0) { out[i] = 0; continue; }
        float y;
        if (!boneHeight(d, clip, t, bone[i], &y)) return false;
        out[i] = y - fs::kBindY;
    }
    return true;
}

// Shows clip `id` at its start (or its end) at speed 0: the caller's clock seeks it.
bool showClip(Actors& a, CharHandle h, uint32_t id, bool end, int* index, float* duration) {
    const auto ah = a.world.animation(h);
    const int model = a.anim.modelOf(ah), clip = a.anim.findClip(model, id);
    AnimClipInfo info;
    if (clip < 0 || !a.anim.clipInfo(model, clip, &info)) return false;
    AnimPlayParams p;
    p.loop = AnimLoop::Once; p.fade = 0; p.speed = 0;
    p.start_time = end ? info.duration : 0;
    if (!a.anim.play(ah, clip, p)) return false;
    if (index) *index = clip;
    if (duration) *duration = info.duration;
    return true;
}

// EMEVD 0: the end of clip 11 or 12 at speed 0, or nothing (the bind pose) before the first activation.
bool showRestorePose(Actors& a, CharHandle h, const fl::Command& c, int* index, float* duration) {
    if (c.stop_pose) {
        a.anim.stop(a.world.animation(h));
        *index = -1;
        *duration = 0;
        return true;
    }
    return showClip(a, h, c.pose_end_clip, true, index, duration);
}

// Gate parts are on while their pair is drawn closed. Outside a ride: A closed iff A is at the bottom
// (S1), B closed otherwise (S0 and the bind pose). During a ride clip the departing pair closes at
// kGateCloseMid and the arriving pair opens at kGateOpenMid.
// (MapSession::FirelinkLift is private to the session's friends: deduced, not named.)
template <class Lift> void applyGates(Lift& L, CollisionWorld& world) {
    bool on[2] = {L.machine.aBottom(), !L.machine.aBottom()};
    if (isRide(L.clip)) {
        on[fs::kClosingPair[L.clip]] = L.time >= fs::kGateCloseMid;
        on[fs::kOpeningPair[L.clip]] = L.time < fs::kGateOpenMid;
    }
    // A failed switch (a part sharing vertices; never for converted o1460 parts) is retried every frame
    // but logged once per switch.
    for (int i = 0; i < 2; ++i) {
        const uint32_t part = uint32_t(L.gate_part[i]);
        if (world.partEnabled(part) == on[i] || world.setPartEnabled(part, on[i])) {
            L.gate_fail_logged[i] = -1;
        } else if (L.gate_fail_logged[i] != int8_t(on[i])) {
            L.gate_fail_logged[i] = int8_t(on[i]);
            logf("Firelink lift: gate part %s could not switch %s", fs::kGatePart[i], on[i] ? "on" : "off");
        }
    }
}

template <class Lift> void applyCollision(Lift& L, CollisionWorld& world) {
    if (!L.present) return;
    for (int i = 0; i < 2; ++i) world.setVerticalOffset(uint32_t(L.platform_part[i]), L.offset[i]);
    applyGates(L, world);
}

Vec3 staticPoint(const Mat34& w, const float p[3]) {
    return Vec3(w.m[0][0] * p[0] + w.m[0][1] * p[1] + w.m[0][2] * p[2] + w.m[0][3],
                w.m[1][0] * p[0] + w.m[1][1] * p[1] + w.m[1][2] * p[2] + w.m[1][3],
                w.m[2][0] * p[0] + w.m[2][1] * p[1] + w.m[2][2] * p[2] + w.m[2][3]);
}
} // namespace

// Before placement. Old bundles (one o1460_0000 part, no objs/o1460) keep the static lift.
bool FirelinkModule::prepareCollision(GameRuntime& rt) {
    auto& m = session(rt); auto& L = m.firelink_lift; auto& a = m.actors;
    L = {};
    int parts[4];
    for (int i = 0; i < 2; ++i) {
        parts[i] = findPart(m.coll, fs::kPlatformPart[i]);
        parts[2 + i] = findPart(m.coll, fs::kGatePart[i]);
    }
    if (parts[0] < 0 && parts[1] < 0 && parts[2] < 0 && parts[3] < 0) {
        logf("Firelink lift: no split o1460 collision; static scenery");
        return true;
    }
    const auto* data = a.world.valid(a.lift) ? a.world.modelData(a.world.model(a.lift)) : nullptr;
    int bones[2] = {-1, -1};
    for (int i = 0; data && i < 2; ++i) bones[i] = findBone(*data, fs::kPlatformBone[i]);
    if (parts[0] < 0 || parts[1] < 0 || parts[2] < 0 || parts[3] < 0 || !data || bones[0] < 0 || bones[1] < 0) {
        logf("Firelink lift: collision parts %d/%d/%d/%d object=%u bones %d/%d incomplete; lift disabled",
             parts[0], parts[1], parts[2], parts[3], unsigned(data != nullptr), bones[0], bones[1]);
        return true;
    }
    // All four parts start enabled (the doors_open option switches every door-flagged part off at load).
    for (int i = 0; i < 4; ++i) m.world.setPartEnabled(uint32_t(parts[i]), true);
    // A disabled lift never moves the platforms, so a platform part left enabled at its bind pose would be an
    // invisible floor at the top of shaft A (the drawn pose follows the flags). Switch both off and leave the
    // gates as drawn.
    // A platform already bound to a vertical slot cannot be switched off (setPartEnabled refuses); it is
    // moved far below the map instead.
    auto disableLift = [&]() {
        for (int i = 0; i < 2; ++i) {
            const uint32_t part = uint32_t(parts[i]);
            if (!m.world.setPartEnabled(part, false)) m.world.setVerticalOffset(part, -100000.0f);
        }
    };
    for (int i = 0; i < 2; ++i)
        if (m.col_query.broadPhase() == CollisionBroadPhase::Bvh &&
            !m.world.coversVerticalTravel(m.coll_bvh, uint32_t(parts[i]), fs::kLowestOffset, fs::kHighestOffset)) {
            logf("Firelink lift: collision BVH misses the %s travel; lift disabled", fs::kPlatformPart[i]);
            disableLift();
            return true;
        }
    // The gates' backups are reserved here (vertex ownership checked once, at load); CollisionWorld keeps
    // a reserved backup across enable/disable, so no gate switch allocates during a ride.
    if (!m.world.bindVerticalPart(uint32_t(parts[0])) || !m.world.bindVerticalPart(uint32_t(parts[1])) ||
        !m.world.preparePartDisable(uint32_t(parts[2])) || !m.world.preparePartDisable(uint32_t(parts[3]))) {
        logf("Firelink lift: vertical slots or gate part backups unavailable; lift disabled");
        disableLift();
        return true;
    }
    for (int i = 0; i < 2; ++i) {
        L.platform_part[i] = parts[i];
        L.gate_part[i] = parts[2 + i];
        L.platform_bone[i] = bones[i];
    }
    L.present = true;
    restoreLift(rt, true);
    logf("Firelink lift: parts PA=%d PB=%d GA=%d GB=%d bound; travel %.3f..%.3f", parts[0], parts[1], parts[2], parts[3],
         fs::kLowestOffset, fs::kHighestOffset);
    return true;
}

// EMEVD 0 on map load, after a rest or a respawn: the pose from the two flags; a running ride is dropped
// (its flags were written before it started, so the destination pose is shown).
void FirelinkModule::restoreLift(GameRuntime& rt, bool log) {
    auto& m = session(rt); auto& L = m.firelink_lift; auto& a = m.actors;
    const auto& p = persistentSession(rt).progression;
    const fl::Command c = L.machine.restore(p.flag(fs::kFlagActivated), p.flag(fs::kFlagABottom));
    L.running = L.sound_pending = L.flag_write_logged = false;
    L.time = 0;
    L.clip = c.stop_pose ? kReferencePose : c.pose_end_clip;
    L.object = a.lift;
    if (!a.world.valid(a.lift)) return;
    a.anim.setForcedLod(a.world.animation(a.lift), 0);  // the drawn platforms follow the collision every frame
    int clip = -1;
    float duration = 0;
    const auto* data = a.world.modelData(a.world.model(a.lift));
    if (!showRestorePose(a, a.lift, c, &clip, &duration)) {
        logf("Firelink lift: restore pose clip %lu unavailable", (unsigned long)c.pose_end_clip);
        L.present = false;
        return;
    }
    L.time = L.duration = duration;
    if (L.present && (!data || !platformOffsets(*data, L.platform_bone, clip, duration, L.offset))) {
        logf("Firelink lift: restore pose lost its platform bones; lift disabled");
        L.present = false;
        return;
    }
    applyCollision(L, m.world);
    if (log)
        logf("Firelink lift restore flags 11020300/11020302=%u/%u pose=%s offsets %.4f/%.4f gates A/B=%u/%u",
         unsigned(p.flag(fs::kFlagActivated)), unsigned(p.flag(fs::kFlagABottom)),
         c.stop_pose ? "bind" : c.pose_end_clip == fs::kPoseS1 ? "clip12" : "clip11", L.offset[0], L.offset[1],
         unsigned(L.present && m.world.partEnabled(uint32_t(L.gate_part[0]))),
         unsigned(L.present && m.world.partEnabled(uint32_t(L.gate_part[1]))));
}

void FirelinkModule::beforePlayerSteps(GameRuntime& rt, RuntimeFrame&, float dt) {
    auto& m = session(rt); auto& L = m.firelink_lift; auto& a = m.actors;
    if (!L.present || !a.world.valid(L.object)) return;
    if (!ds::isFinite(dt) || dt < 0) dt = 0;
    auto& player = playerCharacter(rt);
    auto& progression = persistentSession(rt).progression;
    CharTransform object;
    if (!a.world.getTransform(L.object, &object)) return;
    const Vec3 feet = player.position();
    // 1. The rider stands on a platform as it was before this frame's motion.
    int rider = -1;
    if (player.grounded() && player.health() > 0)
        for (int i = 0; i < 2 && rider < 0; ++i) {
            const float top = object.position.y + fs::kBindY + L.offset[i];
            if (std::fabs(feet.x - fs::kPlatformX) <= fs::kFootprintHalfX &&
                std::fabs(feet.z - fs::kPlatformZ[i]) <= fs::kFootprintHalfZ && std::fabs(feet.y - top) <= .1f)
                rider = i;
        }
    // 2./3. The machine; a flag request is written, saved and acknowledged in this frame.
    const bool present = player.health() > 0 && player.state() != CharacterState::Dead;
    const bool finished = L.running && L.time >= L.duration;
    if (finished) L.running = false;
    fl::Command c = L.machine.update(feet, present, finished, false);
    if (!c.flagRequest()) L.flag_write_logged = false;
    if (c.flagRequest()) {
        auto next = progression;
        bool written = true;
        if (c.set_activated) written = next.setFlag(fs::kFlagActivated) && written;
        if (c.set_a_bottom >= 0) written = next.setFlag(fs::kFlagABottom, c.set_a_bottom == 1) && written;
        if (written) {
            progression = next;
            saveProgression(rt, false);
            L.flag_write_logged = false;
            c = L.machine.update(feet, present, false, true);
        } else if (!L.flag_write_logged) {
            L.flag_write_logged = true;  // once per request; it repeats every frame until a write succeeds
            logf("Firelink lift: flag write 11020300/11020302 refused; the request repeats");
        }
    }
    bool started = false;
    if (c.clip >= 0) {
        int index;
        float duration;
        if (!showClip(a, L.object, uint32_t(c.clip), false, &index, &duration)) {
            logf("Firelink lift: clip %ld unavailable; lift disabled", (long)c.clip);
            L.present = false;
            return;
        }
        L.clip = uint32_t(c.clip);
        L.running = started = true;
        L.time = 0;
        L.duration = duration;
        logf("Firelink lift clip=%lu flags 11020300/11020302=%u/%u rider=%d", (unsigned long)L.clip,
             unsigned(progression.flag(fs::kFlagActivated)), unsigned(progression.flag(fs::kFlagABottom)), rider);
    }
    if (L.running) {
        // 4. This map's single clock: the drawn pose and the collision sample the same time.
        const float from = L.time;
        L.time = std::fmin(L.duration, L.time + dt);
        const auto ah = a.world.animation(L.object);
        const int clip = a.anim.clip(ah);
        const auto* data = a.world.modelData(a.world.model(L.object));
        float next[2];
        if (clip < 0 || !data || data->anims[clip].id != L.clip || !a.anim.seek(ah, L.time) ||
            !platformOffsets(*data, L.platform_bone, clip, L.time, next)) {
            logf("Firelink lift: moving object lost its source pose; lift disabled");
            L.present = L.running = false;
            return;
        }
        // 7. The rider moves with its platform, the camera's smoothed focus with it.
        if (rider >= 0) {
            const Vec3 delta(0, next[rider] - L.offset[rider], 0);
            player.carry(delta);
            followCamera(rt).translate(delta);
        }
        L.offset[0] = next[0];
        L.offset[1] = next[1];
        // 8. Sound window, emitted after the animation update (afterBossUpdate) so its queue keeps it.
        if (started || L.time > from) {
            if (L.sound_pending && L.sound_clip == L.clip && !started) {
                L.sound_to = L.time;
            } else {
                // A window still pending here means afterBossUpdate did not run after the last call. The
                // production frame order never does that (both hooks run under the same condition in one
                // frame; a transport break reloads the lift). It is emitted now, never overwritten, and
                // logged: a later updateActors in this frame would still clear the queue it went to.
                if (L.sound_pending) {
                    logf("Firelink lift: sound window of clip %lu was not flushed; emitted before clip %lu",
                         (unsigned long)L.sound_clip, (unsigned long)L.clip);
                    flushLiftSounds(rt);
                }
                L.sound_pending = true;
                L.sound_clip = L.clip;
                L.sound_from = from;
                L.sound_to = L.time;
                L.sound_from_start = started;
            }
        }
    }
    // 5./6. Collision follows the clock.
    applyCollision(L, m.world);
}

// The lift's own TAE PlaySound (129) events whose start lies in the frame's window, at their dummies.
// queueSound skips this object's animation events: the per-frame seeks would lose or repeat them.
void FirelinkModule::afterBossUpdate(GameRuntime& rt, RuntimeFrame&) { flushLiftSounds(rt); }

void FirelinkModule::flushLiftSounds(GameRuntime& rt) {
    auto& m = session(rt); auto& L = m.firelink_lift; auto& a = m.actors;
    if (!L.sound_pending) return;
    L.sound_pending = false;
    if (!a.world.valid(L.object)) return;
    const auto ah = a.world.animation(L.object);
    const auto* data = a.world.modelData(a.world.model(L.object));
    const int clip = data ? a.anim.findClip(a.anim.modelOf(ah), L.sound_clip) : -1;
    CharTransform t;
    if (clip < 0 || !a.world.getTransform(L.object, &t)) return;
    const Mat34 world = transformMatrix(t);
    const auto& anim = data->anims[clip];
    const dsf::TaeEvent* events = characterClipEvents(*data, uint32_t(clip));
    for (uint32_t k = 0; events && k < anim.event_count; ++k) {
        const auto& e = events[k];
        if (e.type != 129) continue;
        const bool inside = L.sound_from_start ? e.start >= L.sound_from && e.start <= L.sound_to
                                               : e.start > L.sound_from && e.start <= L.sound_to;
        TaeSoundCue cue;
        if (!inside || !decodeTaeSound(e.type, e.params, e.param_size < 16 ? e.param_size : 16, &cue)) continue;
        Vec3 position = t.position;
        for (uint32_t d = 0; cue.dummy >= 0 && d < data->dummy_count; ++d) {
            if (data->dummies[d].ref_id != cue.dummy) continue;
            // Dummies 100-102 sit on the root bone (identity in every clip): static model points.
            if (dummyWorldPosition(*data, d, PoseSource{&a.anim, ah, nullptr}, world, &position)) ++a.sound_dummy_resolved;
            else position = staticPoint(world, data->dummies[d].pos);
            break;
        }
        pushSound(&a, cue, position, anim.id, a.world.name(L.object), e.type);
    }
}

// m10_01: the copy in the Parish doorway shows the state its flags give (EMEVD 0's poses), with no
// collision, clock or sound.
void BurgModule::poseLiftCopy(GameRuntime& rt, bool log) {
    auto& a = session(rt).actors;
    if (!a.world.valid(a.lift)) return;
    const auto& p = persistentSession(rt).progression;
    fl::Machine pose;
    const fl::Command c = pose.restore(p.flag(fs::kFlagActivated), p.flag(fs::kFlagABottom));
    int clip;
    float duration;
    const bool shown = showRestorePose(a, a.lift, c, &clip, &duration);
    if (log || !shown)
        logf("Firelink lift copy (Parish doorway) flags 11020300/11020302=%u/%u pose=%s shown=%u",
         unsigned(p.flag(fs::kFlagActivated)), unsigned(p.flag(fs::kFlagABottom)),
         c.stop_pose ? "bind" : c.pose_end_clip == fs::kPoseS1 ? "clip12" : "clip11", unsigned(shown));
}
} // namespace ds::runtime
