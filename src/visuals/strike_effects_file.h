#pragma once
#include "engine/assets/scene_file.h"

namespace ds::visuals {
// What attacks look like (DFA1): dsconv/strike_effects.py bakes the effects an enemy's clips spawn (animation events) and the
// looks of its bullets into flip books, one file a map: strikes.dfa and strike_<n>.t3x. Payload after the header, in order:
// books, bullet rows (sorted by id). The events themselves come with the clips (runtime/strike_feed.h).
constexpr uint32_t kMaxStrikeBooks=32,kMaxStrikeBullets=4096;
struct StrikesHeader { char magic[4];uint16_t version,books;uint32_t bullets,crc; };
// The layout of EffectBook (map_effects_file.h) plus: `flags` bit 0: loop (stands as long as its event or its bullet flies),
// else it runs once through its frames over `seconds`; `blend`: 0 ONE/ONE_MINUS_SRC_ALPHA (map effects), 1 every layer is additive.
struct StrikeBook { uint32_t source;float width,height,bottom,seconds,brightness;uint16_t frames,columns,rows,pixels;uint8_t flags,blend;uint16_t reserved; };
constexpr uint8_t kStrikeLoop=1;
// A bullet's look: the book in flight and the one at the hit (-1: none); `size` multiplies the book's size.
struct StrikeBullet { int32_t id;int16_t flight,hit;float size; };
static_assert(sizeof(StrikesHeader)==16 && sizeof(StrikeBook)==36 && sizeof(StrikeBullet)==12,"DFA1 layout");
static_assert(kMaxStrikeBooks<=32767,"StrikeBullet holds a book in 16 signed bits");
struct StrikesData {
    uint8_t* bytes=nullptr;
    const StrikeBook* books=nullptr;
    const StrikeBullet* bullets=nullptr;
    uint32_t book_count=0,bullet_count=0;
};
LoadError loadStrikes(const char* path,StrikesData* out);
void freeStrikes(StrikesData* data);
// The book of effect `source` that stands (`loop`) or runs once, -1 without one.
int findStrikeBook(const StrikesData& data,uint32_t source,bool loop);
// The bullet row of `id`, nullptr without one (binary search).
const StrikeBullet* findStrikeBullet(const StrikesData& data,int32_t id);
} // namespace ds::visuals
