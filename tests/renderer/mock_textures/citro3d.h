#pragma once
// Host allocation ledger only; this does not emulate PICA200 rendering.
#include <cstdlib>
#include <cstdint>
#include <unordered_set>
#include <cassert>
#include <3ds.h>
struct C3D_Tex {void* data=nullptr;uint16_t width=0,height=0;uint32_t size=0;uint8_t maxLevel=0;};
enum {GPU_RGBA8,GPU_NEAREST,GPU_LINEAR,GPU_REPEAT,GPU_CLAMP_TO_EDGE};
namespace texture_mock {
inline std::unordered_set<void*> live;
inline unsigned calls=0,fail_at=0;
inline uint32_t linear_limit=~0u;  // largest linear block for texels: a larger C3D_TexInit fails as linearAlloc would
inline void cleanup(){for(void* p:live)std::free(p);live.clear();}
}
inline bool C3D_TexInit(C3D_Tex* t,unsigned w,unsigned h,int) {
 if(++texture_mock::calls==texture_mock::fail_at)return false;
 if(w*h*4>texture_mock::linear_limit){++texture_mock::linear_failures;return false;}
 t->size=w*h*4;t->data=std::calloc(w*h,4);if(!t->data)return false;t->width=w;t->height=h;texture_mock::live.insert(t->data);return true;
}
// A converted map's texture (texture_mock::real_t3x): texel bytes of its format and mip chain.
inline bool C3D_TexInitSized(C3D_Tex* t,unsigned w,unsigned h,uint32_t bytes,uint8_t levels) {
 if(++texture_mock::calls==texture_mock::fail_at)return false;
 if(bytes>texture_mock::linear_limit){++texture_mock::linear_failures;return false;}
 t->size=bytes;t->data=std::calloc(bytes,1);if(!t->data)return false;t->width=w;t->height=h;t->maxLevel=levels;
 texture_mock::live.insert(t->data);return true;
}
inline void C3D_TexDelete(C3D_Tex* t){if(t->data){assert(texture_mock::live.erase(t->data)==1);std::free(t->data);t->data=nullptr;}}
inline uint32_t C3D_TexCalcTotalSize(uint32_t size,int maxLevel){uint32_t total=0;for(int l=0;l<=maxLevel;++l)total+=size>>(2*l);return total;}
inline void C3D_TexFlush(C3D_Tex*){}
inline void C3D_TexSetFilter(C3D_Tex*,int,int){}
inline void C3D_TexSetFilterMipmap(C3D_Tex*,int){}
inline void C3D_TexSetWrap(C3D_Tex*,int,int){}
