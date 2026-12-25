#include "contact_shadow.h"
#include <cmath>

namespace ds::visuals {
namespace {
// Appearance/tessellation policy of the port; not original DSR shadow-map parameters.
constexpr float kDistance=18,kOpacity=.52f,kLift=.018f;
constexpr float kRayLift=.04f; // the rays that look for walls run this far above the floor
bool finite(const Vec3& p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z);}
// std::fmin/fmax are library calls that classify both arguments on the console: too slow for the loops here.
float least(float a,float b){return b<a ? b : a;}
float most(float a,float b){return b>a ? b : a;}
uint8_t alphaByte(float a){return uint8_t(most(0,least(255,a*255)));}
float crossXZ(const Vec3& a,const Vec3& b){return a.x*b.z-a.z*b.x;}

// One footprint while the broad phase hands over the triangles around it.
struct Footprint {
    const CollisionData& mesh;ContactShadowScratch& scratch;
    Vec3 center,normal,from;          // the ground under the feet; where the wall rays start
    Vec3 lo,hi;                       // the box around the rays
    float ray_sq;                     // no ray is longer in XZ (squared)
    float inset;                      // kept between the shadow and a wall, as a share of the radius
    Vec3 ray[kContactShadowSectors];  // the wall rays
    float wall[kContactShadowSectors];
    uint32_t receivers=0,floors=0;    // seen; floors beyond the scratch are counted, not kept

