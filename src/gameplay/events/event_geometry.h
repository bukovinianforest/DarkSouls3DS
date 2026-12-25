// Where the original offers an action button or an ObjAct (DarkSoulsRemastered.exe SHA-256 7316a495...). Positions in
// metres; facings and forwards are horizontal unit vectors.
#pragma once
#include <cmath>
#include "event_data.h"
namespace ds::gameplay::events {
inline float flatDot(const Vec3& a,const Vec3& b) { return a.x*b.x+a.z*b.z; }
inline Vec3 flatUnit(const Vec3& v) {
    const float l=std::sqrt(v.x*v.x+v.z*v.z);
    return l>1e-6f?Vec3(v.x/l,0,v.z/l):Vec3(0,0,0);
}
inline float cosDegrees(float degrees) { return std::cos(degrees*.017453293f); }
struct Stance { Vec3 feet,facing; };
// 0x7D35F0, object and character anchors. `forward`: of the anchor's dummy, which points at whoever uses it.
inline bool atAnchor(const Stance& who,const Vec3& anchor,const Vec3& forward,float reach,float degrees) {
    const Vec3 gap=anchor-who.feet;
    if(!(gap.x*gap.x+gap.y*gap.y+gap.z*gap.z<reach*reach))return false;
    if(!(degrees>0))return true;
    const Vec3 to=flatUnit(gap);
    return flatDot(who.facing,to)>0 && -flatDot(forward,to)>cosDegrees(degrees);
}
// 0x7D35F0, region anchors: a point 0.25 m above the feet; with an angle also 0x3EF250.
constexpr float kRegionLift=.25f;
inline bool atRegion(const Stance& who,const dsf::EventRegion& r,float degrees) {
    if(!inside(r,who.feet+Vec3(0,kRegionLift,0)))return false;
    if(!(degrees>0))return true;
    const Vec3 from=flatUnit(who.feet-Vec3(r.position[0],r.position[1],r.position[2]));
    return flatDot(from,forward(r))>=cosDegrees(degrees) && flatDot(who.facing,from)<=0;
}
// 0x7D3F40, `line_intersects`: the player near the object's line a-b and walking into it.
inline bool intoLine(const Stance& who,const Vec3& a,const Vec3& b) {
    constexpr float kReach=1.5f;
    const Vec3 line=b-a;const float length2=flatDot(line,line);
    if(length2<1e-8f)return false;
    const float along=flatDot(who.feet-a,line)/length2;
    const Vec3 end=along<.5f?a:b,to=end-who.feet;
    if(along>=0 && along<=1) {
        const Vec3 off=who.feet-(a+line*along);
        if(flatDot(off,off)>kReach*kReach)return false;
    } else {
        // Beyond an end: within reach of it and no more than 120 degrees off the line.
        const Vec3 out=flatUnit(along<0?a-b:b-a);
        if(flatDot(to,to)>kReach*kReach || flatDot(out,flatUnit(to*-1.f))<-.5f)return false;
    }
    const float cross=who.facing.x*line.z-who.facing.z*line.x;
    if(std::fabs(cross)<=1e-6f)return false;
    const Vec3 gap=a-who.feet;
    const float t=(gap.x*line.z-gap.z*line.x)/cross,s=(gap.x*who.facing.z-gap.z*who.facing.x)/cross;
    if(t<=0)return false;
    return (s>=0 && s<=1) || flatDot(who.facing,flatUnit(to))>=cosDegrees(30);
}
// One side of an ObjAct. `at` is where the user has to be, `facing` how they have to look; `stand` is where the act moves
// them. The dummy of a door or a chest lies on the object and points at its user (`ahead`); a lever's or gate's own dummy
// is the place to stand on. The native test itself (0x259C4BD, protected code) could not be read: the angles are applied to
// the facing and, for a dummy on the object, to the side.
struct Approach { Vec3 at,facing,stand; bool ahead; };
inline bool atObject(const Stance& who,const Approach& a,float reach,float player_cosine,float object_cosine) {
    const Vec3 gap=who.feet-a.at;
    if(gap.x*gap.x+gap.z*gap.z>reach*reach || std::fabs(gap.y)>1.f)return false;
    if(flatDot(who.facing,a.facing)<player_cosine)return false;
    return !a.ahead || -flatDot(flatUnit(gap),a.facing)>=(object_cosine>-1?object_cosine:0);
}
} // namespace ds::gameplay::events
