#include "gameplay/character/magic_source_tables.h"
#include "ui_gameplay_adapter.h"
#include "../gameplay/progression/item_catalog.h"
#include "gameplay/character/bomb_source_tables.h"
#include "gameplay/progression/player_source_tables.h"
#include "gameplay/character/bow_source_tables.h"
#include "gameplay/combat/equipment_source_tables.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/progression/bonfire_source_tables.h"
#include "engine/core/finite.h"

#include <algorithm>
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
    static_assert(gameplay::ProgressionState::kMaxGoods <= InventorySnapshot::kMaxEntries, "every owned item is listed");
    out->count = 0;
    const uint32_t n = s.goods_count < gameplay::ProgressionState::kMaxGoods ? s.goods_count : gameplay::ProgressionState::kMaxGoods;
    for (uint32_t i = 0; i < n && out->count < InventorySnapshot::kMaxEntries; ++i) {
        if (!s.goods[i] || !s.quantities[i]) continue;
        out->entries[out->count++] = {itemOfKey(s.goods[i]), s.quantities[i]};
    }
}

PlayerStatusSnapshot playerStatus(const PlayerVitals& v) {
    PlayerStatusSnapshot s;
    // The game's HP numbers, which the gauge's length is measured in too: the runtime keeps 100 for a level 5 Warrior's 659.
    s.hp = meter(v.health / gameplay::kNpcPhysicalScale, std::ceil(v.health_max / gameplay::kNpcPhysicalScale - .01f));
    s.stamina = meter(v.stamina, v.stamina_max);
    const int state = int(v.state);
    s.activity = state >= 0 && state < int(PlayerActivity::Unknown) ? PlayerActivity(state) : PlayerActivity::Unknown;
    if(v.state==gameplay::CharacterState::Acting) {
        for(const auto& launcher:gameplay::bow_source::kLaunchers)for(const auto& stance:launcher.stance) {
            if(!stance.fire || !v.action_clip)continue;
            if(v.action_clip==stance.draw)s.action=PlayerAction::BowDraw;
            else if(v.action_clip==stance.hold)s.action=PlayerAction::BowHold;
            else if(v.action_clip==stance.fire || v.action_clip==stance.weak_fire)s.action=PlayerAction::BowFire;
            else if(v.action_clip==stance.reload)s.action=PlayerAction::BowReload;
            else if(v.action_clip==stance.empty)s.action=PlayerAction::BowEmpty;
        }
        if(v.action_clip==7700)s.action=PlayerAction::BonfireEnter;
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
    // Source HP units, as in playerStatus().
    // Round presentation up, as meter() does, without changing gameplay maxima.
    d.hp=unsigned(std::ceil(hp/gameplay::kNpcPhysicalScale-.001f));
    d.next_hp=unsigned(std::ceil(next_hp/gameplay::kNpcPhysicalScale-.001f));
    d.stamina=unsigned(std::ceil(gameplay::equippedMaxStamina(state)-.001f));
    d.next_stamina=unsigned(std::ceil(gameplay::equippedMaxStamina(next)-.001f));
    d.load=gameplay::equippedMaxLoad(state);d.next_load=gameplay::equippedMaxLoad(next);
    d.roll=gameplay::equippedWeightClass(state);d.next_roll=gameplay::equippedWeightClass(next);
    const auto attack=[&](const gameplay::ProgressionState& loadout) {
        const auto modifiers=gameplay::attackModifiers(loadout,1,loadout.weapon());
        if(const auto* launcher=gameplay::rangedWeapon(loadout.weapon()))
            return gameplay::equippedKnightArrow(loadout.weapon(),loadout.ammo(),loadout.stats(),modifiers,launcher->bow || two_hand).total();
        const auto clip=gameplay::equippedKnightAttackClip(loadout.weapon(),false,0,false,two_hand);
        return gameplay::equippedKnightAttack(loadout.weapon(),clip,loadout.stats(),two_hand,0,modifiers).total();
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

ServiceSnapshot serviceWindow(const char* title,unsigned cursor,unsigned total) {
    ServiceSnapshot s;
    s.active=true;copy(s.title,sizeof(s.title),title);
    constexpr unsigned rows=ServiceSnapshot::kRows;
    if(cursor>=total)cursor=total?total-1:0;
    const unsigned last=total>rows?total-rows:0,first=cursor>rows/2?std::min(cursor-rows/2,last):0;
    s.total=uint16_t(total);s.first=uint16_t(first);
    s.rows=uint8_t(std::min(rows,total-first));s.cursor=uint8_t(cursor-first);
    return s;
}
namespace {
ItemRef itemOf(uint32_t key) {
    constexpr ItemSpace spaces[]={ItemSpace::Goods,ItemSpace::Weapon,ItemSpace::Armor,ItemSpace::Ring};
    return key>>28<4?ItemRef{spaces[key>>28],key&0x0FFFFFFFu}:ItemRef();
}
// What an improvement changes: the attack, a shield's stability, the defence of armour.
int improveEffect(char* out,size_t size,uint32_t from,uint32_t to) {
    using namespace gameplay;
    const uint32_t id=from&0x0FFFFFFFu,next=to&0x0FFFFFFFu;
    if(from>>28==2) {
        const auto* a=supportedArmor(id);const float before=a?a->defense[0]:0;
        const auto* b=supportedArmor(next);
        return std::snprintf(out,size,"Defense %.1f > %.1f",before,b?b->defense[0]:0);
    }
    const auto attack=[](const combat_source::Equipment& e){return e.physical+e.element[0]+e.element[1]+e.element[2];};
    const auto* a=supportedEquipment(id);if(!a)return 0;
    const float before=a->left?a->stability:attack(*a);const bool shield=a->left;
    const auto* b=supportedEquipment(next);if(!b)return 0;
    return std::snprintf(out,size,"%s %.0f > %.0f",shield?"Stability":"Attack",before,shield?b->stability:attack(*b));
}
// "Durability 143/200" and the state when it costs something.
int durabilityLine(char* out,size_t size,const gameplay::ProgressionState& state,uint32_t key) {
    using namespace gameplay;
    const auto kind=ItemKind((key>>28)-1);const uint32_t id=key&0x0FFFFFFFu;
    const unsigned most=durability::max(kind==ItemKind::Weapon?durability::Kind::Weapon:durability::Kind::Armour,id);
    if(!most)return 0;
    const auto now=state.wearState(kind,id);
    return std::snprintf(out,size,"Durability %u/%u%s",unsigned(state.wear(kind,id).points),most,
                         now==durability::State::Broken?" (broken)":now==durability::State::Worn?" (at risk)":"");
}
const char* improveProblem(gameplay::ImproveMenu::Result r) {
    using Result=gameplay::ImproveMenu::Result;
    return r==Result::Souls?"Not enough souls":r==Result::Materials?"Not enough material":r==Result::Capacity?"Inventory full":
        r==Result::Improved?"Done":"";
}
// The names and numbers of what a step costs, and how much of each is held.
int improveCost(char* out,size_t size,const gameplay::UpgradeCost& cost,const gameplay::ProgressionState& state) {
    int n=std::snprintf(out,size,"Souls %lu",(unsigned long)cost.souls);
    for(unsigned i=0;i<cost.material_count && n>0 && size_t(n)<size;++i) {
        char name[56];
        if(!gameplay::item_catalog::name(cost.materials[i].goods,name,sizeof(name)))std::snprintf(name,sizeof(name),"Material %lu",(unsigned long)cost.materials[i].goods);
        n+=std::snprintf(out+n,size-size_t(n),"   %s %u/%lu",name,unsigned(cost.materials[i].count),(unsigned long)state.quantity(cost.materials[i].goods));
    }
    return n;
}
}  // namespace

ServiceSnapshot improveService(const gameplay::ImproveMenu& menu,const gameplay::ProgressionState& state) {
    using namespace gameplay;
    if(!menu.active())return {};
    const auto list=menu.list();
    const unsigned total=menu.rows(state,0,nullptr,0);
    const bool repair=list==ImproveList::Repair;
    ServiceSnapshot s=serviceWindow(list==ImproveList::Weapons?"Reinforce Weapon":list==ImproveList::Armor?"Reinforce Armor":
                                    repair?"Repair Equipment":"Modify Equipment",
                                    menu.cursor(),total);
    std::snprintf(s.status,sizeof(s.status),"Souls %lu",(unsigned long)state.souls());
    copy(s.empty,sizeof(s.empty),repair?"Nothing needs repair":"Nothing to improve");
    copy(s.pick,sizeof(s.pick),repair?"Repair":list==ImproveList::Modify?"Modify":"Reinforce");
    ImproveRow rows[ServiceSnapshot::kRows];
    menu.rows(state,s.first,rows,s.rows);
    for(unsigned r=0;r<s.rows;++r) {
        const auto& from=rows[r];auto& row=s.row[r];
        row.item=itemOf(from.key);
        row.dim=(repair?ImproveMenu::canRepair(state,from):state.canImprove(from.key,from.option.next_id))!=ImproveMenu::Result::Ready;
        if(repair) {
            std::snprintf(row.value,sizeof(row.value),"%lu",(unsigned long)from.option.cost.souls);
            if(r!=s.cursor)continue;
            const char* problem=improveProblem(menu.result());
            const int n=durabilityLine(s.detail,sizeof(s.detail),state,from.key);
            if(n>0 && size_t(n)<sizeof(s.detail))std::snprintf(s.detail+n,sizeof(s.detail)-size_t(n),"\nSouls %lu\n%s",
                (unsigned long)from.option.cost.souls,problem);
            continue;
        }
        const unsigned path=from.option.next_id/100%10,level=from.option.next_id%100;
        if(from.option.step==UpgradeStep::Reset)copy(row.value,sizeof(row.value),"Undo");
        else if(path!=from.id()/100%10)std::snprintf(row.value,sizeof(row.value),"%s",item_catalog::kPaths[path]);
        else std::snprintf(row.value,sizeof(row.value),"+%u",level);
        if(r!=s.cursor)continue;
        int n=improveEffect(s.detail,sizeof(s.detail),from.key,from.nextKey());
        if(n>0 && size_t(n)<sizeof(s.detail))s.detail[n++]='\n';else n=0;
        const int cost=improveCost(s.detail+n,sizeof(s.detail)-size_t(n),from.option.cost,state);
        const char* problem=improveProblem(menu.result());
        if(cost>0 && problem[0] && size_t(n+cost)<sizeof(s.detail))std::snprintf(s.detail+n+cost,sizeof(s.detail)-size_t(n+cost),"\n%s",problem);
    }
    return s;
}

DialogueSnapshot improveDialogue(const gameplay::ImproveMenu& menu,const gameplay::ProgressionState& state) {
    DialogueSnapshot d;
    gameplay::ImproveRow row;
    if(!menu.active() || !menu.asking() || !menu.selected(state,&row))return d;
    d.active=true;
    const bool repair=menu.list()==gameplay::ImproveList::Repair;
    copy(d.speaker,sizeof(d.speaker),repair?"Repair":menu.list()==gameplay::ImproveList::Modify?"Modify":"Reinforce");
    char from[56],to[56],cost[160];
    gameplay::item_catalog::name(row.key,from,sizeof(from));gameplay::item_catalog::name(row.nextKey(),to,sizeof(to));
    improveCost(cost,sizeof(cost),row.option.cost,state);
    if(repair)std::snprintf(d.text,sizeof(d.text),"Repair %s?\n%s",from,cost);
    else std::snprintf(d.text,sizeof(d.text),"%s > %s\n%s",from,to,cost);
    d.choice_count=2;copy(d.choices[0],sizeof(d.choices[0]),"Yes");copy(d.choices[1],sizeof(d.choices[1]),"No");
    return d;
}

ServiceSnapshot bonfireService(const gameplay::BonfireMenu& menu,const gameplay::ProgressionState& state) {
    using namespace gameplay;
    if(menu.stage()==BonfireMenu::Stage::Actions) {
        BonfireMenu::Entry list[BonfireMenu::kMaxEntries];
        const unsigned total=BonfireMenu::entries(state,list,menu.bonfire());
        ServiceSnapshot s=serviceWindow("Bonfire",menu.cursor(),total);
        for(unsigned r=0;r<s.rows;++r) {
            const auto entry=list[s.first+r];
            copy(s.row[r].text,sizeof(s.row[r].text),
                entry==BonfireMenu::Entry::LevelUp?"Level Up":entry==BonfireMenu::Entry::ReinforceWeapon?"Reinforce Weapon":
                entry==BonfireMenu::Entry::ReinforceArmor?"Reinforce Armor":entry==BonfireMenu::Entry::Repair?"Repair Equipment":entry==BonfireMenu::Entry::AttuneMagic?"Attune Magic":
                entry==BonfireMenu::Entry::Warp?"Warp":entry==BonfireMenu::Entry::OfferSouls?"Offer Lord Souls":
                entry==BonfireMenu::Entry::Kindle?bonfire_source::text(15000170):
                entry==BonfireMenu::Entry::ReverseHollowing?bonfire_source::text(15000270):"Leave");
        }
        std::snprintf(s.status,sizeof(s.status),"%s   Humanity %lu",state.human()?"Human":"Hollow",(unsigned long)state.humanity());
        const unsigned level=state.bonfireLevel(menu.bonfire());
        std::snprintf(s.detail,sizeof(s.detail),"Bonfire level: %u\nEstus refill: %u",level,level*bonfire_source::kChargesPerLevel);
        return s;
    }
    if(menu.stage()==BonfireMenu::Stage::Improving)return improveService(menu.improving(),state);
    if(menu.stage()==BonfireMenu::Stage::Places) {
        const warp_source::Place* list[warp_source::kPlaceCount];
        ServiceSnapshot s=serviceWindow("Warp",menu.cursor(),menu.places(state,list));
        copy(s.empty,sizeof(s.empty),"No bonfires to warp to");copy(s.pick,sizeof(s.pick),"Warp");
        for(unsigned r=0;r<s.rows;++r)copy(s.row[r].text,sizeof(s.row[r].text),list[s.first+r]->name);
        return s;
    }
    if(menu.stage()!=BonfireMenu::Stage::Attuning)return {};
    uint32_t spells[ProgressionState::kMaxKnownSpells];
    const unsigned total=state.knownSpells(spells,ProgressionState::kMaxKnownSpells);
    const unsigned used=state.usedSpellSlots(),slots=state.attunementSlots();
    ServiceSnapshot s=serviceWindow("Attune Magic",menu.cursor(),total);
    std::snprintf(s.status,sizeof(s.status),"Slots %u/%u",used,slots);
    copy(s.empty,sizeof(s.empty),"No spells");
    copy(s.pick,sizeof(s.pick),"Attune");
    for(unsigned r=0;r<s.rows;++r) {
        const auto* spell=magic_source::spell(spells[s.first+r]);
        auto& row=s.row[r];
        row.item=goods(spell->id);
        for(unsigned i=0;i<state.spellCount();++i)row.marked|=state.spell(i)==spell->id;
        const bool learned=state.stats().get(Attribute::Intelligence)>=spell->intelligence && state.stats().get(Attribute::Faith)>=spell->faith;
        row.dim=!row.marked && (!learned || used+spell->slots>slots);
        copy(row.value,sizeof(row.value),row.marked?"Attuned":"");
        if(r!=s.cursor)continue;
        if(row.marked)copy(s.pick,sizeof(s.pick),"Remove");
        const auto result=menu.attuneResult();
        std::snprintf(s.detail,sizeof(s.detail),"Uses %u   Slots %u   Intelligence %u   Faith %u\n%s",unsigned(state.spellMaximum(spell->id)),unsigned(spell->slots),
            unsigned(spell->intelligence),unsigned(spell->faith),
            result==ProgressionState::AttuneResult::Stats || !learned?"Not enough Intelligence or Faith":
            result==ProgressionState::AttuneResult::Slots?"Not enough attunement slots":"");
    }
    return s;
}

DialogueSnapshot bonfireDialogue(const gameplay::BonfireMenu& menu,const gameplay::ProgressionState& state) {
    using namespace gameplay;
    if(menu.stage()==BonfireMenu::Stage::Improving)return improveDialogue(menu.improving(),state);
    DialogueSnapshot d;
    if(!menu.active() || menu.stage()==BonfireMenu::Stage::Actions || menu.stage()==BonfireMenu::Stage::Attuning ||
       menu.stage()==BonfireMenu::Stage::Places)return d; // bonfireService
    d.active=true;copy(d.speaker,sizeof(d.speaker),"Bonfire");
    if(menu.stage()==BonfireMenu::Stage::Confirm) {
        std::snprintf(d.text,sizeof(d.text),"%s\nCost: %u Humanity | Available: %lu",
            bonfire_source::text(menu.action()==BonfireMenu::Action::ReverseHollowing?10010732:10010741),
            unsigned(bonfire_source::kHumanityCost),(unsigned long)state.humanity());
        d.choice_count=2;copy(d.choices[0],sizeof(d.choices[0]),"Yes");copy(d.choices[1],sizeof(d.choices[1]),"No");
        d.selected_choice=1; // spending always needs an explicit affirmative choice
    } else if(menu.stage()==BonfireMenu::Stage::PlaceConfirm) {
        const auto* to=warp_source::place(menu.target());
        std::snprintf(d.text,sizeof(d.text),"Warp to %s?",to?to->name:"the bonfire");
        d.choice_count=2;copy(d.choices[0],sizeof(d.choices[0]),"Yes");copy(d.choices[1],sizeof(d.choices[1]),"No");
    } else if(menu.stage()==BonfireMenu::Stage::Warping || menu.stage()==BonfireMenu::Stage::Offering) {
        d.active=false;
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
        const char* text=menu.soulless()?"You have no Lord Soul to offer.":menu.cutOff()?"This bonfire is cut off. No warping from here.":message?bonfire_source::text(message):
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
    // A crossbow is rated as fired with one hand.
    const auto held=gameplay::heldLauncher(state);
    e.ranged=held.launcher!=nullptr;
    if(e.ranged) {
        e.ammo={ItemSpace::Weapon,state.ammo()};
        e.ammo_quantity=state.quantity(gameplay::ItemKind::Weapon,state.ammo());
        const auto* w=gameplay::supportedEquipment(held.item);
        e.ranged_two_hands=held.launcher->bow;
        e.crossbow_right=!held.left && !held.launcher->bow;
        e.crossbow_left=!e.ranged_two_hands && gameplay::rangedWeapon(state.shield())!=nullptr;
        e.under_stats=w && !gameplay::meetsRequirements(*w,state.stats(),e.ranged_two_hands);
        const auto attack=gameplay::equippedKnightArrow(held.item,state.ammo(),state.stats(),
                                                        gameplay::attackModifiers(state,1,held.item),e.ranged_two_hands);
        if(attack.supported)e.ranged_attack=int32_t(std::ceil(attack.total()));
    }
    e.quick_supported=true;
    static_assert(kQuickSlotCount==gameplay::ProgressionState::kQuickSlots,"UI/progression slot contract");
    e.quick_capacity=kQuickSlotCount;
    e.active_quick=uint8_t(state.activeQuickSlot());
    for(unsigned q=0;q<e.quick_capacity;++q)if(state.quickItem(q))e.quick[q]=goods(state.quickItem(q));
    if(state.spellCount()) {
        e.spell=goods(state.selectedSpell());e.spell_uses=state.selectedSpellUses();e.spell_count=uint8_t(state.spellCount());
        e.spell_max=state.spellMaximum(state.selectedSpell());
    }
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
            const auto* worn=loadout_source::ring(next.equipped(EquipmentSlot(focused_slot)));
            const float blue=loadout_source::kEffects[loadout_source::ring(147)->worn].condition;
            const auto wearsBlue=[](const ProgressionState& p){
                return p.equipped(EquipmentSlot::Ring1)==147 || p.equipped(EquipmentSlot::Ring2)==147;
            };
            // Ring of Sacrifice and its rare kind (ProgressionState::resolveDeath).
            const auto sacrifice=[](uint32_t ring){return ring==126 || ring==127;};
            if(sacrifice(state.equipped(EquipmentSlot(focused_slot))) || sacrifice(next.equipped(EquipmentSlot(focused_slot)))) {
                const auto protects=[&](const ProgressionState& p){
                    return sacrifice(p.equipped(EquipmentSlot::Ring1)) || sacrifice(p.equipped(EquipmentSlot::Ring2));
                };
                std::snprintf(e->details[2],sizeof(e->details[2]),
                    "Death protection %s>%s; breaks",protects(state)?"ON":"OFF",protects(next)?"ON":"OFF");
            } else if(worn && !worn->supported) {
                std::snprintf(e->details[2],sizeof(e->details[2]),"No effect yet. Weight %.1f>%.1f",
                    equippedWeight(state),equippedWeight(next));
            } else if(wearsBlue(state)||wearsBlue(next)) {
                const auto status=[&](const ProgressionState& p){
                    if(!wearsBlue(p))return "--";
                    if(!std::isfinite(current_health)||current_health<0.0f)return "?";
                    return healthFraction(p)*100.f<=blue?"ON":"OFF";
                };
                std::snprintf(e->details[2],sizeof(e->details[2]),
                    "Blue HP<=%.0f%% %s>%s Wt %.1f>%.1f",blue,status(state),status(next),
                    equippedWeight(state),equippedWeight(next));
            } else {
                std::snprintf(e->details[2],sizeof(e->details[2]),
                    "Weight %.1f>%.1f Poise %.0f>%.0f",equippedWeight(state),equippedWeight(next),a.poise_max,b.poise_max);
            }
        }
        return;
    }
    const auto ar=[&](const ProgressionState& x){
        const auto modifiers=attackModifiers(x,healthFraction(x),x.weapon());
        if(const auto* l=rangedWeapon(x.weapon()))return equippedKnightArrow(x.weapon(),x.ammo(),x.stats(),modifiers,l->bow || two_hand).total();
        return equippedKnightAttack(x.weapon(),equippedKnightAttackClip(x.weapon(),false,0,false,two_hand),x.stats(),two_hand,0,modifiers).total();
    };
    std::snprintf(e->details[0],sizeof(e->details[0]),"Load %.1f>%.1f / %.1f %s>%s",equippedWeight(state),equippedWeight(next),equippedMaxLoad(next),loadClassName(equippedWeightClass(state)),loadClassName(equippedWeightClass(next)));
    std::snprintf(e->details[1],sizeof(e->details[1]),"AR %.0f>%.0f  DEF %.0f>%.0f  Poise %.0f>%.0f",ar(state),ar(next),a.source_defense[0],b.source_defense[0],a.poise_max,b.poise_max);
    const auto* weapon=supportedEquipment(next.weapon());
    const bool two=heldBow(next.weapon()) || (two_hand && twoHandStance(weapon));
    const bool under=weapon && !meetsRequirements(*weapon,next.stats(),two);
    char mental[24]="";
    if(weapon && (weapon->required_intelligence || weapon->required_faith))
        std::snprintf(mental,sizeof(mental)," INT %u FTH %u",weapon->required_intelligence,weapon->required_faith);
    std::snprintf(e->details[2],sizeof(e->details[2]),"HP %.1f>%.1f  Req STR %u DEX %u%s%s",equippedMaxHealth(state),equippedMaxHealth(next),weapon?weapon->required_strength:0,weapon?weapon->required_dexterity:0,mental,under?" !":"");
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
