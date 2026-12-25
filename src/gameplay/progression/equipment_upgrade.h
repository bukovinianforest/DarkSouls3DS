#pragma once
#include "upgrade_source_tables.h"

// Upgraded equipment ids and the upgrades an item offers (rules only: no inventory, no menu).
//   weapon id = base + infusion * 100 + level (native 0x5304A0: row = id / 100 * 100, level = id % 100);
//   armor id = base + level.
// The options and their cost follow native 0x530C20 (weapons), 0x52CAF0 (armor), 0x6DA070 / 0x52D460
// (souls = basicPrice of the target row) and 0x52B8C0 (materials = EquipMtrlSetParam row
// materialSetId + ReinforceParam materialSetId of the target).
namespace ds::gameplay {
enum class EquipmentKind : uint8_t { Weapon, Protector };
enum class UpgradeStep : uint8_t {
    None,
    Reinforce,   // +1 inside the row
    Ascend,      // +1 that opens the next five levels (+5 -> +6, +10 -> +11), or another row made from this level
    Reset        // back to the id the row was made from
};
struct UpgradeCost {
    struct Material { uint32_t goods=0; uint8_t count=0; } materials[5];
    uint8_t material_count=0;
    uint32_t souls=0;
};
struct UpgradeOption {
    uint32_t next_id=0;
    UpgradeStep step=UpgradeStep::None;
    uint8_t category=0;   // the ember the step needs, as EquipParamWeapon.baseChangeCategory (+ level / 5 inside a row); 0: none
    UpgradeCost cost;
    explicit operator bool() const {return next_id!=0;}
};
constexpr unsigned kMaxUpgradeOptions=upgrade_source::kMaxOptions;
constexpr uint32_t kResetMaterialSet=1000;   // native literal of the reset step

namespace upgrade_detail {
template<typename Row,unsigned N,typename Id>
inline const Row* find(const Row (&rows)[N],Id id) {
    unsigned lo=0,hi=N;
    while(lo<hi) {
        const unsigned mid=(lo+hi)/2;
        if(rows[mid].id==id)return &rows[mid];
        if(rows[mid].id<id)lo=mid+1; else hi=mid;
    }
    return nullptr;
}
inline void addMaterials(UpgradeCost& cost,uint32_t set) {
    const auto* m=find(upgrade_source::kMaterialSets,set);
    if(m && m->goods)cost.materials[cost.material_count++]={m->goods,m->count};
}
}
// Id arithmetic; no check that the item exists (weaponRow does that).
inline uint32_t weaponBase(uint32_t id) {return id/1000*1000;}
inline unsigned weaponInfusion(uint32_t id) {return id/100%10;}
inline unsigned weaponLevel(uint32_t id) {return id%100;}
inline uint32_t protectorBase(uint32_t id) {return id/1000*1000;}
inline unsigned protectorLevel(uint32_t id) {return id%100;}

// The source row of an id at a level that exists; nullptr for anything else.
inline const upgrade_source::WeaponRow* weaponRow(uint32_t id) {
    const auto* row=upgrade_detail::find(upgrade_source::kWeaponRows,id/100*100);
    const int level=int(weaponLevel(id));
    return row && (level==0 || level<=row->max_level)?row:nullptr;
}
inline const upgrade_source::ProtectorRow* protectorRow(uint32_t id) {
    const auto* row=upgrade_detail::find(upgrade_source::kProtectorRows,id/100*100);
    const int level=int(protectorLevel(id));
    return row && (level==0 || level<=row->max_level)?row:nullptr;
}
inline const upgrade_source::WeaponReinforce* weaponReinforce(const upgrade_source::WeaponRow& row,unsigned level) {
    return upgrade_detail::find(upgrade_source::kWeaponReinforce,row.reinforce+level);
}
inline const upgrade_source::ProtectorReinforce* protectorReinforce(const upgrade_source::ProtectorRow& row,unsigned level) {
    return upgrade_detail::find(upgrade_source::kProtectorReinforce,row.reinforce+level);
}

// Every upgrade of an id, in native order: the next level, the rows made from this level, the reset.
// Writes at most `capacity` options and returns how many the item has.
inline unsigned upgradeOptions(EquipmentKind kind,uint32_t id,UpgradeOption* out,unsigned capacity) {
    unsigned count=0;
    auto add=[&](const UpgradeOption& option) {if(count<capacity && out)out[count]=option;++count;};
    if(kind==EquipmentKind::Protector) {
        const auto* row=protectorRow(id);const int level=int(protectorLevel(id));
        if(!row || level>=row->max_level)return 0;
        const auto* next=protectorReinforce(*row,unsigned(level+1));
        UpgradeOption o;o.next_id=id+1;o.step=UpgradeStep::Reinforce;o.cost.souls=row->souls;
        if(next && row->materials>=0)upgrade_detail::addMaterials(o.cost,uint32_t(row->materials)+next->materials);
        add(o);
        return count;
    }
    const auto* row=weaponRow(id);
    if(!row)return 0;
    const unsigned level=weaponLevel(id);
    const uint32_t made_from=id-level+level/5*5;   // the level other rows are made from: +0, +5, +10, +15
    auto option=[&](const upgrade_source::WeaponRow& target,unsigned target_level,UpgradeStep step,unsigned category) {
        UpgradeOption o;o.next_id=target.id+target_level;o.step=step;o.category=uint8_t(category);o.cost.souls=target.souls;
        const auto* next=weaponReinforce(target,target_level);
        if(next && target.materials>=0)upgrade_detail::addMaterials(o.cost,uint32_t(target.materials)+next->materials);
        add(o);
    };
    if(int(level)<row->max_level) {
        const bool plain=level==0 || id!=made_from;
        option(*row,level+1,plain?UpgradeStep::Reinforce:UpgradeStep::Ascend,plain?0:level/5+row->category);
    }
    for(const auto& other:upgrade_source::kWeaponRows)
        if(other.origin==made_from && other.id!=row->id)option(other,0,UpgradeStep::Ascend,other.category);
    const uint32_t source=level<=5?row->origin:row->id+(level<=10?5:10);
    if(row->max_level>=0 && source && source!=id && !row->keep && !(row->id%1000==0 && level<=5 && source/100*100==row->id)) {
        UpgradeOption o;o.next_id=source;o.step=UpgradeStep::Reset;
        if(const auto* target=weaponRow(source))o.cost.souls=target->souls;
        upgrade_detail::addMaterials(o.cost,kResetMaterialSet);
        add(o);
    }
    return count;
}
// The +1 of an item (Reinforce or the Ascend that opens the next five levels); false at its last level.
inline bool upgradeOption(EquipmentKind kind,uint32_t id,uint32_t* next_id,UpgradeCost* cost) {
    UpgradeOption options[kMaxUpgradeOptions];
    if(!upgradeOptions(kind,id,options,kMaxUpgradeOptions) || options[0].next_id!=id+1)return false;
    if(next_id)*next_id=options[0].next_id;
    if(cost)*cost=options[0].cost;
    return true;
}
} // namespace ds::gameplay
