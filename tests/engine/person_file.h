// A person's file as the game loads it: clips the player's file has too (dsf::kAnimExternal) use the player's keys, so the
// player's character must outlive the person's. A file without such clips loads the same way.
#pragma once
#include "engine/anim/character.h"
#include <cstdlib>
namespace ds {
inline LoadError loadPersonFile(const char* path, const CharacterData& player, CharacterData* out) {
    return loadSegmentedCharacter(path, out, [](size_t n, void*) { return std::malloc(n); }, std::free, nullptr,
                                  [](size_t n) { return std::malloc(n); }, std::free, &player);
}
}
