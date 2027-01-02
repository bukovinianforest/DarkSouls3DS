#include "actor_integration.h"
#include "strike_feed.h"
#include "source_boss.h"
#include "gameplay/character/blend.h"
#include "gameplay/character/locomotion_source_tables.h"
#include "app/app_platform.h"
namespace ds::runtime {
using namespace ds::app;

int animationIndex(const CharacterData& c, uint32_t id) {
    for (uint32_t i = 0; i < c.anim_count; i++) if (c.anims[i].id == id) return int(i);
    return -1;
}

bool actionClip(const CharacterData& c, uint32_t id, CharacterController::ActionClip* out) {
    const int ai = animationIndex(c, id);
    if (ai < 0) return false;
    *out = CharacterController::ActionClip();
    out->clip_id = id;
    out->duration = c.anims[ai].duration;
    Vec3 total;
    if (rootMotionDelta(c, uint32_t(ai), 0, out->duration, &total) && std::fabs(total.z) > 0.05f) {
        out->count = CharacterController::ActionClip::kMaxSamples;
        for (int k = 0; k < out->count; k++) {
            Vec3 d;
            rootMotionDelta(c, uint32_t(ai), 0, out->duration * float(k) / float(out->count - 1), &d);
            out->distance[k] = d.z;
        }
    }
    return out->duration > 0;
}

bool actionPath(const CharacterData& c, uint32_t id, CharacterController::ActionClip::Path* out) {
    constexpr int kSamples = CharacterController::ActionClip::kMaxSamples;
    const int ai = animationIndex(c, id);
    Vec3 d;
    float turn = 0;
    if (ai < 0 || !rootMotionDelta(c, uint32_t(ai), 0, c.anims[ai].duration, &d, &turn) || std::fabs(turn) < 0.05f) return false;
    for (int k = 0; k < kSamples; k++) {
        rootMotionDelta(c, uint32_t(ai), 0, c.anims[ai].duration * float(k) / float(kSamples - 1), &d, &turn);
        out->left[k] = d.x;
        out->turn[k] = turn;
    }
    return true;
}

Vec3 applyMat34(const Mat34& m, const Vec3& v) {
    return Vec3(m.m[0][0] * v.x + m.m[0][1] * v.y + m.m[0][2] * v.z + m.m[0][3],
                m.m[1][0] * v.x + m.m[1][1] * v.y + m.m[1][2] * v.z + m.m[1][3],
                m.m[2][0] * v.x + m.m[2][1] * v.y + m.m[2][2] * v.z + m.m[2][3]);
}

static bool ladderClipFamily(const CharacterData& c,const uint32_t* ids,int count,CharacterController::LadderClip* out) {
    for (int m = 0; m < count; m++) {
        const int ai = animationIndex(c, ids[m]);
        if (ai < 0) return false;
        CharacterController::LadderClip& l = out[m];
        l = CharacterController::LadderClip();
        l.clip_id = ids[m];
        l.duration = c.anims[ai].duration;
        l.count = CharacterController::LadderClip::kMaxSamples;
        for (int k = 0; k < l.count; k++) {
            Vec3 d;
            float yaw = 0;
            if (!rootMotionDelta(c, uint32_t(ai), 0, l.duration * float(k) / float(l.count - 1), &d, &yaw)) return false;
            l.forward[k] = d.z;
            l.up[k] = d.y;
            l.turn[k] = yaw;
        }
    }
    return true;
}
bool ladderClips(const CharacterData& c, CharacterController::LadderClip* out) {
    const uint32_t ids[]={7010,7011,7012,7013,7014,7020,7021,7022,7023,7024};
    return ladderClipFamily(c,ids,CharacterController::kLadderMoves,out);
}
bool ladderSlideClips(const CharacterData& c, CharacterController::LadderClip* out) {
    const uint32_t ids[]={7000,7001,7005,7002};
    return ladderClipFamily(c,ids,4,out);
}

void updatePlayerPose(Actors* A, const AnimationRequest& request, const LayerRequest& layer) {
    if (A->player_model < 0 || !A->scratch_model) return;
    const CharacterData& c = playerView(A);
    const int previous_anim=A->player_anim;
    A->player_anim = animationIndex(c, request.id);
    if (A->player_anim < 0) return;
    if(A->combat_log && previous_anim!=A->player_anim && request.id>=140 && request.id<=142)
        logf("player source guard reaction clip=%lu time=%.3f normalized=%u",(unsigned long)request.id,request.time,unsigned(request.normalized));
    if(A->combat_log && previous_anim!=A->player_anim) {
        for(uint32_t id:ds::gameplay::locomotion_source::kRequiredClips)if(request.id==id) {
            logf("player locomotion pose clip=%lu time=%.6f normalized=%u",(unsigned long)id,request.time,unsigned(request.normalized));break;
        }
    }
    const auto& clip = c.anims[A->player_anim];
    A->player_time = request.normalized ? std::fmin(request.time * clip.duration,
                                                   std::fmax(0.0f, clip.duration - 0.0001f)) : request.time;
    // the guard over the upper body (its clips loop in the file: a normalized time stays inside the clip)
    const int li = layer.id && A->guard_mask ? animationIndex(c, layer.id) : -1;
    const uint32_t guard_layer=li>=0 && layer.weight>0 ? layer.id : 0;
    if(A->combat_log && guard_layer!=A->player_guard_layer)
        logf("player guard pose: clip=%lu weight=%.3f time=%.3f mask=%u",
             (unsigned long)guard_layer,layer.weight,layer.time,unsigned(A->guard_mask!=nullptr));
    A->player_guard_layer=guard_layer;
    const float ld = li >= 0 ? c.anims[li].duration : 0.0f;
    const float lt = li < 0 ? 0.0f : layer.normalized ? std::fmin(layer.time * ld, std::fmax(0.0f, ld - 0.0001f)) : layer.time;
    A->player_guard_anim=guard_layer ? li : -1;
    A->player_guard_time=lt;
    PoseFade fade{A->player_pose + c.bone_count, A->player_pose, 1};
    if (A->player_pose) {
        if (A->player_pose_shown && request.serial != A->player_pose_serial)
            std::memcpy(A->player_pose + c.bone_count, A->player_pose, c.bone_count * sizeof(LocalTq));
        const float seconds = blendSeconds(request.id);
        if (A->player_pose_shown && request.age < seconds) fade.weight = request.age / seconds;
        A->player_pose_serial = request.serial;
        A->player_pose_shown = true;
    }
    evaluatePoseLayered(c, A->player_anim, A->player_time, li, lt, layer.weight, A->guard_mask, A->scratch_model,
                        A->player_skin, A->player_pose ? &fade : nullptr);
    posePlayerWeaponRigs(A, request.id, A->player_time);
}

namespace {
// The clips a class needs before its attacks are admitted (they were required at startup while c0000
// held them): the one-handed light opener of every class weapon (its kPlayerMotions logical 3000 row;
// the Halberd opens with a108_3000 and the a38 pack holds no a38_3000), the class's own 3000 when no
// row names one, and for a23 the kick, jump attack and two-handed chain the Knight's moveset binds
// (Task 3: the a23 pack holds them now).
bool classClipsPresent(const CharacterData& c,uint8_t group,uint32_t* missing) {
    // Meshes only: shield clips stay in c0000 (the greatshields' guard clips are bound by name, not required).
    if(group==kShieldPackGroup || group==kGreatshieldPackGroup)return true;
    bool ranged=false;
    for(const auto& l:bow_source::kLaunchers) {
        const auto* e=supportedEquipment(l.id);
        if(!e || e->pack_group!=group)continue;
        ranged=true;
        for(const auto& s:l.stance)if(s.fire)for(uint32_t id:{s.draw,s.hold,s.fire,s.weak_fire,s.reload,s.empty})
            if(id && animationIndex(c,id)<0){*missing=id;return false;}
    }
    if(ranged)return true;
    const uint32_t family=uint32_t(group)*10000u;
    bool opener=false;
    for(const auto& e:combat_source::kEquipment)if(e.pack_group==group)for(const auto& m:combat_source::playerMotions(&e)) {
        if(m.logical_clip!=3000 || m.hit)continue;
        opener=true;
        if(animationIndex(c,m.clip)<0){*missing=m.clip;return false;}
    }
    if(!opener && animationIndex(c,family+3000)<0){*missing=family+3000;return false;}
    if(group==23)for(uint32_t id:{233100u,233600u,234000u,234001u,234002u,234300u,234301u,234310u})
        if(animationIndex(c,id)<0){*missing=id;return false;}
    return true;
}
void setClassMissing(Actors* A,uint8_t group,bool missing) {
    const uint8_t bit=uint8_t(1u<<(group&7));
    if(missing)A->weapon_class_missing[group>>3]|=bit;else A->weapon_class_missing[group>>3]&=uint8_t(~bit);
}
}

void logPlayerWeaponPacks(const Actors* A,const char* stage) {
    const auto& p=A->weapon_packs;const auto memory=p.memory();
    const uint8_t right=A->player_loadout?weaponPackGroup(A->player_loadout->weapon()):0;
    const uint8_t left=A->player_loadout?weaponPackGroup(A->player_loadout->shield()):0;
    const auto heap=mallinfo();
    logf("player weapon packs stage=%s right=%u ready=%u failed=%u left=%u ready=%u failed=%u packs=%lu key_bytes=%lu core_bytes=%lu view_bytes=%lu view_clips=%lu heap=%lu arena_free=%lu linear_free=%lu",
         stage,unsigned(right),unsigned(right && p.ready(right)),unsigned(right && p.failed(right)),
         unsigned(left),unsigned(left && p.ready(left)),unsigned(left && p.failed(left)),(unsigned long)memory.packs,
         (unsigned long)memory.key_bytes,(unsigned long)memory.core_bytes,(unsigned long)memory.view_bytes,
         (unsigned long)p.view().anim_count,(unsigned long)heap.uordblks,(unsigned long)heap.fordblks,(unsigned long)linearSpaceFree());
}

void checkPlayerWeaponClasses(Actors* A) {
    if(!A->player_loadout || A->player_model<0)return;
    const CharacterData& c=playerView(A);
    for(uint8_t group:{weaponPackGroup(A->player_loadout->weapon()),weaponPackGroup(A->player_loadout->shield())}) {
        // The catalyst pack holds cast clips, not a melee moveset (configurePlayerSpells checks those).
        if(!group || group==magic_source::kCatalystPackGroup || !A->weapon_packs.ready(group))continue;
        uint32_t missing=0;const bool present=classClipsPresent(c,group,&missing);
        setClassMissing(A,group,!present);
        if(!present)logf("player moveset required class animation missing group=%u clip=%lu; the class is refused",
                         unsigned(group),(unsigned long)missing);
    }
}

bool commitPlayerWeaponPacks(Actors* A,CharacterController* player) {
    if(!A->weapon_packs_active || A->player_model<0)return false;
    const CharacterData& base=A->models[A->player_model].data;
    // Clip ids of every cached view index, taken before the commit frees the old tables.
    const CharacterData& before=playerView(A);
    const uintptr_t tables=uintptr_t(before.anims);const uint32_t count=before.anim_count;
    auto idOf=[&](int index){return index>=0 && uint32_t(index)<before.anim_count?before.anims[index].id:0u;};
    const uint32_t pose=idOf(A->player_anim),sound=idOf(A->player_prev_anim);
    const uint32_t guard=idOf(A->player_guard_anim),guard_sound=idOf(A->player_guard_prev_anim);
    const uint32_t pair=A->critical.active()?idOf(A->critical.attacker_anim):0u;
    A->weapon_packs.commit(base);
    const CharacterData& after=playerView(A);
    if(uintptr_t(after.anims)==tables && after.anim_count==count)return false;
    auto resolve=[&](uint32_t id){return id?animationIndex(after,id):-1;};
    A->player_anim=resolve(pose);
    A->player_prev_anim=resolve(sound);if(A->player_prev_anim<0)A->player_prev_time=0;
    A->player_guard_anim=resolve(guard);
    A->player_guard_prev_anim=resolve(guard_sound);if(A->player_guard_prev_anim<0)A->player_guard_prev_time=0;
    // An action whose clip left the view ends here: never sample a released pack's clip.
    const uint32_t action=player?player->actionClipId():0u;
    if(action && resolve(action)<0) {
        if(A->critical.active())cancelPlayerBackstab(A,player,"weapon-pack-released");
        player->cancelAction(action);
        logf("player action ended clip=%lu reason=weapon-pack-released state=%u",(unsigned long)action,unsigned(player->state()));
    }
    if(A->critical.active()) {
        A->critical.attacker_anim=resolve(pair);
        if(A->critical.attacker_anim<0)cancelPlayerBackstab(A,player,"weapon-pack-released");
    }
    PlayerAttack& at=A->attack;
    if(at.clip && resolve(at.clip)<0) {
        A->combat.endSwing(at.swing);
        at=PlayerAttack();
    } else if(at.blade>=0)at.blade=playerWeaponBlade(after,at.weapon);  // hit volume indices move too
    checkPlayerWeaponClasses(A);
    logPlayerWeaponPacks(A,"commit");
    return true;
}

void pushSound(Actors* A, const TaeSoundCue& cue, const Vec3& pos, uint32_t clip, const char* emitter,
               uint32_t event_type) {
    if (A->sound_count >= kMaxPendingSounds) {++A->sound_queue_dropped;return;}
    if(event_type>=128 && event_type<=130)++A->sound_cues[event_type-128];
    A->sounds[A->sound_count++] = PendingSound{cue.type, cue.id, pos, clip, emitter};
}

void queueSound(Actors* A, const AnimEvent& ev) {
    TaeSoundCue cue;
    if (ev.kind != AnimEventKind::Begin || !decodeTaeSound(ev.type,ev.payload,ev.payload_size,&cue)) return;
    const CharHandle h = A->world.ofAnimation(ev.instance);
    CharTransform t;
    if (!A->world.getTransform(h, &t)) return; // gone since
    // The lift o1460 is seeked by its map clock every frame; FirelinkModule emits its cues itself
    // (afterBossUpdate) and the Parish doorway copy is silent.
    if (h == A->lift) return;
    // Visibility/LOD only affects drawing: off-screen actors may still be audible.
    // Visit-absent counterparts, however, must not emit their old demo clips.
    // This also rejects Begin records queued during load before stop() was applied.
    int actor=A->world.tag(h); // its actor, noted at its first sound; an object has none and is looked for each time
    if(actor<0)for(actor=A->actor_count-1;actor>=0;--actor)if(A->actors[actor].ch==h){A->world.setTag(h,actor);break;}
    if(actor>=0 && !A->actors[actor].visit_enabled) {
        ++A->sound_absent_suppressed;
        return;
    }
    Vec3 position=t.position;
    if(cue.dummy>=0) {
        bool resolved=false;
        if(const auto* data=A->world.modelData(A->world.model(h))) {
            const PoseSource pose{&A->anim,ev.instance,nullptr};
            for(uint32_t d=0;d<data->dummy_count;++d)if(data->dummies[d].ref_id==cue.dummy) {
                resolved=dummyWorldPosition(*data,d,pose,transformMatrix(t),&position);break;
            }
        }
        if(resolved)++A->sound_dummy_resolved;
        else ++A->sound_dummy_fallback; // legacy bundles stay audible at the original actor origin
    }
    pushSound(A,cue,position,ev.clip_id,A->world.name(h),ev.type);
}

// The picture of an attack's effect (TAE 96, 119 ...), by the same rules as its sound.
void queueStrike(Actors* A, const AnimEvent& ev) {
    const CharHandle h = A->world.ofAnimation(ev.instance);
    for(int i=0;i<A->actor_count;++i)if(A->actors[i].ch==h && !A->actors[i].visit_enabled)return;   // a boss is none of them
    A->strikes->event(h,ev,A->world,A->anim);
}

void queuePlayerSounds(Actors* A, const Vec3& pos) {
    if (A->player_model < 0 || A->player_anim < 0) return;
    const CharacterData& c = playerView(A);
    auto scan=[&](int clip,float time,int& previous,float& previous_time,const char* emitter,bool allow_loop) {
        if(clip<0){previous=-1;previous_time=0;return;}
        const dsf::CharAnim& a=c.anims[clip];
        const bool looping=allow_loop && (a.flags&dsf::kAnimLooping)!=0;
        float t=time;
        if (looping && a.duration > 0) {
            t=std::fmod(t,a.duration);if(t<0)t+=a.duration;
        }
        const bool same=clip==previous;
        const dsf::TaeEvent* events=characterClipEvents(c,uint32_t(clip));
        for(uint32_t k=0;events && k<a.event_count;++k) {
            const dsf::TaeEvent& e=events[k];TaeSoundCue cue;
            if(!decodeTaeSound(e.type,e.params,e.param_size<16?e.param_size:16,&cue))continue;
            if(taeSoundCrossed(e.start,previous_time,t,same,looping)) {
                if(cue.dummy>=0)++A->sound_dummy_fallback;
                pushSound(A,cue,pos,a.id,emitter,e.type);
            }
        }
        previous=clip;previous_time=t;
    };
    scan(A->player_anim,A->player_time,A->player_prev_anim,A->player_prev_time,"player",true);
    // Source 140 permits looping in its asset, but the ESD plays an impact once.
    // Only the bound guard hold (1) loops; a repeated impact must not emit its skipped tail.
    scan(A->player_guard_anim,A->player_guard_time,A->player_guard_prev_anim,A->player_guard_prev_time,
         "player-guard",A->player_guard_layer==1);
}

float updateActors(Actors* A, float dt, const VisParams& vp, const Config& cfg) {
    uint64_t t0 = ticks();
    A->visible = 0;
    A->focus = -1;
    memcpy(A->view_groups, vp.draw_groups, sizeof(A->view_groups));
    A->use_view_groups = vp.use_draw_groups;
    A->view_eye = vp.eye;
    A->view_frustum = vp.frustum;
    if (!A->world.initialized()) return msSince(t0);
    // A placed enemy is drawn with its placement room (MSB draw_parent) while it is quiet there. The groups do not
    // follow it, so away from its place or in a fight it is always drawn.
    for(int i=0;i<A->actor_count;++i) {
        Actor& a=A->actors[i];
        // The talk NPC that the Asylum module adds has no MSB instance.
        if(a.dormant || !a.visit_enabled || a.instance<0)continue;
        const uint32_t* room=A->models[a.model].data.instances[a.instance].draw_groups;
        // On a hand-written map an enemy placed in no room is hidden by none: there is nothing to lift. (On a roster
        // map roams also steers parking and the wall test, so there it is kept for everybody.)
        if(!map_encounter::active() && !(room[0]|room[1]|room[2]|room[3]))continue;
        const Vec3 d=actorFeet(A,i)-a.home;
        const bool roams=d.x*d.x+d.y*d.y+d.z*d.z>4.f || residencyPinned(A,i,false);
        if(roams==a.roams)continue;
        a.roams=roams;
        constexpr uint32_t kEverywhere[4]={};
        A->world.setDrawGroups(a.ch,roams?kEverywhere:room);
    }
    A->boss_health_feedback.advance(dt,A->asylum_boss_controller.hp());
    A->taurus_health_feedback.advance(dt,A->taurus_controller.hp());
    for(auto& g:A->gargoyles)g.health.advance(dt,g.controller.hp());
    for(int i=0;i<A->boss_count;++i)A->bosses[i].health.advance(dt,A->bosses[i].controller.hp());
    for (int i = 0; i < A->actor_count; i++) {
        Actor& a = A->actors[i];
        a.health_feedback.advance(dt,a.health);
        const CharacterData& cd = A->models[a.model].data;
        if(a.critical_reserved)continue;
        if (!a.aliveForGameplay()) continue;  // dead clips hold; absent visit actors stay inactive
        if (a.react > 0) {     // a hit reaction plays out, then it stands idle (no more demo cycle)
            a.react -= dt;
            const int idle = animationIndex(cd, actorAnimationId(a,cd,kTargetIdleClip));
            if (a.react <= 0 && idle >= 0) {
                a.parried_clip=0;
                AnimPlayParams p;
                p.loop = AnimLoop::Loop;
                p.fade = 0.2f;
                A->anim.play(A->world.animation(a.ch), idle, p);
            }
            continue;
        }
        if (!a.demo_cycle || a.interaction_only || a.engaged || a.event_controlled) continue;
        a.until -= dt;
        if (a.until <= 0 && cd.anim_count) {
            a.clip = (a.clip + 1) % int(cd.anim_count);
            AnimPlayParams p;
            p.loop = AnimLoop::Loop;
            p.fade = 0.25f;
            A->anim.play(A->world.animation(a.ch), a.clip, p);
            a.until = std::fmax(2.0f * cd.anims[a.clip].duration, 3.0f);
        }
    }
    A->demo.update(dt);
    A->nav_demo.update(dt);
    A->api_demo.update(dt);
    CharView view;
    view.eye = vp.eye;
    view.frustum = vp.frustum;
    view.draw_distance = vp.draw_distance;
    // projected height of 1 m at 1 m: (240 / 2) / tan(fov / 2); huge = every visible actor at LOD 0
    view.px_per_unit = cfg.anim_lod ? 120.0f / std::tan(cfg.fov * float(M_PI) / 360.0f) : 1e9f;
    view.use_draw_groups = vp.use_draw_groups;
    memcpy(view.draw_groups, vp.draw_groups, sizeof(view.draw_groups));
    A->visible = A->world.updateVisibility(view);
    float best = 1e30f;
    for (int i = 0; i < A->actor_count; i++) {
        CharHandle ch = A->actors[i].ch;
        if (A->world.onScreen(ch) && A->world.distance(ch) < best) {
            best = A->world.distance(ch);
            A->focus = i;
        }
    }
    A->anim.update(dt);
    A->doors.update();  // collision of opening doors off part-way through the clip
    A->anim.evaluate();
    // Bounded observation of real sampled poses, never forced playback or LOD.
    // At most 12 samples per actor/map; disabled with ordinary combat diagnostics.
    if(cfg.combat_log)for(int n=0;n<A->enemy_ai_count;++n) {
        auto& actor=A->actors[A->enemy_ai[n].actor];
        if(actor.locomotion_samples>=12 || !actor.aliveForGameplay() || !A->world.onScreen(actor.ch))continue;
        const auto h=A->world.animation(actor.ch);const auto& data=A->models[actor.model].data;
        const int clip=A->anim.clip(h);
        if(clip<0 || data.anims[clip].id!=actor.locomotion_clip || data.anims[clip].id%10000!=500)continue;
        actor.locomotion_sample_clock+=dt;
        if(actor.locomotion_sample_clock<.25f)continue;
        actor.locomotion_sample_clock=0;
        for(uint32_t b=0;b<data.bone_count;++b)if(!std::strcmp(data.bones[b].name,"L Calf")) {
            Mat34 pose;
            if(A->anim.boneModelTransform(h,int(b),&pose)) {
                ++actor.locomotion_samples;
                const Vec3 feet=actorFeet(A,A->enemy_ai[n].actor);
                logf("NPC locomotion pose entity=%lu model=%s clip=%lu time=%.6f duration=%.6f state=%u rendered=%u bone=%s matrix=%.7f/%.7f/%.7f/%.7f sample=%u feet=(%.5f %.5f %.5f)",
                    (unsigned long)actor.progression_key,A->models[actor.model].name,(unsigned long)data.anims[clip].id,
                    A->anim.time(h),data.anims[clip].duration,unsigned(A->anim.state(h)),unsigned(A->world.onScreen(actor.ch)),
                    data.bones[b].name,pose.m[0][0],pose.m[1][1],pose.m[2][2],pose.m[1][3],unsigned(actor.locomotion_samples),feet.x,feet.y,feet.z);
            }
            break;
        }
    }
    // Reuse the accepted upper-body evaluator and CharacterWorld external-pose interface.
    // Buffers are allocated once at actor load. No second renderer or per-frame allocations.
    for(int n=0;n<A->enemy_ai_count;++n) {
        auto& ai=A->enemy_ai[n];if(!ai.guard_skin)continue;
        auto& actor=A->actors[ai.actor];const auto h=A->world.animation(actor.ch);
        const auto& cd=A->models[actor.model].data;
        if(!actor.critical_reserved && actor.aliveForGameplay() && actor.react<=0 && ai.guard.requested() &&
           A->npc_attacks.phase(ai.actor)!=NpcAttackPhase::Attacking && A->world.onScreen(actor.ch)) {
            const int layer=animationIndex(cd,ai.equipment.ready()?ai.guard_pose_clip:combat_source::kNpcGuardClip);
            if(layer<0){A->world.setExternalSkinMatrices(actor.ch,nullptr,0);continue;}
            // Source TAE guard end can exceed HKX duration. The shared layer sampler loops;
            // clamp the held pose inside the actual clip to avoid wrapping into its startup.
            const float time=std::fmin(ai.equipment.ready()?ai.guard_pose_time:ai.guard.poseTime(),std::fmax(0.0f,cd.anims[layer].duration-0.0001f));
            evaluatePoseLayered(cd,A->anim.clip(h),A->anim.time(h),layer,
                                time,1,ai.guard_mask,A->scratch_model,ai.guard_skin);
            A->world.setExternalSkinMatrices(actor.ch,ai.guard_skin,cd.bone_count);
        } else A->world.setExternalSkinMatrices(actor.ch,nullptr,0);
    }
    // PlaySound events (TAE 128/129/130) of the MSB characters and doors are queued for the audio; the queue
    // is drained every frame so it never fills.
    AnimEvent evs[32];
    A->anim_events = 0;
    A->sound_count = 0;
    while (uint32_t n = A->anim.takeEvents(evs, 32)) {
        A->anim_events += n;
        for (uint32_t k = 0; k < n; k++) queueSound(A, evs[k]);
        if (A->strikes) for (uint32_t k = 0; k < n; k++) queueStrike(A, evs[k]);
    }
    if (A->strikes) A->strikes->update(A->world, A->anim, &A->projectiles, dt);
    return msSince(t0);
}

} // namespace ds::runtime
