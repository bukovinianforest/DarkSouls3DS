// Where the bones of an animated object stand at a clip time: collision that rides such a bone (the Firelink lift, the
// lifts of scripted maps) samples the same clip at the same time as the drawn object.
#pragma once
#include "runtime/actor_state.h"
#include <cstring>
namespace ds::runtime {
constexpr uint32_t kMaxPlatformTracks=80; // o5610 of Anor Londo has 69

inline int findBone(const CharacterData& d,const char* name) {
    for(uint32_t i=0;i<d.bone_count;++i)
        if(!std::strncmp(d.bones[i].name,name,sizeof(d.bones[i].name)))return int(i);
    return -1;
}

// Every track of the object at clip time t: `local` holds kMaxPlatformTracks.
inline bool sampleObject(const CharacterData& d,int clip,float t,LocalTq* local) {
    ClipSample sample;
    if(!d.info || d.info->track_count>kMaxPlatformTracks || !ds::isFinite(t) || !sampleClip(d,clip,t,false,&sample))return false;
    sampleLocals(sample,d.info->track_count,local);
    return true;
}
// Model-space transform of `bone` with its parent chain composed; without `local` (sampleObject's): the bind pose.
inline bool boneModel(const CharacterData& d,const LocalTq* local,int bone,Mat34* out) {
    if(!d.info || !d.bones || bone<0 || uint32_t(bone)>=d.bone_count || d.info->track_count>kMaxPlatformTracks)return false;
    Mat34 m{};
    bool first=true;
    for(int b=bone;b>=0;b=d.bones[b].parent) {
        const auto& src=d.bones[b];
        if(src.parent>=b || src.track>=int(d.info->track_count))return false; // parents precede children
        const Mat34 l=local && src.track>=0 ? mat34FromTq(local[src.track].t,local[src.track].q)
                                              : mat34FromTq(src.local_t,src.local_q);
        m=first ? l : mul34(l,m);
        first=false;
    }
    *out=m;
    return ds::isFinite(m.m[0][3]) && ds::isFinite(m.m[1][3]) && ds::isFinite(m.m[2][3]);
}
// The rotation of m applied to a direction, and its inverse.
inline Vec3 turned(const Mat34& m,const Vec3& v) {
    return Vec3(m.m[0][0]*v.x+m.m[0][1]*v.y+m.m[0][2]*v.z,m.m[1][0]*v.x+m.m[1][1]*v.y+m.m[1][2]*v.z,
                m.m[2][0]*v.x+m.m[2][1]*v.y+m.m[2][2]*v.z);
}
inline Vec3 turnedBack(const Mat34& m,const Vec3& v) {
    return Vec3(m.m[0][0]*v.x+m.m[1][0]*v.y+m.m[2][0]*v.z,m.m[0][1]*v.x+m.m[1][1]*v.y+m.m[2][1]*v.z,
                m.m[0][2]*v.x+m.m[1][2]*v.y+m.m[2][2]*v.z);
}
// The same at clip time t; clip -1: the bind pose.
inline bool boneModel(const CharacterData& d,int clip,float t,int bone,Mat34* out) {
    LocalTq local[kMaxPlatformTracks];
    return (clip<0 || sampleObject(d,clip,t,local)) && boneModel(d,clip<0?nullptr:local,bone,out);
}
} // namespace ds::runtime
