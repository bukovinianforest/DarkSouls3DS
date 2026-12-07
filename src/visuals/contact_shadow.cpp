#include "contact_shadow.h"
#include "engine/collision/collision_geometry.h"
#include <algorithm>
#include <cmath>

namespace ds::visuals {
namespace {
// Appearance/tessellation policy of the port; not original DSR shadow-map parameters.
constexpr float kDistance=18,kOpacity=.52f,kLift=.018f;
bool finite(const Vec3& p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
uint8_t alphaByte(float a){return uint8_t(std::fmax(0,std::fmin(255,a*255)));}
struct Receiver {Vec3 p[3];};
Receiver receiver(const CollisionData& mesh,uint32_t triangle) {
    Receiver r;for(int k=0;k<3;++k)r.p[k]=vec3(mesh.vertices+3*mesh.triangles[triangle].v[k]);return r;
}
float crossXZ(const Vec3& a,const Vec3& b){return a.x*b.z-a.z*b.x;}
// Intersect a radial segment with one coplanar receiver's three XZ half-planes.
bool floorInterval(const Receiver& r,const Vec3& from,const Vec3& delta,ContactShadowInterval* out) {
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
}
ContactShadowInfo buildContactShadow(const ShadowCaster& caster,const Vec3& eye,
                                    const CollisionQuery& q,const CollisionData& mesh,
                                    ContactShadowScratch& scratch,SurfaceVertex* out,uint32_t capacity) {
    ContactShadowInfo result;
    if(!out || capacity<kContactShadowVertices || !q.valid() || !finite(caster.feet) || !finite(eye) ||
       !std::isfinite(caster.radius) || caster.radius<=0 || caster.radius>3)return result;
    const float distance=length(caster.feet-eye);
    if(distance>=kDistance)return result;
    GroundHit center;++result.queries;
    if(!q.groundQuery(caster.feet,.15f,1.5f,0,&center) || center.normal.y<.65f)return result;
    result.grounded=true;result.ground=center.point;
    const float height=std::fmax(0,caster.feet.y-center.point.y);
    result.alpha=kOpacity*(1-height/1.5f)*std::fmax(0,std::fmin(1,(kDistance-distance)/5));
    if(result.alpha<=0)return result;
    uint32_t count=0;
    {
        uint32_t total=0;CollisionFilter all;
        struct ReceiverFilter {const CollisionData* mesh;Vec3 point,normal;};
        ReceiverFilter context{&mesh,center.point,center.normal};
        all.user=&context;
        all.accept=[](uint32_t triangle,void* user) {
            const auto& ctx=*static_cast<const ReceiverFilter*>(user);const auto& data=*ctx.mesh;
            if(triangle>=data.triangle_count)return false;
            const auto& tri=data.triangles[triangle];float lo=1e30f,hi=-1e30f;
            for(int k=0;k<3;++k) {
                if(tri.v[k]>=data.vertex_count)return false;
                const float distance=dot(vec3(data.vertices+3*tri.v[k])-ctx.point,ctx.normal);
                lo=std::fmin(lo,distance);hi=std::fmax(hi,distance);
            }
            // Only coplanar support or triangles crossing the lifted shadow-ray plane can
            // affect this footprint. Exclude other storeys/prop surfaces before the expensive
            // overlap primitive. This is a local render-query filter, not a collision change.
            return ((tri.flags&1) && lo>-.015f && hi<.015f) || (lo<=.04f && hi>=.04f);
        };
        // The horizontal disk's farthest point on a slope is radius/normal.y away in 3D.
        // The extra 5 cm encloses the lifted wall-test segments, not a physics tolerance.
        ++result.queries;
        count=q.overlapSphere(center.point,caster.radius/center.normal.y+.05f,all,scratch.nearby,kContactShadowReceivers,&total);
        result.receiver_triangles=total;
        if(total>kContactShadowReceivers){result.receiver_overflow=true;return result;} // fail closed for this optional decal
        for(uint32_t i=0;i<count;++i) {
            if(scratch.nearby[i].surface.triangle>=mesh.triangle_count)return result;
            const auto& tri=mesh.triangles[scratch.nearby[i].surface.triangle];
            for(int k=0;k<3;++k)if(tri.v[k]>=mesh.vertex_count)return result;
            const auto r=receiver(mesh,scratch.nearby[i].surface.triangle);
            const Vec3 normal=normalize(cross(r.p[1]-r.p[0],r.p[2]-r.p[0]));
            scratch.floor[i]=(tri.flags&1) && std::fabs(dot(normal,center.normal))>.98f;
            for(const Vec3& p:r.p)scratch.floor[i]&=std::fabs(dot(p-center.point,center.normal))<.015f;
        }
    }
    Vec3 ring[kContactShadowSectors];float radii[kContactShadowSectors];
    auto planePoint=[&](const Vec3& direction,float radius) {
        Vec3 p=center.point+direction*radius;
        p.y=center.point.y-(center.normal.x*(p.x-center.point.x)+
                              center.normal.z*(p.z-center.point.z))/center.normal.y;
        return p;
    };
    for(uint32_t j=0;j<kContactShadowSectors;++j) {
        const float angle=float(j)*6.28318530718f/kContactShadowSectors;
        const Vec3 direction(std::cos(angle),0,std::sin(angle));
        const Vec3 delta=planePoint(direction,caster.radius)-center.point;
        const Vec3 from=center.point+center.normal*.04f;
        auto* intervals=scratch.intervals;uint32_t n=0;float wall=1;
        for(uint32_t i=0;i<count;++i) {
            const auto r=receiver(mesh,scratch.nearby[i].surface.triangle);
            if(scratch.floor[i]) {
                ContactShadowInterval interval;
                if(!floorInterval(r,center.point,delta,&interval))continue;
                // Fixed, small insertion sort. Joining these intervals stops at the first true
                // floor gap; it does not bridge a missing midpoint or another vertical level.
                uint32_t at=n;
                while(at && intervals[at-1].lo>interval.lo){intervals[at]=intervals[at-1];--at;}
                intervals[at]=interval;++n;
            } else {
                float t;
                if(geom::segmentTriangle(from,from+delta,r.p[0],r.p[1],r.p[2],&t))
                    wall=std::fmin(wall,std::fmax(0,t-.025f/caster.radius));
            }
        }
        float reach=0;
        // 0.1 mm joins numerical cracks between shared floor edges; no movement/collision
        // tolerance changes. The 1 mm inset keeps the contact decal off a real tread edge.
        for(uint32_t i=0;i<n && intervals[i].lo<=reach+.0001f/caster.radius;++i)
            reach=std::fmax(reach,intervals[i].hi);
        if(reach<1)reach=std::fmax(0,reach-.001f/caster.radius);
        const float radius=caster.radius*std::fmin(reach,wall);
        radii[j]=radius;ring[j]=planePoint(direction,radius);
        if(radius<caster.radius-.001f)++result.clipped_rays;
    }
    auto vertex=[&](const Vec3& p,float a) {
        // The small vertical bias is retained from the existing pass, not a floor-height fix.
        out[result.vertices++]={{p.x,p.y+kLift,p.z},{0,0,0,alphaByte(a)},{0,0}};
    };
    for(uint32_t j=0;j<kContactShadowSectors;++j) {
        const uint32_t next=(j+1)%kContactShadowSectors;
        if(radii[j]<.025f || radii[next]<.025f){++result.rejected_sectors;continue;}
        const Vec3 a=(center.point+ring[j])*.5f,b=(center.point+ring[next])*.5f;
        const float aa=result.alpha*(1-.35f*radii[j]/caster.radius);
        const float ab=result.alpha*(1-.35f*radii[next]/caster.radius);
        const float ea=result.alpha*(1-radii[j]/caster.radius);
        const float eb=result.alpha*(1-radii[next]/caster.radius);
        vertex(center.point,result.alpha);vertex(a,aa);vertex(b,ab);
        vertex(a,aa);vertex(ring[j],ea);vertex(ring[next],eb);
        vertex(a,aa);vertex(ring[next],eb);vertex(b,ab);
    }
    return result;
}
} // namespace ds::visuals
