#include "people_source.h"
#include "equipment_combat.h"
#include "../character/player_magic.h"

namespace ds::gameplay::people {
namespace {
constexpr uint16_t kRightStrikes[]={3000,3001,3002,3300,3301,3100,4000,4001,4002,4300,4301,4100};

void addStrike(Person* p,Hand hand,uint32_t weapon,unsigned logical,uint32_t clip) {
    const bool two=logical>=4000 && logical<5000;
    if(!clip || p->motion_count==Person::kMotions)return;
    AttackModifiers modifiers;modifiers.humanity=p->source->humanity;
    float stamina=0;
    for(uint8_t hit=0;hit<2;++hit) {
        const auto a=equippedKnightAttack(weapon,clip,p->stats,two,hit,modifiers);
        if(!a.supported) {
            if(!hit)return;
            continue;
        }
        if(!hit)stamina=a.stamina;
        bool known=false;
        for(unsigned i=0;i<p->attack_count;++i)known|=p->attacks[i].id==a.attack;
        if(!known && p->attack_count<Person::kAttacks)
            p->attacks[p->attack_count++]={a.attack,a.source_physical,a.stamina_damage,a.unblockable,a.element[0],a.element[1],a.element[2],
                                           a.attribute,a.poise_damage,a.damage_level};
    }
    p->motions[p->motion_count++]={clip,uint16_t(logical),hand,stamina};
}
bool caster(uint32_t weapon) { return magic_source::catalyst(weapon)!=nullptr; }
// What a spell of its caster does where it hits, as playerSpellSpec gives the player's.
void addSpell(Person* p,uint32_t id) {
    const auto* s=id?magic_source::spell(id):nullptr;
    if(!s || !s->bullet || p->attack_count==Person::kAttacks)return;
    const float power=p->cast_power/100;
    for(unsigned i=0;i<p->attack_count;++i)if(p->attacks[i].id==s->attack)return;
    p->attacks[p->attack_count++]={s->attack,s->physical*power,s->stamina,false,s->magic*power,s->fire*power,s->lightning*power,4,s->poise,s->level};
}
}

void compute(const dsf::EncounterHuman& source,Person* p,burg_encounter::Npc* row,const dsf::EncounterRates* rates) {
    *p=Person();
    p->key=source.key;p->source=&source;
    for(unsigned i=0;i<8;++i)p->stats.values[i]=source.stats[i];
    p->stats.level=source.level;
    float weight=0;
    for(uint32_t id:source.weapons)if(const auto* w=id?supportedEquipment(id):nullptr)weight+=w->weight;
    float poise=0,recovery=1,defense[7];
    for(unsigned i=0;i<7;++i)defense[i]=p->stats.naturalDefense(i<4?0:i-3,source.humanity);
    unsigned worn=0;
    for(uint32_t id:source.armor)if(const auto* a=id?supportedArmor(id):nullptr) {
        auto& out=p->armor[worn++];
        out.id=id;
        for(unsigned i=0;i<7;++i){out.defense[i]=a->defense[i];defense[i]+=a->defense[i];}
        out.poise=a->poise;out.poise_recovery=a->recovery;
        poise+=a->poise;recovery*=1+a->recovery;
        weight+=a->weight;
    }
    const uint32_t hands[kHands]={source.weapons[0],source.weapons[1],source.weapons[2]};
    for(unsigned hand=0;hand<kHands;++hand)if(const auto* w=hands[hand]?supportedEquipment(hands[hand]):nullptr;w && w->can_guard) {
        for(unsigned i=0;i<4;++i)p->guard[hand][i]=w->guard[i];
        p->stability[hand]=w->stability;p->guard_level[hand]=w->guard_level;
    }
    for(Hand hand:{kRight,kRightSecond}) {
        if(caster(hands[hand]) && !p->caster){p->caster=hands[hand];p->caster_hand=hand;}
        for(uint16_t logical:kRightStrikes)addStrike(p,hand,hands[hand],logical,equippedMotionClip(hands[hand],logical));
    }
    const uint32_t left=hands[kLeft]?leftAttackClip(hands[kLeft],caster(hands[kRight])?0:hands[kRight]):0;
    addStrike(p,kLeft,hands[kLeft],5000,left);
    if(p->caster) {
        p->cast_power=catalystAdjust(p->caster,p->stats);
        for(uint32_t id:source.spells)addSpell(p,id);
    }
    const unsigned load=equipmentWeightClass(weight,p->stats.maxEquipLoad());
    p->roll=uint16_t(700+10*(load>=1 && load<=4?load-1:2));
    auto& f=p->profile;
    f.stats=&p->stats;f.humanity=source.humanity;f.stamina=unsigned(float(p->stats.maxStamina())*(rates?rates->stamina:1.f));
    f.regen_add=source.stamina_regen;
    f.regen_scale=load==4?combat_source::kOverloadStaminaRegen:load==3?combat_source::kHeavyStaminaRegen:1.f;
    f.shield_guard=p->guard[kLeft];f.shield_stability=p->stability[kLeft];f.shield_level=p->guard_level[kLeft];
    f.sword_guard=p->guard[kRight];f.sword_stability=p->stability[kRight];f.sword_level=p->guard_level[kRight];
    f.armor=p->armor;f.armor_count=worn;f.attacks=p->attacks;f.attack_count=p->attack_count;
    const auto* sword=supportedEquipment(hands[kRight]);
    f.sword_model=sword?sword->model:0;
    if(!row)return;
    auto& v=row->profile;
    v.hp=std::fmax(1.f,std::trunc(float(p->stats.sourceHp())*(rates?rates->health:1.f)));
    v.stamina=float(f.stamina);v.stamina_regen=combat_source::kNativeStaminaRegen+f.regen_add;
    v.guard=f.shield_guard[0];v.guard_stability=f.shield_stability;
    v.poise=poise;v.poise_recovery=recovery-1;
    for(unsigned i=0;i<7;++i)v.defense[i]=defense[i]*(rates?rates->defense[i<4?0:i-3]:1.f);
}

const Motion* motion(const Person& p,Hand hand,uint32_t request,HumanoidWeaponMode mode,uint32_t previous,bool chain) {
    if(mode==HumanoidWeaponMode::Unbound)return nullptr;
    // A strike out of a step or a roll is a state of its own (humanoid_motion.h); the port has none for them.
    if(previous==695 || (previous>=700 && previous<=733))return nullptr;
    const bool two=mode==HumanoidWeaponMode::RightTwoHand;
    if(request==kNormalLeft)return two?nullptr:p.byLogical(kLeft,5000);
    if(request>kPushRight)return nullptr;
    const unsigned base=two?4000:3000;
    if(request==kPushRight)return p.byLogical(hand,base+100);
    unsigned logical=request==kNormalRight?base:base+300;
    const Motion* last=chain?p.byClip(previous):nullptr;
    if(last && last->hand==hand && last->logical/1000==base/1000) {
        const unsigned step=last->logical-base;
        if(request==kNormalRight)logical=base+(step==0 || step==2 || step==300 || step==301?1:step==1?2:0);
        else if(two || step==300)logical=base+301;
    }
    const Motion* next=p.byLogical(hand,logical);
    return next?next:p.byLogical(hand,request==kNormalRight?base:base+300);
}
} // namespace ds::gameplay::people
