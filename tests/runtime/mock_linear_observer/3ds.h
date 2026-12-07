#pragma once
#include <cstdint>
#include <cstddef>
#include <cassert>
using u32=uint32_t;
using LightLock=int;
inline void LightLock_Lock(LightLock* p){assert(*p==1);*p=0;}
inline void LightLock_Unlock(LightLock* p){assert(*p==0);*p=1;}
extern "C" {extern u32 __ctru_linear_heap,__ctru_linear_heap_size;}
size_t linearGetSize(void*);
u32 linearSpaceFree();
