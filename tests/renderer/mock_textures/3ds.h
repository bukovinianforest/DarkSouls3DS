#pragma once
#include <cstdint>
#include <cstdlib>
#include <set>
using u64=uint64_t;
constexpr uint64_t SYSCLOCK_ARM11=268123480;
inline u64 svcGetSystemTick(){static u64 tick=0;return ++tick;}
inline uint32_t linearSpaceFree(){return 0;} // unknown on host; not a physical measurement
// linear_failures: failed linear allocations, as the console's --wrap=linearAlloc observer counts them.
namespace texture_mock {inline uint32_t vram_space=0;inline bool fail_source=false;inline std::set<void*> sources;inline uint32_t linear_failures=0;}
inline uint32_t vramSpaceFree(){return texture_mock::vram_space;} // HOST branch fixture, not a hardware metric
inline void* linearAlloc(size_t bytes){if(texture_mock::fail_source){++texture_mock::linear_failures;return nullptr;}void* p=std::malloc(bytes);if(p)texture_mock::sources.insert(p);return p;}
inline void linearFree(void* p){if(p){texture_mock::sources.erase(p);std::free(p);}}
