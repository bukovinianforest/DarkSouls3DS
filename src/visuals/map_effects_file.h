#pragma once
#include "engine/assets/scene_file.h"

namespace ds::visuals {
// Effects a map places (torches, candles, drips): dsconv/map_effects.py bakes each kind into a looping flip book.
// 48 books: m12_01 holds 42; dsconv's MAX_BOOK_BYTES (1280 KB of linear memory a map) bounds what they take, not their number.
constexpr uint32_t kMaxEffectBooks=48,kMaxPlacedEffects=256,kMaxMistCards=256,kMaxLightFields=64,kMaxFieldLights=128;
struct EffectsHeader { char magic[4];uint16_t version,books;uint32_t placed,crc;uint16_t mist,lights; };   // version 1: no mist, no lights
// The card stands on `bottom` metres from the effect's point; `brightness` undoes the flip book's normalisation.
struct EffectBook { uint32_t source;float width,height,bottom,seconds,brightness;uint16_t frames,columns,rows,pixels; };
// `dummy`: 0 for an effect of the map (`entity`: its own, 0 without one); else a script lights it on the object `entity`
// at this dummy point, and `position` starts as the object's.
struct PlacedEffect { float position[3];uint16_t book,dummy;uint32_t entity,groups[4]; };
// What fills a whole field. A bank of standing mist: a soft card on the ground, `height` over it, `cover` of 255 at its
// thickest; the picture (mist.t3x) turns by `turn` radians a second. `slope`: how the ground rises along x and z, in 1/64.
struct MistCard { float position[3],width,height,turn;uint8_t color[3],cover;int8_t slope[2];uint16_t reserved;uint32_t groups[4]; };
// Small lights (lights.t3x) that are born all over a box and fade in and out: `axes` are its half sides, each as a vector.
// Size, life and speed are the least and the extent of a random share, as in the game's fields; `cone` is how far they
// stray sideways per metre along the second axis; `fade`: the shares of a life at which one is full and starts to go.
struct LightField {
    float position[3],axes[3][3],size[2],life,pace[2],speed[2],cone,fade[2];
    uint8_t color[4];uint16_t count,reserved;uint32_t groups[4];
};
static_assert(sizeof(EffectsHeader)==20 && sizeof(EffectBook)==32 && sizeof(PlacedEffect)==36,"DFX1 layout");
static_assert(kMaxEffectBooks<=65535 && kMaxPlacedEffects%32==0,"PlacedEffect::book is 16 bits; MapEffects::off_ holds 32 places a word");
static_assert(sizeof(MistCard)==48 && sizeof(LightField)==112,"DFX1 fields");
struct EffectsData {
    uint8_t* bytes=nullptr;
    const EffectBook* books=nullptr;
    PlacedEffect* placed=nullptr;
    const MistCard* mist=nullptr;
    const LightField* lights=nullptr;
    uint32_t book_count=0,placed_count=0,mist_count=0,light_count=0;
};
LoadError loadEffects(const char* path,EffectsData* out);
void freeEffects(EffectsData* data);
} // namespace ds::visuals