    // Can the triangle affect the footprint? Then also its corners, and whether it lies in the floor's plane.
    bool receives(uint32_t triangle,Vec3 (&p)[3],bool* level) const;
    void add(uint32_t triangle);
private:
    void addFloor(const Vec3 (&p)[3]);
    void addWall(const Vec3 (&p)[3]);
};
bool Footprint::receives(uint32_t triangle,Vec3 (&p)[3],bool* level) const {
    if(triangle>=mesh.triangle_count)return false;
    const auto& tri=mesh.triangles[triangle];
    for(int k=0;k<3;++k)if(tri.v[k]>=mesh.vertex_count)return false;
    const float *a=mesh.vertices+3*tri.v[0],*b=mesh.vertices+3*tri.v[1],*c=mesh.vertices+3*tri.v[2];
    if((a[0]>hi.x && b[0]>hi.x && c[0]>hi.x) || (a[0]<lo.x && b[0]<lo.x && c[0]<lo.x) ||
       (a[2]>hi.z && b[2]>hi.z && c[2]>hi.z) || (a[2]<lo.z && b[2]<lo.z && c[2]<lo.z))return false;
    p[0]=vec3(a);p[1]=vec3(b);p[2]=vec3(c);
    float height[3];
    for(int k=0;k<3;++k)height[k]=dot(p[k]-center,normal);
    const float low=least(least(height[0],height[1]),height[2]),high=most(most(height[0],height[1]),height[2]);
    // Only coplanar support or triangles crossing the lifted shadow-ray plane can
    // affect this footprint; other storeys and prop surfaces cannot. This is a local render-query
    // filter, not a collision change.
    *level=(tri.flags&1) && low>-.015f && high<.015f;
    return *level || (low<=kRayLift && high>=kRayLift);
}
void Footprint::add(uint32_t triangle) {
    Vec3 p[3];bool level;
    if(!receives(triangle,p,&level))return;
    ++receivers;
    if(level && std::fabs(dot(normalize(cross(p[1]-p[0],p[2]-p[0])),normal))>.98f)addFloor(p);
    else addWall(p);
}
void Footprint::addFloor(const Vec3 (&p)[3]) {
    const float area=crossXZ(p[1]-p[0],p[2]-p[0]);
    if(std::fabs(area)<1e-8f)return;
    const float sign=area>0 ? 1.f : -1.f;
    ContactShadowFloor f;
    for(int k=0;k<3;++k) {
        const Vec3 edge=p[(k+1)%3]-p[k];
        f.inside[k]=crossXZ(edge,center-p[k])*sign;
        if(f.inside[k]<0 && f.inside[k]*f.inside[k]>ray_sq*(edge.x*edge.x+edge.z*edge.z))return; // out of every ray's reach
        f.edge_x[k]=edge.x*sign;f.edge_z[k]=edge.z*sign;
    }
    if(floors<kContactShadowReceivers)scratch.floors[floors]=f;
    ++floors;
}
// geom::segmentTriangle for all the rays: what depends on the triangle alone is worked out once.
void Footprint::addWall(const Vec3 (&p)[3]) {
    const Vec3 e1=p[1]-p[0],e2=p[2]-p[0],s=from-p[0],q=cross(s,e1);
    const float along=dot(e2,q);
    for(uint32_t j=0;j<kContactShadowSectors;++j) {
        const Vec3& d=ray[j];const Vec3 h=cross(d,e2);
        const float det=dot(e1,h);
        if(along*det<0 || std::fabs(det)<1e-12f)continue; // behind the ray's start, or parallel to it
        const float inv=1.0f/det,t=along*inv;
        if(t<0 || t>1)continue;
        const float u=dot(s,h)*inv;
        if(u<0 || u>1)continue;
        const float v=dot(d,q)*inv;
        if(v<0 || u+v>1)continue;
        wall[j]=least(wall[j],most(0,t-inset));
    }
}
// Where the ray from the centre along `delta` runs over the floor triangle: its three XZ half-planes.
bool floorInterval(const ContactShadowFloor& f,const Vec3& delta,ContactShadowInterval* out) {
    float lo=0,hi=1;
    for(int k=0;k<3;++k) {
        const float at=f.inside[k],change=f.edge_x[k]*delta.z-f.edge_z[k]*delta.x;
        if(std::fabs(change)<1e-10f){if(at<0)return false;continue;}
        if(change>0) {                    // coming in: at the centre already, or on the way
            if(at<0)lo=most(lo,-at/change);
        } else {                          // going out: a side beyond the ray's end does not matter
            if(at<0)return false;
            if(at<-change)hi=least(hi,-at/change);
        }
        if(lo>hi)return false;
    }
    *out={lo,hi};return true;
}
}
ContactShadowScratch::ContactShadowScratch() {
    for(uint32_t j=0;j<kContactShadowSectors;++j) {
        const float angle=float(j)*6.28318530718f/kContactShadowSectors;
        direction[j]=Vec3(std::cos(angle),0,std::sin(angle));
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
    const float height=most(0,caster.feet.y-center.point.y);
    result.alpha=kOpacity*(1-height/1.5f)*most(0,least(1,(kDistance-distance)/5));
    if(result.alpha<=0)return result;
    auto planePoint=[&](const Vec3& direction,float radius) {
        Vec3 p=center.point+direction*radius;
        p.y=center.point.y-(center.normal.x*(p.x-center.point.x)+
                              center.normal.z*(p.z-center.point.z))/center.normal.y;
        return p;
    };
    // The horizontal disk's farthest point on a slope is radius/normal.y away in 3D.
    // The extra 5 cm encloses the lifted wall-test segments, not a physics tolerance.
    const float reach_3d=caster.radius/center.normal.y+.05f;
    const Vec3 around(reach_3d,reach_3d,reach_3d);
    Footprint near{mesh,scratch,center.point,center.normal,center.point+center.normal*kRayLift,
                   center.point-around,center.point+around,caster.radius*caster.radius*1.02f,.025f/caster.radius,{},{}};
    Vec3 delta[kContactShadowSectors];
    for(uint32_t j=0;j<kContactShadowSectors;++j) {
        delta[j]=planePoint(scratch.direction[j],caster.radius)-center.point;
        near.ray[j]=near.from+delta[j]-near.from; // rounded as geom::segmentTriangle takes it
        near.wall[j]=1;
    }
    // The broad phase alone: `accept` takes every triangle over and lets none through, because the exact
    // sphere test behind it would only drop triangles the rays do not reach.
    CollisionFilter all;all.user=&near;
    all.accept=[](uint32_t triangle,void* user){static_cast<Footprint*>(user)->add(triangle);return false;};
    ++result.queries;
    q.overlapSphere(center.point,reach_3d,all,nullptr,0);
    result.receiver_triangles=near.receivers;
    if(near.receivers>kContactShadowReceivers) {
        // The limit is for the sphere, not for the box around it: count again with the exact test.
        all.accept=[](uint32_t triangle,void* user) {
            Vec3 p[3];bool level;return static_cast<const Footprint*>(user)->receives(triangle,p,&level);
        };
        q.overlapSphere(center.point,reach_3d,all,nullptr,0,&result.receiver_triangles);
        if(result.receiver_triangles>kContactShadowReceivers || near.floors>kContactShadowReceivers) {
            result.receiver_overflow=true;return result; // fail closed for this optional decal
        }
    }
    Vec3 ring[kContactShadowSectors],middle[kContactShadowSectors];float radii[kContactShadowSectors];
    uint8_t middle_alpha[kContactShadowSectors],ring_alpha[kContactShadowSectors];
    // 0.1 mm joins numerical cracks between shared floor edges; no movement/collision
    // tolerance changes. The 1 mm inset keeps the contact decal off a real tread edge.
    const float join=.0001f/caster.radius,edge_inset=.001f/caster.radius;
    for(uint32_t j=0;j<kContactShadowSectors;++j) {
        // How far the floor goes on without a gap: intervals join in any order, and what a gap cuts off
        // (a missing midpoint, another vertical level) never does.
        float reach=0;uint32_t apart=0;
        for(uint32_t i=0;i<near.floors && reach<1;++i) {
            ContactShadowInterval floor;
            if(!floorInterval(scratch.floors[i],delta[j],&floor))continue;
            if(floor.lo<=reach+join)reach=most(reach,floor.hi);
            else scratch.intervals[apart++]=floor;
        }
        for(bool joined=true;joined && reach<1;) {
            joined=false;
            for(uint32_t i=0;i<apart;++i) {
                const auto& floor=scratch.intervals[i];
                if(floor.lo<=reach+join && floor.hi>reach){reach=floor.hi;joined=true;}
            }
        }
        if(reach<1)reach=most(0,reach-edge_inset);
        const float radius=caster.radius*least(reach,near.wall[j]);
        radii[j]=radius;ring[j]=planePoint(scratch.direction[j],radius);
        middle[j]=(center.point+ring[j])*.5f;
        middle_alpha[j]=alphaByte(result.alpha*(1-.35f*radius/caster.radius));
        ring_alpha[j]=alphaByte(result.alpha*(1-radius/caster.radius));
        if(radius<caster.radius-.001f)++result.clipped_rays;
    }
    auto vertex=[&](const Vec3& p,uint8_t a) {
        // The small vertical bias is retained from the existing pass, not a floor-height fix.
        out[result.vertices++]={{p.x,p.y+kLift,p.z},{0,0,0,a},{0,0}};
    };
    const uint8_t center_alpha=alphaByte(result.alpha);
    for(uint32_t j=0;j<kContactShadowSectors;++j) {
        const uint32_t next=j+1<kContactShadowSectors ? j+1 : 0;
        if(radii[j]<.025f || radii[next]<.025f){++result.rejected_sectors;continue;}
        const Vec3 &a=middle[j],&b=middle[next];const uint8_t aa=middle_alpha[j],ab=middle_alpha[next];
        vertex(center.point,center_alpha);vertex(a,aa);vertex(b,ab);
        vertex(a,aa);vertex(ring[j],ring_alpha[j]);vertex(ring[next],ring_alpha[next]);
        vertex(a,aa);vertex(ring[next],ring_alpha[next]);vertex(b,ab);
    }
    return result;
}
} // namespace ds::visuals
