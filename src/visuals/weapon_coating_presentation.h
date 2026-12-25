#pragma once
#include "weapon_coating_source_tables.h"
#include "gameplay/progression/player_effects.h"
#include "gameplay/progression/equipment_upgrade.h"
#include "engine/math3d.h"

namespace ds::visuals {
struct CoatingFrame {
    static constexpr unsigned kCapacity=weapon_fx_source::kMaxPoints;
    Vec3 points[kCapacity]{};
    uint32_t goods=0;
    unsigned count=0;
    float age=0;
};
inline CoatingFrame coatingPresentation(const gameplay::PlayerEffects::Coating& effect,const Mat34& weapon) {
    CoatingFrame frame;
    const auto* item=gameplay::coating_source::item(effect.goods);
    const auto* anchors=weapon_fx_source::anchors(gameplay::weaponBase(effect.weapon));
    if(!item || !anchors || !isFinite(effect.remaining))return frame;
    frame.goods=effect.goods;frame.age=std::fmax(0.f,item->duration-effect.remaining);
    for(unsigned i=0;i<anchors->count && i<CoatingFrame::kCapacity;++i) {
        const auto* p=anchors->points[i];
        const Vec3 point={weapon.m[0][0]*p[0]+weapon.m[0][1]*p[1]+weapon.m[0][2]*p[2]+weapon.m[0][3],
                          weapon.m[1][0]*p[0]+weapon.m[1][1]*p[1]+weapon.m[1][2]*p[2]+weapon.m[1][3],
                          weapon.m[2][0]*p[0]+weapon.m[2][1]*p[1]+weapon.m[2][2]*p[2]+weapon.m[2][3]};
        if(!isFinite(point.x)||!isFinite(point.y)||!isFinite(point.z))return {};
        frame.points[frame.count++]=point;
    }
    return frame;
}
} // namespace ds::visuals
