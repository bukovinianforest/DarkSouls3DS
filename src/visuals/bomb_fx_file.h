#pragma once
#include "contact_shadow.h"
#include "engine/anim/character.h"
namespace ds::visuals {
struct BombFxHeader {
    uint32_t magic,version,frames,textures,prop_vertices,debris_vertices,records,crc;
    float held_start,held_end;
    Mat34 dummy;
    struct Prop {float scale[3],color[4];} props[2];
};
struct BombFxRecord {
    float position[3],scale[3],rotation[3];
    uint8_t color[4];uint16_t texture,frame;uint8_t blend,model,columns,rows;
};
static_assert(sizeof(BombFxHeader)==144 && sizeof(BombFxRecord)==48,"BFX1 layout");
struct BombFxData {
    uint8_t* bytes=nullptr;uint32_t byte_count=0,max_vertices=0;
    const BombFxHeader* header=nullptr;const uint32_t* offsets=nullptr;
    const SurfaceVertex* prop=nullptr;const SurfaceVertex* debris=nullptr;const BombFxRecord* records=nullptr;
};
LoadError loadBombFx(const char* path,BombFxData* out);
void freeBombFx(BombFxData* out);
}
