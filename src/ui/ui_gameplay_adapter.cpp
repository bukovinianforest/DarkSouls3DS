#include "ui_gameplay_adapter.h"
#include "gameplay/character/bomb_source_tables.h"
#include "gameplay/progression/player_source_tables.h"
#include "gameplay/character/bow_source_tables.h"
#include "gameplay/combat/equipment_source_tables.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/progression/bonfire_source_tables.h"
#include "engine/core/finite.h"

#include <cmath>
#include <cstring>
#include <cstdio>

namespace ds::ui {

static_assert(int(gameplay::CharacterState::Idle) == int(PlayerActivity::Idle), "CharacterState order");
static_assert(int(gameplay::CharacterState::Moving) == int(PlayerActivity::Moving), "CharacterState order");
static_assert(int(gameplay::CharacterState::Running) == int(PlayerActivity::Running), "CharacterState order");
static_assert(int(gameplay::CharacterState::Rolling) == int(PlayerActivity::Rolling), "CharacterState order");
static_assert(int(gameplay::CharacterState::Staggered) == int(PlayerActivity::Staggered), "CharacterState order");
static_assert(int(gameplay::CharacterState::Dead) == int(PlayerActivity::Dead), "CharacterState order");
static_assert(int(gameplay::CharacterState::Jumping) == int(PlayerActivity::Jumping), "CharacterState order");
static_assert(int(gameplay::CharacterState::Acting) == int(PlayerActivity::Acting), "CharacterState order");
static_assert(int(gameplay::CharacterState::Climbing) == int(PlayerActivity::Climbing), "CharacterState order");

namespace {

void copy(char* dst, size_t cap, const char* src) {
    size_t i = 0;
    if (src)
        for (; i + 1 < cap && src[i]; ++i) dst[i] = src[i];
    dst[i] = 0;
}

// Shown values round up so a living player never reads 0.
Meter meter(float value, float max) {
    Meter m;
    if (!std::isfinite(value) || !std::isfinite(max) || max <= 0.0f) return m;
    m.supported = true;
    m.max = int32_t(std::ceil(max));
    const float v = value < 0.0f ? 0.0f : (value > max ? max : value);
    m.value = int32_t(std::ceil(v - 1e-3f));
    return m;
}

}  // namespace

void inventoryFromProgression(const gameplay::ProgressionState& state, InventorySnapshot* out) {
    const gameplay::ProgressionState::Snapshot s = state.snapshot();
    out->count = 0;
    const uint32_t n = s.goods_count < gameplay::ProgressionState::kMaxGoods ? s.goods_count : gameplay::ProgressionState::kMaxGoods;
    for (uint32_t i = 0; i < n && out->count < InventorySnapshot::kMaxEntries; ++i) {
        if (!s.goods[i] || !s.quantities[i]) continue;
        const uint32_t key = s.goods[i];
        const ItemSpace space = key >> 28 == 1 ? ItemSpace::Weapon : key >> 28 == 2 ? ItemSpace::Armor :
                                key >> 28 == 3 ? ItemSpace::Ring : ItemSpace::Goods;
        out->entries[out->count++] = {{space, key & 0x0FFFFFFFu}, s.quantities[i]};
    }
}

PlayerStatusSnapshot playerStatus(const PlayerVitals& v) {
    PlayerStatusSnapshot s;
    s.hp = meter(v.health, v.health_max);
    s.stamina = meter(v.stamina, v.stamina_max);
    const int state = int(v.state);
    s.activity = state >= 0 && state < int(PlayerActivity::Unknown) ? PlayerActivity(state) : PlayerActivity::Unknown;
    if(v.state==gameplay::CharacterState::Acting) {
        using namespace gameplay::bow_source;
        if(v.action_clip==kDraw)s.action=PlayerAction::BowDraw;
        else if(v.action_clip==kHold)s.action=PlayerAction::BowHold;
        else if(v.action_clip==kFire || v.action_clip==kWeakFire)s.action=PlayerAction::BowFire;
        else if(v.action_clip==kEmpty)s.action=PlayerAction::BowEmpty;
        else if(v.action_clip==7700)s.action=PlayerAction::BonfireEnter;
        else if(v.action_clip==7701)s.action=PlayerAction::BonfireRest;
        else if(v.action_clip==7702)s.action=PlayerAction::BonfireExit;
    }
    s.guarding = v.guarding;
    s.locked_on = v.locked_on;
    copy(s.context_hint, sizeof(s.context_hint), v.context_hint);
    copy(s.location, sizeof(s.location), v.location);
    s.souls = {int32_t(v.souls), int32_t(gameplay::ProgressionState::kMaxSouls), true};
    s.humanity = {int32_t(v.humanity), int32_t(gameplay::ProgressionState::kMaxHumanity), true};
    s.form_supported=v.form_supported;s.human=v.form_supported && v.human;
    return s;
}

LevelUpSnapshot levelUpPreview(const gameplay::LevelUpService& service,const gameplay::ProgressionState& state,
                               bool two_hand,float current_health) {
    LevelUpSnapshot d{};if(!service.active())return d;
    d.active=true;d.souls=state.souls();d.cost=service.cost();d.affordable=d.cost<=d.souls;
    const auto& a=service.base();const auto& b=service.preview();
    d.level=a.level;d.next_level=b.level;
    for(unsigned i=0;i<8;++i){d.base[i]=a.values[i];d.pending[i]=b.values[i];}
    // Only this local copy receives pending attributes. Use the same loadout
    // calculations as runtime refresh/reload, including rings, ammo and stance.
    gameplay::ProgressionState next=state;auto snapshot=state.snapshot();snapshot.stats=b;
    if(!next.restore(snapshot))return {};
    const float hp=gameplay::equippedMaxHealth(state),next_hp=gameplay::equippedMaxHealth(next);
    // Source HP units in this menu; the HUD uses the existing normalized HP.
    // Round presentation up, as meter() does, without changing gameplay maxima.
    d.hp=unsigned(std::ceil(hp/gameplay::kNpcPhysicalScale-.001f));
    d.next_hp=unsigned(std::ceil(next_hp/gameplay::kNpcPhysicalScale-.001f));
    d.stamina=unsigned(std::ceil(gameplay::equippedMaxStamina(state)-.001f));
    d.next_stamina=unsigned(std::ceil(gameplay::equippedMaxStamina(next)-.001f));
    d.load=gameplay::equippedMaxLoad(state);d.next_load=gameplay::equippedMaxLoad(next);
    d.roll=gameplay::equippedWeightClass(state);d.next_roll=gameplay::equippedWeightClass(next);
    const auto attack=[&](const gameplay::ProgressionState& loadout) {
        if(loadout.weapon()==gameplay::bow_source::kWeapon)
            return gameplay::equippedKnightArrow(loadout.weapon(),loadout.ammo(),loadout.stats()).source_physical;
        const auto clip=gameplay::equippedKnightAttackClip(loadout.weapon(),false,0,false,two_hand);
        return gameplay::equippedKnightAttack(loadout.weapon(),clip,loadout.stats(),two_hand).source_physical;
    };
    d.attack=attack(state);d.next_attack=attack(next);
    const float live=std::isfinite(current_health) && current_health>=0 ? std::fmin(current_health,hp) : hp;
    // The real level-up adds the maximum delta to a living player (not a heal).
    const float projected=live>0?std::fmax(0.f,std::fmin(next_hp,live+next_hp-hp)):0;
    gameplay::CombatSettings defense,next_defense;
    gameplay::applyKnightArmor(state,&defense,live/hp);
    gameplay::applyKnightArmor(next,&next_defense,projected/next_hp);
    d.defense=defense.source_defense[0];d.next_defense=next_defense.source_defense[0];
    return d;
}

DialogueSnapshot bonfireDialogue(const gameplay::BonfireMenu& menu,const gameplay::ProgressionState& state) {
    using namespace gameplay;
    DialogueSnapshot d;
    if(!menu.active())return d;
    d.active=true;copy(d.speaker,sizeof(d.speaker),"Bonfire");
    if(menu.stage()==BonfireMenu::Stage::Actions) {
        std::snprintf(d.text,sizeof(d.text),"%s  |  Humanity: %lu\nBonfire level: %u  |  Estus refill: %u\nChoose an action. B: Leave",
            state.human()?"Human":"Hollow",(unsigned long)state.humanity(),unsigned(state.bonfireLevel(menu.bonfire())),
            unsigned(state.bonfireLevel(menu.bonfire())*bonfire_source::kChargesPerLevel));
        d.choice_count=3;d.selected_choice=2;
        copy(d.choices[2],sizeof(d.choices[2]),"Level Up");
        copy(d.choices[0],sizeof(d.choices[0]),bonfire_source::text(15000270));
        copy(d.choices[1],sizeof(d.choices[1]),bonfire_source::text(15000170));
    } else if(menu.stage()==BonfireMenu::Stage::Confirm) {
        std::snprintf(d.text,sizeof(d.text),"%s\nCost: %u Humanity | Available: %lu",
            bonfire_source::text(menu.action()==BonfireMenu::Action::ReverseHollowing?10010732:10010741),
            unsigned(bonfire_source::kHumanityCost),(unsigned long)state.humanity());
        d.choice_count=2;copy(d.choices[0],sizeof(d.choices[0]),"Yes");copy(d.choices[1],sizeof(d.choices[1]),"No");
        d.selected_choice=1; // spending always needs an explicit affirmative choice
    } else if(menu.stage()==BonfireMenu::Stage::Performing) {
        d.cancelable=false;copy(d.text,sizeof(d.text),menu.action()==BonfireMenu::Action::Kindle?
            "Kindling flame...":"Reversing hollowing...");
    } else if(menu.stage()==BonfireMenu::Stage::Entering) {
        d.cancelable=false;copy(d.text,sizeof(d.text),"Resting at bonfire...");
    } else if(menu.stage()==BonfireMenu::Stage::Leveling) {
        d.active=false;
    } else if(menu.stage()==BonfireMenu::Stage::Leaving) {
        d.cancelable=false;copy(d.text,sizeof(d.text),"Leaving bonfire...");
    } else {
        const uint32_t message=BonfireController::messageFor(menu.result());
        const char* text=message?bonfire_source::text(message):
            menu.result()==BonfireMenu::Result::Reversed?"Humanity restored":
            menu.result()==BonfireMenu::Result::Kindled?"Bonfire kindled":"Cannot perform this action";
        copy(d.text,sizeof(d.text),text);
    }
    return d;
}

EquipmentSnapshot currentGameEquipment(const char* right_hand_model) {
    EquipmentSnapshot e;
    EquipSlotState& right = e.slots[int(EquipSlot::RightHand1)];
    right.supported = true;
    if (right_hand_model && right_hand_model[0]) {
        copy(right.label, sizeof(right.label), right_hand_model);
        const size_t n = std::strlen(right.label);
        copy(right.label + n, sizeof(right.label) - n, " (model)");
        // "WP_A_0204" -> 204 (the original skin finds the icon by model: EquipParamWeapon.equipModelId)
        if (std::strncmp(right_hand_model, "WP_A_", 5) == 0) {
            unsigned v = 0;
            int digits = 0;
            for (const char* p = right_hand_model + 5; *p >= '0' && *p <= '9' && digits < 5; ++p, ++digits)
                v = v * 10 + unsigned(*p - '0');
            if (digits == 4 && right_hand_model[9] == 0 && v > 0) right.weapon_model = uint16_t(v);
        }
    }
    e.quick_supported = false;
    return e;
}

EquipmentSnapshot equipmentFromProgression(const gameplay::ProgressionState& state) {
    EquipmentSnapshot e;
    static_assert(kEquipSlotCount==10,"loadout slot contract");
    const float weight=gameplay::equippedWeight(state),maximum=gameplay::equippedMaxLoad(state);
    std::snprintf(e.load_summary,sizeof(e.load_summary),"%.1f/%.1f %.0f%% %s",weight,maximum,
        weight/maximum*100.f,loadClassName(gameplay::equippedWeightClass(state)));
    e.active_right=uint8_t(state.activeHand(false));e.active_left=uint8_t(state.activeHand(true));
    for(unsigned i=0;i<10;++i) {
        auto& slot=e.slots[i];slot.supported=true;
        // Left hands: shields and the weapons the left hand may hold (ProgressionState::equip agrees).
        slot.allowed_kind=i<2?uint8_t(kEquipWeapon):i<4?uint8_t(kEquipShield|kEquipLeftWeapon):equipKindOfSlot(EquipSlot(i));
        const uint32_t id=state.equipped(gameplay::EquipmentSlot(i));
        if(id)slot.item={i<4?ItemSpace::Weapon:i<8?ItemSpace::Armor:ItemSpace::Ring,id};
    }
    e.ranged=state.weapon()==gameplay::bow_source::kWeapon;
    if(e.ranged) {
        e.ammo={ItemSpace::Weapon,state.ammo()};
        e.ammo_quantity=state.quantity(gameplay::ItemKind::Weapon,state.ammo());
        const auto* w=gameplay::combat_source::equipment(state.weapon());
        e.under_stats=w && (unsigned(state.stats().get(gameplay::Attribute::Strength))*3/2<w->required_strength ||
                           state.stats().get(gameplay::Attribute::Dexterity)<w->required_dexterity);
        const auto attack=gameplay::equippedKnightArrow(state.weapon(),state.ammo(),state.stats());
        if(attack.supported)e.ranged_attack=int32_t(std::ceil(attack.source_physical));
    }
    e.quick_supported=true;
    static_assert(kQuickSlotCount==gameplay::ProgressionState::kQuickSlots,"UI/progression slot contract");
    e.quick_capacity=kQuickSlotCount;
    e.active_quick=uint8_t(state.activeQuickSlot());
    for(unsigned q=0;q<e.quick_capacity;++q)if(state.quickItem(q))e.quick[q]=goods(state.quickItem(q));
    equipmentDetails(&e,state);
    return e;
}

void equipmentDetails(EquipmentSnapshot* e,const gameplay::ProgressionState& state,const gameplay::ProgressionState* preview,bool two_hand,float current_health,int focused_slot) {
    using namespace gameplay;
    const auto& next=preview?*preview:state;
    const auto healthFraction=[&](const ProgressionState& loadout){
        if(!std::isfinite(current_health) || current_health<0.0f)return 1.0f;
        const float maximum=equippedMaxHealth(loadout);
        return maximum>0.0f?std::fmin(current_health,maximum)/maximum:0.0f;
    };
    CombatSettings a,b;
    applyKnightArmor(state,&a,healthFraction(state));
    applyKnightArmor(next,&b,healthFraction(next));
    // Keep comparisons in the existing three-row panel. Armor/ring descriptions must
    // not overwrite projected values. The candidate is a copy, never a live equip.
    if(focused_slot>=4 && focused_slot<10) {
        std::snprintf(e->details[1],sizeof(e->details[1]),
            "P %.0f>%.0f M %.0f>%.0f F %.0f>%.0f L %.0f>%.0f",
            a.source_defense[0],b.source_defense[0],a.source_defense[4],b.source_defense[4],
            a.source_defense[5],b.source_defense[5],a.source_defense[6],b.source_defense[6]);
        if(focused_slot<8) {
            std::snprintf(e->details[0],sizeof(e->details[0]),
                "Load %.1f>%.1f/%.1f Poise %.0f>%.0f",
                equippedWeight(state),equippedWeight(next),equippedMaxLoad(next),a.poise_max,b.poise_max);
            std::snprintf(e->details[2],sizeof(e->details[2]),
                "Strike %.0f>%.0f Slash %.0f>%.0f Thrust %.0f>%.0f",
                a.source_defense[1],b.source_defense[1],a.source_defense[2],b.source_defense[2],
                a.source_defense[3],b.source_defense[3]);
        } else {
            std::snprintf(e->details[0],sizeof(e->details[0]),
                "HP %.0f>%.0f SP %.0f>%.0f MaxLoad %.0f>%.0f",
                equippedMaxHealth(state),equippedMaxHealth(next),equippedMaxStamina(state),
                equippedMaxStamina(next),equippedMaxLoad(state),equippedMaxLoad(next));
            const auto* blue=loadout_source::ring(147);
            const auto wearsBlue=[](const ProgressionState& p){
                return p.equipped(EquipmentSlot::Ring1)==147 || p.equipped(EquipmentSlot::Ring2)==147;
            };
            if(state.equipped(EquipmentSlot(focused_slot))==126 ||
               next.equipped(EquipmentSlot(focused_slot))==126) {
                const auto protects=[](const ProgressionState& p){
                    return p.equipped(EquipmentSlot::Ring1)==126 || p.equipped(EquipmentSlot::Ring2)==126;
                };
                std::snprintf(e->details[2],sizeof(e->details[2]),
                    "Death protection %s>%s; breaks",protects(state)?"ON":"OFF",protects(next)?"ON":"OFF");
            } else if(blue && (wearsBlue(state)||wearsBlue(next))) {
                const auto status=[&](const ProgressionState& p){
                    if(!wearsBlue(p))return "--";
                    if(!std::isfinite(current_health)||current_health<0.0f)return "?";
                    return healthFraction(p)*100.f<=blue->condition?"ON":"OFF";
                };
                std::snprintf(e->details[2],sizeof(e->details[2]),
                    "Blue HP<=%.0f%% %s>%s Wt %.1f>%.1f",blue->condition,status(state),status(next),
                    equippedWeight(state),equippedWeight(next));
            } else {
                std::snprintf(e->details[2],sizeof(e->details[2]),
                    "Weight %.1f>%.1f Poise %.0f>%.0f",equippedWeight(state),equippedWeight(next),a.poise_max,b.poise_max);
            }
        }
        return;
    }
    const auto ar=[&](const ProgressionState& x){
        if(x.weapon()==bow_source::kWeapon)return equippedKnightArrow(x.weapon(),x.ammo(),x.stats()).source_physical;
        return equippedKnightAttack(x.weapon(),equippedKnightAttackClip(x.weapon(),false,0,false,two_hand),x.stats(),two_hand).source_physical;
    };
    std::snprintf(e->details[0],sizeof(e->details[0]),"Load %.1f>%.1f / %.1f %s>%s",equippedWeight(state),equippedWeight(next),equippedMaxLoad(next),loadClassName(equippedWeightClass(state)),loadClassName(equippedWeightClass(next)));
    std::snprintf(e->details[1],sizeof(e->details[1]),"AR %.0f>%.0f  DEF %.0f>%.0f  Poise %.0f>%.0f",ar(state),ar(next),a.source_defense[0],b.source_defense[0],a.poise_max,b.poise_max);
    const auto* weapon=supportedEquipment(next.weapon());
    const bool two=next.weapon()==bow_source::kWeapon || (two_hand && supportedMelee(weapon));
    const unsigned strength=two?unsigned(next.stats().get(Attribute::Strength)*moveset_source::kTwoHandStrength):next.stats().get(Attribute::Strength);
    const bool under=weapon && (strength<weapon->required_strength || next.stats().get(Attribute::Dexterity)<weapon->required_dexterity);
    std::snprintf(e->details[2],sizeof(e->details[2]),"HP %.1f>%.1f  Req STR %u DEX %u%s",equippedMaxHealth(state),equippedMaxHealth(next),weapon?weapon->required_strength:0,weapon?weapon->required_dexterity:0,under?" !":"");
}

void setBossBar(HudState* hud, bool visible, const char* name, float hp, float hp_max) {
    hud->boss_visible = visible && std::isfinite(hp) && std::isfinite(hp_max) && hp_max > 0.0f;
    if (!hud->boss_visible) return;
    copy(hud->boss_name, sizeof(hud->boss_name), name);
    hud->boss_hp_max = int32_t(std::ceil(hp_max));
    hud->boss_hp = int32_t(std::ceil((hp < 0 ? 0 : (hp > hp_max ? hp_max : hp)) - 1e-3f));
}
void setSecondBossBar(HudState* hud, bool visible, const char* name, float hp, float hp_max) {
    hud->boss2_visible = visible && ds::isFinite(hp) && ds::isFinite(hp_max) && hp_max > 0.0f;
    if (!hud->boss2_visible) return;
    copy(hud->boss2_name, sizeof(hud->boss2_name), name);
    hud->boss2_hp_max = int32_t(std::ceil(hp_max));
    hud->boss2_hp = int32_t(std::ceil((hp < 0 ? 0 : (hp > hp_max ? hp_max : hp)) - 1e-3f));
}

}  // namespace ds::ui
