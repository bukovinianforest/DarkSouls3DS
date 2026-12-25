#pragma once
#include "engine/assets/scene_file.h"

namespace ds::visuals {
constexpr uint32_t kMaxWaterPatches=128,kMaxWaterVertices=6144,kMaxWaterIndices=32768;  // dsconv/water.py; 60 bytes a vertex, 24 of them linear
struct WaterHeader { uint32_t magic;uint16_t version,header_size;uint32_t size,vertices,indices,patches,crc,reserved; };
struct WaterPatch { char name[16];uint32_t first_index,index_count;float min[3],max[3];uint32_t groups[4]; };
struct WaterVertex { float position[3],normal[3],uv[2];uint8_t color[4]; };
static_assert(sizeof(WaterHeader)==32 && sizeof(WaterPatch)==64 && sizeof(WaterVertex)==36,"DSW1 layout");
struct WaterData {
    uint8_t* bytes=nullptr;
    const WaterHeader* header=nullptr;
    const WaterPatch* patches=nullptr;
    const WaterVertex* vertices=nullptr;
    const uint16_t* indices=nullptr;
};
LoadError loadWater(const char* path,WaterData* out);
void freeWater(WaterData* data);
} // namespace ds::visuals
