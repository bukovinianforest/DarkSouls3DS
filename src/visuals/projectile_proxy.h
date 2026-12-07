#pragma once
#include "contact_shadow.h"
#include "gameplay/combat/projectiles.h"
#include "engine/core/finite.h"
#include <cstring>

namespace ds::visuals {
// A bounded readable proxy, not native SFX12540/22819 reproduction.
constexpr uint32_t kProjectileProxyVertices=24;
// A chained shot (Drake Sword shockwave) as a light streak from where its first link
// struck to its head: a ground ribbon and an upright one, fading toward the tail.
// Not native FFX 23120/23220 reproduction.
inline uint32_t chainProxy(const gameplay::ProjectilePool::Shot& shot,SurfaceVertex* out,uint32_t capacity) {
    if(!out || capacity<12 || !shot.active || !shot.chained || !shot.link || !ds::isFinite(shot.position) || !ds::isFinite(shot.trail))return 0;
    const Vec3 along(shot.position.x-shot.trail.x,0,shot.position.z-shot.trail.z);
    const float span=length(along);
    if(!ds::isFinite(span) || span<.05f)return 0;
    const Vec3 side=Vec3(-along.z,0,along.x)*(.25f/span),up(0,.35f,0),lift(0,.04f,0);
    const Vec3 tail=shot.trail+lift,head=shot.position+lift;
    const Vec3 p[]={tail-side,tail+side,head+side,head-side,tail,tail+up,head+up,head};
    constexpr uint8_t indices[]={0,1,2,0,2,3,4,5,6,4,6,7};
    for(uint32_t i=0;i<12;++i) {
        auto& v=out[i];const uint8_t k=indices[i];const Vec3 point=p[k];
        const bool front=k==2 || k==3 || k==6 || k==7;
        v.position[0]=point.x;v.position[1]=point.y;v.position[2]=point.z;
        v.color[0]=255;v.color[1]=228;v.color[2]=160;v.color[3]=front?230:20;v.uv[0]=v.uv[1]=0;
    }
    return 12;
}
inline uint32_t projectileProxy(const gameplay::ProjectilePool::Shot& shot,SurfaceVertex* out,uint32_t capacity) {
    if(shot.chained)return chainProxy(shot,out,capacity);
    if(!out || capacity<kProjectileProxyVertices || !shot.active || !shot.spec.hit_bullet ||
       !std::isfinite(shot.position.x) || !std::isfinite(shot.position.y) || !std::isfinite(shot.position.z))return 0;
    const float r=shot.detonated?shot.radius():shot.spec.radius*.5f;
    if(!std::isfinite(r) || r<=0)return 0;
    const Vec3 p[]={shot.position+Vec3(0,r,0),shot.position+Vec3(r,0,0),shot.position+Vec3(0,0,r),
                    shot.position+Vec3(-r,0,0),shot.position+Vec3(0,0,-r),shot.position+Vec3(0,-r,0)};
    constexpr uint8_t indices[]={0,1,2,0,2,3,0,3,4,0,4,1,5,2,1,5,3,2,5,4,3,5,1,4};
    const float alpha=shot.detonated?std::fmax(0.f,1-shot.time/shot.spec.blast_lifetime)*.65f:1;
    for(uint32_t i=0;i<kProjectileProxyVertices;++i) {
        auto& v=out[i];const Vec3 point=p[indices[i]];
        v.position[0]=point.x;v.position[1]=point.y;v.position[2]=point.z;
        v.color[0]=shot.detonated?255:185;v.color[1]=shot.detonated?155:95;v.color[2]=shot.detonated?32:35;
        v.color[3]=uint8_t(alpha*255);v.uv[0]=v.uv[1]=0;
    }
    return kProjectileProxyVertices;
}
} // namespace ds::visuals
