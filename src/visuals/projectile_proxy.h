#pragma once
#include "contact_shadow.h"
#include "gameplay/combat/projectiles.h"
#include "gameplay/character/soul_mass.h"
#include "engine/core/finite.h"

namespace ds::visuals {
// A bounded readable proxy, not a reproduction of the native SFX of a Bullet row.
constexpr uint32_t kProxyDiscVertices=36,kProjectileProxyVertices=2*kProxyDiscVertices+6;
constexpr uint32_t kProxyLeastVertices=kProxyDiscVertices/2+6;
// Vertices of one frame, for all the shots of the pool and the soul masses that wait: 26 have the full proxy, 48 a glow
// without its core, and with more a glow has six corners. What lies on the ground keeps a round disc.
constexpr uint32_t kProjectileVertexBudget=2048;
constexpr uint32_t kMostSoulMasses=gameplay::SoulMasses::kGroups*gameplay::magic_source::kMaxOrbs;
static_assert(kProjectileVertexBudget>=gameplay::ProjectilePool::kLying*kProxyDiscVertices+
              (kMostSoulMasses+gameplay::ProjectilePool::kCapacity-gameplay::ProjectilePool::kLying)*kProxyLeastVertices);
// The room of each of `shots` proxies, `pools` of which lie on the ground.
inline uint32_t proxyRoom(uint32_t shots,uint32_t pools) {
    const uint32_t each=shots?kProjectileVertexBudget/shots:0;
    return each>=kProxyDiscVertices || pools>=shots?each:(kProjectileVertexBudget-pools*kProxyDiscVertices)/(shots-pools);
}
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
inline void proxyVertex(SurfaceVertex& v,const Vec3& p,const uint8_t rgb[3],float alpha) {
    v.position[0]=p.x;v.position[1]=p.y;v.position[2]=p.z;
    for(unsigned i=0;i<3;++i)v.color[i]=rgb[i];
    v.color[3]=uint8_t(std::fmax(0.f,std::fmin(1.f,alpha))*255);v.uv[0]=v.uv[1]=0;
}
// A camera-facing disc, bright in the middle and clear at the rim: of twelve corners (kProxyDiscVertices), of six in less
// room, nothing without room for that.
inline uint32_t proxyGlow(SurfaceVertex* out,uint32_t room,const Vec3& center,const Vec3& right,const Vec3& up,float radius,const uint8_t rgb[3],float alpha) {
    constexpr float h=.8660254f,ring[13][2]={{1,0},{h,.5f},{.5f,h},{0,1},{-.5f,h},{-h,.5f},{-1,0},{-h,-.5f},{-.5f,-h},{0,-1},{.5f,-h},{h,-.5f},{1,0}};
    const unsigned step=room<kProxyDiscVertices?2:1;
    if(room*step<kProxyDiscVertices)return 0;
    uint32_t n=0;
    for(unsigned i=0;i<12;i+=step,n+=3) {
        proxyVertex(out[n],center,rgb,alpha);
        for(unsigned k=0;k<2;++k)proxyVertex(out[n+1+k],center+right*(ring[i+k*step][0]*radius)+up*(ring[i+k*step][1]*radius),rgb,0);
    }
    return n;
}
// A camera-facing ribbon from `tail` to `head` (6 vertices), none when it points at the camera.
inline uint32_t proxyRibbon(SurfaceVertex* out,const Vec3& tail,const Vec3& head,const Vec3& forward,float half,const uint8_t rgb[3],float back,float front) {
    Vec3 side=cross(head-tail,forward);const float len=length(side);
    if(!ds::isFinite(len) || len<1e-3f)return 0;
    side=side*(half/len);
    const Vec3 p[]={tail-side,tail+side,head+side,head-side};constexpr uint8_t indices[]={0,1,2,0,2,3};
    for(unsigned i=0;i<6;++i)proxyVertex(out[i],p[indices[i]],rgb,indices[i]<2?back:front);
    return 6;
}
inline float proxyElement(const gameplay::ProjectileSpec& spec,unsigned i) {
    if(spec.look==i+1)return 1;
    return i==1?std::fmax(spec.element[1],spec.source_fire):spec.element[i];
}
// Drawn in the world: a spell, a bomb, a blast or a chain. A plain arrow or knife keeps the HUD's line.
inline bool projectileGlows(const gameplay::ProjectilePool::Shot& shot) {
    return shot.active && !shot.luring && (shot.chained || shot.detonated || shot.spec.hit_bullet || shot.spec.interval>0 ||
           proxyElement(shot.spec,0)>0 || proxyElement(shot.spec,1)>0 || proxyElement(shot.spec,2)>0);
}
// Mists and breaths: one soft disc for each bullet of a stream, two for the cloud after a blast or for one that is a mist.
inline uint32_t mistProxy(const gameplay::ProjectilePool::Shot& shot,const Vec3& right,const Vec3& up,const uint8_t rgb[3],SurfaceVertex* out,uint32_t capacity) {
    const auto& spec=shot.spec;const bool cloud=shot.detonated;const float r=shot.radius(),life=cloud?shot.stays():spec.lifetime;
    if(!ds::isFinite(r))return 0;
    // The source effects appear over a quarter of a second and fade over the last half; a cloud is there at once.
    const float a=std::fmax(0.f,std::fmin(1.f,std::fmin(cloud?1.f:(shot.time+.05f)*4,(life-shot.time)*2)));
    if(!cloud)return proxyGlow(out,capacity,shot.position,right,up,std::fmax(.2f,r*1.25f),rgb,a*.7f);
    const uint32_t n=proxyGlow(out,capacity,shot.position,right,up,r*1.15f,rgb,a*.6f);
    return capacity<2*kProxyDiscVertices?n:n+proxyGlow(out+n,capacity-n,shot.position+Vec3(0,-r*.25f,0),right,up,r*.7f,rgb,a*.5f);
}
// The colour follows the damage of the shot: magic, fire, lightning, none; Dark Orb (Bullet 14000) and
// Black Flame (14400) are dark. The detail follows the room (proxyRoom).
inline uint32_t projectileProxy(const gameplay::ProjectilePool::Shot& shot,const Mat4& view,SurfaceVertex* out,uint32_t capacity) {
    if(shot.chained)return chainProxy(shot,out,capacity);
    if(!out || !projectileGlows(shot) || !ds::isFinite(shot.position))return 0;
    const auto& spec=shot.spec;
    const Vec3 right(view.m[0][0],view.m[0][1],view.m[0][2]),up(view.m[1][0],view.m[1][1],view.m[1][2]),forward(view.m[2][0],view.m[2][1],view.m[2][2]);
    constexpr uint8_t tints[][3]={{90,160,255},{255,120,30},{255,220,90},{150,165,180},{60,30,80}},cores[][3]={{225,240,255},{255,235,170},{255,255,235},{205,220,230},{8,0,14}};
    unsigned tint=3;float most=0;
    for(unsigned i=0;i<3;++i)if(proxyElement(spec,i)>most){most=proxyElement(spec,i);tint=i;}
    if(spec.source_bullet==14000 || spec.source_bullet==14400)tint=4;
    if((shot.spec.interval>0 && !shot.detonated) || (shot.lingering && !shot.pool()) || (spec.effect && shot.detonated)) {
        const uint8_t own[3]={uint8_t(spec.colour>>16),uint8_t(spec.colour>>8),uint8_t(spec.colour)};
        return mistProxy(shot,right,up,spec.colour?own:tints[tint],out,capacity);
    }
    const bool core=capacity>=kProjectileProxyVertices;
    const Vec3 way=shot.position-shot.previous;const float step=length(way);
    const Vec3 heading=ds::isFinite(step) && step>1e-3f?way*(1/step):shot.direction;
    if(!ds::isFinite(heading))return 0;
    const float r=shot.radius();
    if(!ds::isFinite(r) || r<0)return 0;
    if(shot.pool()) {
        // Flat on the floor under the bullet's end, whole until its last second.
        const float a=std::fmin(1.f,std::fmin(shot.time*4,shot.stays()-shot.time));
        const Vec3& n0=shot.slope;
        const Vec3 east=normalize(Vec3(n0.y,-n0.x,0)),north=cross(east,n0),ground=shot.ground+n0*.06f;
        const uint32_t n=proxyGlow(out,capacity,ground,east,north,r*1.2f,tints[tint],a*.85f);
        return core?n+proxyGlow(out+n,capacity-n,ground+n0*.02f,east,north,r*.7f,cores[tint],a*.45f):n;
    }
    if(shot.detonated) {
        // One that fills the view must not hide the fight: a hydra's volley is eight blasts of 3 m, and their light adds up.
        const Vec3 seen(dot(right,shot.position)+view.m[0][3],dot(up,shot.position)+view.m[1][3],dot(forward,shot.position)+view.m[2][3]);
        const float whole=length(seen)/std::fmax(2.5f*r,.01f),left=(spec.blast_lifetime>0?std::fmax(0.f,1-shot.time/spec.blast_lifetime):0)*std::fmin(1.f,whole*whole);
        uint32_t n=proxyGlow(out,capacity,shot.position,right,up,r*1.15f,tints[tint],left*.75f);
        // A pillar out of the ground: fire or magic that stands twice as high as it is wide.
        if(spec.placed && capacity>=n+6)n+=proxyRibbon(out+n,shot.position,shot.position+Vec3(0,r*3.2f,0),forward,r*.55f,tints[tint],left,0);
        return core?n+proxyGlow(out+n,capacity-n,shot.position,right,up,r*.55f,cores[tint],left*.8f):n;
    }
    if(capacity<kProxyLeastVertices)return 0;
    const float halo=std::fmax(.26f,std::fmin(.5f,r*1.6f)),tail=std::fmin(std::fmin(1.6f,shot.speed*.07f),shot.distance);
    uint32_t n=tail>.05f?proxyRibbon(out,shot.position-heading*tail,shot.position,forward,halo*.35f,tints[tint],0,.8f):0;
    n+=proxyGlow(out+n,capacity-n,shot.position,right,up,halo,tints[tint],.85f);
    return core?n+proxyGlow(out+n,capacity-n,shot.position,right,up,halo*.5f,cores[tint],1):n;
}
inline uint32_t waitingSoulMasses(const gameplay::SoulMasses& masses) {
    uint32_t n=0;
    for(unsigned k=0;k<gameplay::SoulMasses::kGroups;++k)
        if(const auto& g=masses.groups()[k];g.owner>=0)for(unsigned i=0;i<g.count;++i)n+=g.waiting>>i&1;
    return n;
}
// The soul masses that wait over their casters: a halo each, with a bright core where the room is enough (proxyRoom).
inline uint32_t soulMassProxy(const gameplay::SoulMasses& masses,const Mat4& view,SurfaceVertex* out,uint32_t room) {
    constexpr uint8_t halo[3]={90,160,255},core[3]={225,240,255};
    const Vec3 right(view.m[0][0],view.m[0][1],view.m[0][2]),up(view.m[1][0],view.m[1][1],view.m[1][2]);
    uint32_t n=0;
    for(unsigned k=0;k<gameplay::SoulMasses::kGroups;++k) {
        const auto& g=masses.groups()[k];
        for(unsigned i=0;g.owner>=0 && i<g.count;++i)if(g.waiting>>i&1 && ds::isFinite(g.at[i])) {
            n+=proxyGlow(out+n,room,g.at[i],right,up,.22f,halo,.85f);
            if(room>=2*kProxyDiscVertices)n+=proxyGlow(out+n,room,g.at[i],right,up,.1f,core,1);
        }
    }
    return n;
}
} // namespace ds::visuals
