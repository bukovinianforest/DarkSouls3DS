// The contact shadow written the plain way: collect the triangles around the feet, then test every ray against every
// one of them. visuals/contact_shadow.cpp does the same work in one pass over the broad phase; both must give the
// same bytes (test_contact_shadow.cpp).
#pragma once
#include "engine/collision/collision_geometry.h"
#include "visuals/contact_shadow.h"
#include <cmath>

namespace ds::visuals::plain {
struct Receiver { Vec3 p[3]; };
inline Receiver receiver(const CollisionData& mesh,uint32_t triangle) {
    Receiver r;for(int k=0;k<3;++k)r.p[k]=vec3(mesh.vertices+3*mesh.triangles[triangle].v[k]);return r;
}
inline float crossXZ(const Vec3& a,const Vec3& b){return a.x*b.z-a.z*b.x;}
inline bool floorInterval(const Receiver& r,const Vec3& from,const Vec3& delta,ContactShadowInterval* out) {
    const float area=crossXZ(r.p[1]-r.p[0],r.p[2]-r.p[0]);
    if(std::fabs(area)<1e-8f)return false;
    const float sign=area>0 ? 1.f : -1.f;float lo=0,hi=1;
    for(int k=0;k<3;++k) {
        const Vec3 edge=r.p[(k+1)%3]-r.p[k];
        const float at=crossXZ(edge,from-r.p[k])*sign,change=crossXZ(edge,delta)*sign;
        if(std::fabs(change)<1e-10f){if(at<0)return false;continue;}
        const float t=-at/change;
        if(change>0)lo=std::fmax(lo,t);else hi=std::fmin(hi,t);
        if(lo>hi)return false;
    }
    *out={lo,hi};return true;
}
inline ContactShadowInfo buildContactShadow(const ShadowCaster& caster,const Vec3& eye,const CollisionQuery& q,
                                            const CollisionData& mesh,SurfaceVertex* out) {
    constexpr float kDistance=18;
    ContactShadowInfo result;const float distance=length(caster.feet-eye);
    if(distance>=kDistance)return result;
    GroundHit center;++result.queries;
    if(!q.groundQuery(caster.feet,.15f,1.5f,0,&center) || center.normal.y<.65f)return result;
    result.grounded=true;result.ground=center.point;
    const float height=std::fmax(0,caster.feet.y-center.point.y);
    result.alpha=.52f*(1-height/1.5f)*std::fmax(0,std::fmin(1,(kDistance-distance)/5));
    if(result.alpha<=0)return result;
    struct Filter { const CollisionData* mesh;Vec3 point,normal; } context{&mesh,center.point,center.normal};
    CollisionFilter all;all.user=&context;
    all.accept=[](uint32_t triangle,void* user) {
        const auto& at=*static_cast<const Filter*>(user);const auto r=receiver(*at.mesh,triangle);
        float lo=1e30f,hi=-1e30f;
        for(const Vec3& p:r.p){const float h=dot(p-at.point,at.normal);lo=std::fmin(lo,h);hi=std::fmax(hi,h);}
        return ((at.mesh->triangles[triangle].flags&1) && lo>-.015f && hi<.015f) || (lo<=.04f && hi>=.04f);
    };
    static OverlapContact nearby[kContactShadowReceivers];static bool floor[kContactShadowReceivers];
    ++result.queries;
    const uint32_t count=q.overlapSphere(center.point,caster.radius/center.normal.y+.05f,all,nearby,kContactShadowReceivers,&result.receiver_triangles);
    if(result.receiver_triangles>kContactShadowReceivers){result.receiver_overflow=true;return result;}
    for(uint32_t i=0;i<count;++i) {
        const auto r=receiver(mesh,nearby[i].surface.triangle);
        floor[i]=(mesh.triangles[nearby[i].surface.triangle].flags&1) &&
                 std::fabs(dot(normalize(cross(r.p[1]-r.p[0],r.p[2]-r.p[0])),center.normal))>.98f;
        for(const Vec3& p:r.p)floor[i]&=std::fabs(dot(p-center.point,center.normal))<.015f;
    }
    Vec3 ring[kContactShadowSectors];float radii[kContactShadowSectors];
    auto planePoint=[&](const Vec3& direction,float radius) {
        Vec3 p=center.point+direction*radius;
        p.y=center.point.y-(center.normal.x*(p.x-center.point.x)+center.normal.z*(p.z-center.point.z))/center.normal.y;
        return p;
    };
    for(uint32_t j=0;j<kContactShadowSectors;++j) {
        const float angle=float(j)*6.28318530718f/kContactShadowSectors;
        const Vec3 direction(std::cos(angle),0,std::sin(angle)),delta=planePoint(direction,caster.radius)-center.point;
        const Vec3 from=center.point+center.normal*.04f;
        ContactShadowInterval intervals[kContactShadowReceivers];uint32_t n=0;float wall=1;
        for(uint32_t i=0;i<count;++i) {
            const auto r=receiver(mesh,nearby[i].surface.triangle);
            if(floor[i]) {
                ContactShadowInterval interval;
                if(!floorInterval(r,center.point,delta,&interval))continue;
                uint32_t at=n++;
                for(;at && intervals[at-1].lo>interval.lo;--at)intervals[at]=intervals[at-1];
                intervals[at]=interval;
            } else {
                float t;
                if(geom::segmentTriangle(from,from+delta,r.p[0],r.p[1],r.p[2],&t))wall=std::fmin(wall,std::fmax(0,t-.025f/caster.radius));
            }
        }
        float reach=0;
        for(uint32_t i=0;i<n && intervals[i].lo<=reach+.0001f/caster.radius;++i)reach=std::fmax(reach,intervals[i].hi);
        if(reach<1)reach=std::fmax(0,reach-.001f/caster.radius);
        radii[j]=caster.radius*std::fmin(reach,wall);ring[j]=planePoint(direction,radii[j]);
        if(radii[j]<caster.radius-.001f)++result.clipped_rays;
    }
    auto vertex=[&](const Vec3& p,float a) {
        out[result.vertices++]={{p.x,p.y+.018f,p.z},{0,0,0,uint8_t(std::fmax(0,std::fmin(255,a*255)))},{0,0}};
    };
    for(uint32_t j=0;j<kContactShadowSectors;++j) {
        const uint32_t next=(j+1)%kContactShadowSectors;
        if(radii[j]<.025f || radii[next]<.025f){++result.rejected_sectors;continue;}
        const Vec3 a=(center.point+ring[j])*.5f,b=(center.point+ring[next])*.5f;
        const float aa=result.alpha*(1-.35f*radii[j]/caster.radius),ab=result.alpha*(1-.35f*radii[next]/caster.radius);
        const float ea=result.alpha*(1-radii[j]/caster.radius),eb=result.alpha*(1-radii[next]/caster.radius);
        vertex(center.point,result.alpha);vertex(a,aa);vertex(b,ab);
        vertex(a,aa);vertex(ring[j],ea);vertex(ring[next],eb);
        vertex(a,aa);vertex(ring[next],eb);vertex(b,ab);
    }
    return result;
}
} // namespace ds::visuals::plain
