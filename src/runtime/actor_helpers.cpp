#include "actor_integration.h"
#include "app/app_platform.h"
namespace ds::runtime {
using namespace ds::app;

void logBurgActorMemory(const Actors& actors,const char* stage) {
    bool burg=false,firelink=false,oscar=false,asylum_return=false;
    for(int i=0;i<actors.actor_count;++i) {
        burg|=burg_encounter::byKey(actors.actors[i].progression_key)!=nullptr;
        firelink|=firelink_encounter::byKey(actors.actors[i].progression_key)!=nullptr;
        oscar|=sourceHumanoid(actors.actors[i].progression_key);
        asylum_return|=asylum_return_source::byKey(actors.actors[i].progression_key)!=nullptr;
    }
    if(!burg && !firelink && !oscar && !asylum_return)return;
    const char* map=burg?"Burg":firelink?"Firelink":asylum_return?"Asylum-return":"Asylum-Oscar";
    uint32_t data=0,gpu=0;for(int i=0;i<actors.model_count;++i){data+=actors.models[i].data.size;gpu+=actors.models[i].gpu.gpu_bytes;}
    logf("%s resource stage=%s models=%d actors=%d data=%lu gpu=%lu lua=%lu heap=%lu linear_free=%lu vram_free=%lu lua_gc_threshold=%lu",
        map,stage,actors.model_count,actors.actor_count,(unsigned long)data,(unsigned long)gpu,
        (unsigned long)actors.original_ai.memoryBytes(),(unsigned long)mallinfo().uordblks,
        (unsigned long)linearSpaceFree(),(unsigned long)vramSpaceFree(),(unsigned long)actors.original_ai.collectionThresholdBytes());
    const auto animation=actors.anim.memory();
    logf("%s AI roster storage stage=%s bytes=%lu capacity=%d",map,stage,
         (unsigned long)actors.original_ai.actorStorageBytes(),burg?kMaxEnemyAi+1:24);
    logf("%s ownership stage=%s actors_fixed=%lu char_registry=%lu anim_registry=%lu anim_events=%lu skeleton=%lu boundaries=%lu poses=%lu scratch=%lu anim_models=%lu anim_instances=%lu",
        map,stage,(unsigned long)sizeof(Actors),(unsigned long)actors.world.memoryBytes(),
        (unsigned long)animation.registry_bytes,(unsigned long)animation.event_bytes,(unsigned long)animation.skeleton_bytes,
        (unsigned long)animation.boundary_bytes,(unsigned long)animation.pose_bytes,(unsigned long)animation.scratch_bytes,
        (unsigned long)animation.models,(unsigned long)animation.instances);
}

float asylumHollowHp(uint32_t entity_id) {
    if(const auto* v=sourceNpcVariant(entity_id))return v->hp;
    if (const auto* profile = asylum_source::firstVisitHollow(entity_id)) return profile->hp;
    switch (entity_id) {
        case 1810201: case 1810202: case 1810203: case 1810204: return 53.0f;
        default: return 100.0f;
    }
}

HollowAiSettings asylumHollowAiSettings(uint32_t entity_id) {
    HollowAiSettings settings; // reaction / loss policy remains a documented gameplay approximation
    settings.seed=entity_id;
    if(const auto* v=sourceNpcVariant(entity_id)) {
        if(v->goal==250000 || v->goal==254000 || v->goal==254001 || v->goal==254002)settings.melee=HollowMeleePolicy::Sword;
        else if(v->goal==250004)settings.melee=HollowMeleePolicy::Passive;
        else if(v->goal==250001)settings.melee=HollowMeleePolicy::Torch;
        else if(v->goal==255001)settings.melee=HollowMeleePolicy::Heavy;
        settings.animation_offset=v->offset;
        settings.detection_range=v->eye;settings.field_of_view_degrees=v->fov;
        if(v->goal==255002 || v->goal==255006 || v->goal==254002) {
            // Source projectile families use their recorded eye distance and
            // vertical cone, including the Burg firebomb roofs.
            settings.vertical_range=v->eye;
        }
        if(v->goal==255002 || v->goal==255006) {
            settings.ranged=true;
            // Source tower crossbowmen must perceive the walkway below. The
            // source vertical eye cone is checked in updateHollowAi as well.
            settings.attack_range=settings.approach_range=v->eye;
        }
    }
    if (const auto* profile = asylum_source::firstVisitHollow(entity_id)) {
        settings.detection_range = profile->eye_distance;
        settings.field_of_view_degrees = profile->fov;
        if (profile->npc == 250021) {
            settings.ranged=true;
            settings.attack_range=profile->eye_distance;settings.approach_range=profile->eye_distance;
            settings.vertical_range=8; // existing port vertical sight policy, not native GetDist
        }
    }
    return settings;
}

bool arrowWindow(const CharacterData& c,int anim,float* time,int* dummy) {
    if(anim<0 || uint32_t(anim)>=c.anim_count)return false;
    const auto* behavior=findAttack(c,300);
    if(!behavior||behavior->ref_type!=dsf::kAttackRefBullet||behavior->ref_id!=25000)return false;
    const auto& a=c.anims[anim];const dsf::TaeEvent* events=characterClipEvents(c,uint32_t(anim));
    for(uint32_t i=0;events && i<a.event_count;++i) {
        const auto& e=events[i];if(e.type!=2||e.param_size<12)continue;
        int32_t ref,judge;memcpy(&ref,e.params,4);memcpy(&judge,e.params+8,4);
        if(judge!=300)continue;
        for(uint32_t d=0;d<c.dummy_count;++d)if(c.dummies[d].ref_id==ref){*time=e.start;*dummy=int(d);return true;}
    }
    return false;
}

uint32_t actorAnimationId(const Actor& actor,const CharacterData& data,uint32_t base) {
    if(sourceHumanoid(actor.progression_key) && base==kTargetDeathClip)return 6065;
    const auto* v=sourceNpcVariant(actor.progression_key);
    const uint32_t offset=actor.variant_offset!=~0u?actor.variant_offset:v?v->offset:0;
    if(offset && animationIndex(data,offset+base)>=0)return offset+base;
    return base;
}

bool syncNpcVariant(Actors* actors,EnemyAiRuntime& ai) {
    const auto* mode=ai.variant_action.mode();
    if(!mode || ai.actor<0 || ai.actor>=actors->actor_count)return false;
    auto& actor=actors->actors[ai.actor];const auto& data=actors->models[actor.model].data;
    const uint32_t mask=(data.instances[actor.instance].reserved&~255u)|mode->draw_mask;
    if(!actors->world.setDisplayMask(actor.ch,mask))return false;
    actor.variant_offset=mode->animation_offset;actor.ranged=mode->ranged;
    actor.blade=mode->ranged?-1:npcBlade(data,mask);
    ai.use_tae_attack_driver=!mode->ranged && actor.can_attack;
    ai.controller.setSourceAnimationFamily(mode->animation_offset,mode->ranged);
    return true;
}

uint32_t actorIdleAnimationId(const Actor& actor,const CharacterData& data,bool resting) {
    const auto* source=sourceNpcVariant(actor.progression_key);
    if(resting && source && source->idle_clip && animationIndex(data,source->idle_clip)>=0)
        return source->idle_clip;
    return actorAnimationId(actor,data,kTargetIdleClip);
}

const char* hitResultName(HitResult r) {
    switch (r) {
        case HitResult::Ignored: return "dodged";
        case HitResult::Blocked: return "blocked";
        case HitResult::GuardBroken: return "guard broken";
        case HitResult::Staggered: return "hit";
        case HitResult::Damaged: return "poise-hit";
        case HitResult::Killed: return "killed";
    }
    return "?";
}

int npcBlade(const CharacterData& c, uint32_t mask) {
    for (uint32_t k = 0; k < c.hit_volume_count; k++) {
        const uint32_t f = c.hit_volumes[k].flags;
        if (f == 0 || mask == 0 || (f <= 32 && ((mask >> (f - 1)) & 1u))) return int(k);
    }
    return -1;
}

int enemyAiForActor(const Actors* a, int actor) {
    for (int i = 0; i < a->enemy_ai_count; i++)
        if (a->enemy_ai[i].actor == actor) return i;
    return -1;
}

const char* targetName(const Actors* A, int target) {
    if(target==kHellkiteLockId)return "Hellkite Drake";
    if(target==kTaurusLockId)return "Taurus Demon";
    if(gargoyleOfLock(target)>=0)return "Bell Gargoyle";
    if (target == kAsylumBossLockId) return "Asylum Demon";
    return target >= 0 && target < A->actor_count ? A->world.name(A->actors[target].ch) : "?";
}

void observePlayerCombat(Actors* actors,uint32_t source_mask) {
    // Actual target events are delivered once to each independent source adapter.
    // Perception in the FSM still rejects unseen events; Lua owns its own odds/action.
    for(int i=0;i<actors->enemy_ai_count;++i) {
        auto& ai=actors->enemy_ai[i];
        if(ai.actor>=0 && actors->actors[ai.actor].aliveForGameplay())ai.combat_events_pending|=source_mask;
    }
    actors->asylum_boss_controller.observePlayerCombat(source_mask);
    actors->taurus_controller.observePlayerCombat(source_mask);
    for(auto& g:actors->gargoyles)g.controller.observePlayerCombat(source_mask);
}

} // namespace ds::runtime
