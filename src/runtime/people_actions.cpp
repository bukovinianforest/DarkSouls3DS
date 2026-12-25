#include "runtime/people_actions.h"
#include <cmath>
#include "engine/collision/collision_query.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/character/player_magic.h"
#include "gameplay/combat/people_source.h"
#include "gameplay/progression/effect_source_tables.h"
#include "runtime/actor_integration.h"
namespace ds::runtime {
using namespace ds::app;
using namespace ds::gameplay;
namespace {
constexpr uint32_t kChangeClips[2]={81,80};      // to the first and to the second right-hand weapon (ESD states 217, 218)
constexpr uint32_t kSwapWeapon=33;               // TAE event at which the hands swap
constexpr uint32_t kPrimaryBit=1u<<24,kSecondBit=1u<<25;   // display bits the converter gives the two weapons
bool play(Actors* A,const Actor& a,int clip) {
    AnimPlayParams p;p.loop=AnimLoop::Once;p.fade=.1f;
    const AnimHandle h=A->world.animation(a.ch);
    if(!A->anim.play(h,clip,p))return false;
    A->anim.setForcedLod(h,0);
    return true;
}
float eventTime(const CharacterData& cd,int clip,uint32_t type,float fallback) {
    const auto* events=characterClipEvents(cd,uint32_t(clip));
    for(uint32_t e=0;events && e<cd.anims[clip].event_count;++e)if(events[e].type==type)return events[e].start;
    return fallback;
}
void cast(Actors* A,Actor& a,const people::Person& person,const magic_source::Spell& spell,const Foe& foe,
          const CollisionQuery& collision,const Vec3& player) {
    if(A->player_silence>0 && spell.school!=magic_source::kMiracle && length(actorFeet(A,int(&a-A->actors))-player)<=A->player_silence) {
        logf("person cast entity=%lu spell=%lu is silenced",(unsigned long)person.key,(unsigned long)spell.id);
        return;
    }
    if(spell.kind==magic_source::kSelf || spell.kind==magic_source::kWeaponBuff) {
        const auto* e=effect_source::effect(spell.id);
        float healed=0;
        if(e && e->duration==0) {
            healed=std::fmin(a.max_health-a.health,float(e->hp)*(e->adjust?person.cast_power*.01f:1.f)+a.max_health*e->hp_rate*.01f);
            if(healed>0)a.health+=healed;
        }
        logf("person cast entity=%lu spell=%lu self heal=%.1f hp=%.1f",(unsigned long)person.key,(unsigned long)spell.id,healed,a.health);
        return;
    }
    const auto& cd=A->models[a.model].data;
    const auto* clip=magic_source::castClip(spell.motion,1);
    CharTransform t;
    // No person of the game has one of the kinds that flow for the length of a clip.
    if(!clip || spell.kind==magic_source::kFlow || spell.kind==magic_source::kReturn || !A->world.getTransform(a.ch,&t))return;
    const float yaw=2.f*std::atan2(t.rotation[1],t.rotation[3]);
    const Vec3 forward(std::sin(yaw),0,std::cos(yaw)),chest=t.position+Vec3(0,1.1f,0);
    if(spell.kind==magic_source::kOrbs) {
        const auto* orbs=magic_source::orbs(spell.id);
        const bool up=orbs && A->soul_masses.cast(int(&a-A->actors),spell.id,person.cast_power,orbs->count,t.position,yaw);
        logf("person cast entity=%lu spell=%lu soul masses=%u power=%.1f",(unsigned long)person.key,(unsigned long)spell.id,
             up?unsigned(orbs->count):0u,person.cast_power);
        return;
    }
    const bool burst=spell.kind==magic_source::kBurst;
    Vec3 origin=burst?chest:chest+forward*.4f;
    uint32_t dummy=0;
    while(dummy<cd.dummy_count && cd.dummies[dummy].ref_id!=clip->dummy)++dummy;
    const PoseSource pose{&A->anim,A->world.animation(a.ch),nullptr};
    if(dummy<cd.dummy_count && !dummyWorldPosition(cd,dummy,pose,transformMatrix(t),&origin))origin=chest+forward*.4f;
    CollisionHit wall;
    if(collision.sweepSphere(chest,std::fmax(spell.radius,.05f),origin-chest,A->projectiles.mapFilter(),&wall))origin=chest;
    const Vec3 aim=foe.feet+Vec3(0,.9f,0)-origin;
    ProjectileSpec spec=playerSpellSpec(spell,person.cast_power);
    if(spec.homing>0)spec.home=foe.id;
    const bool out=A->projectiles.spawn(A->combat,a.combat,origin,length(aim)>1e-4f?aim*(1.f/length(aim)):forward,spec);
    logf("person cast entity=%lu spell=%lu bullet=%lu power=%.1f spawned=%u origin=(%.2f %.2f %.2f)",(unsigned long)person.key,
         (unsigned long)spell.id,(unsigned long)spell.bullet,person.cast_power,unsigned(out),origin.x,origin.y,origin.z);
}
}

void holdPersonWeapon(Actors* A,Actor& a,uint8_t slot) {
    const auto* person=people::byKey(a.progression_key);
    if(!person || !person->source->weapons[0] || !person->source->weapons[1])return;
    const uint32_t now=A->world.displayMask(a.ch);
    A->world.setDisplayMask(a.ch,slot?(now&~kPrimaryBit)|kSecondBit:(now&~kSecondBit)|kPrimaryBit);
}
bool startPersonAction(Actors* A,EnemyAiRuntime& ai,uint32_t token,float lifetime) {
    Actor& a=A->actors[ai.actor];
    const auto* person=people::byKey(a.progression_key);
    if(!person)return false;
    const auto& cd=A->models[a.model].data;
    if(token==people::kChangeRight1 || token==people::kChangeRight2) {
        const uint8_t slot=token==people::kChangeRight2;
        if(slot==ai.weapon_slot || !person->source->weapons[slot]){ai.person_action.skip();return true;}
        const int clip=animationIndex(cd,kChangeClips[slot]);
        if(clip<0 || !ai.person_action.start(HumanoidAction::Kind::ChangeWeapon,kChangeClips[slot],cd.anims[clip].duration,
                                             eventTime(cd,clip,kSwapWeapon,0),lifetime,slot))return false;
        if(!play(A,a,clip)){ai.person_action.cancel();return false;}
        ai.root_prev_time=0;return true;
    }
    if(token!=people::kMagicRight || !person->caster || unsigned(person->caster_hand)!=ai.weapon_slot)return false;
    const uint8_t choice=ai.source_ai.magicSlot();
    const auto* spell=choice<people::Person::kSpells?magic_source::spell(person->source->spells[choice]):nullptr;
    const auto* motion=spell?magic_source::castClip(spell->motion,1):nullptr;
    const int clip=motion?animationIndex(cd,motion->clip):-1;
    if(clip<0 || !ai.person_action.start(HumanoidAction::Kind::Cast,motion->clip,cd.anims[clip].duration,motion->cue,lifetime,choice))return false;
    if(!play(A,a,clip)){ai.person_action.cancel();return false;}
    ai.root_prev_time=0;
    return true;
}
void updatePersonAction(Actors* A,EnemyAiRuntime& ai,const CharacterController& player,const CollisionQuery& collision,bool able,float dt) {
    auto& action=ai.person_action;
    if(!action.running())return;
    if(!able){action.cancel();return;}
    Actor& a=A->actors[ai.actor];
    const AnimHandle h=A->world.animation(a.ch);const int clip=A->anim.clip(h);
    if(!action.sample(clip>=0?A->models[a.model].data.anims[clip].id:0,A->anim.time(h),A->anim.finished(h),dt))return;
    if(action.kind()==HumanoidAction::Kind::ChangeWeapon) {
        ai.weapon_slot=action.choice();
        holdPersonWeapon(A,a,ai.weapon_slot);
        return;
    }
    const auto* person=people::byKey(a.progression_key);
    if(const auto* spell=person?magic_source::spell(person->source->spells[action.choice()]):nullptr)
        cast(A,a,*person,*spell,foeOf(A,ai.quarrel.foe,player,false),collision,player.position());
}
} // namespace ds::runtime
