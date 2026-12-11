#pragma once
#include <cstdint>
// Observations of the host cinematic video stand-in (cinematic_video_player_host.cpp).
namespace ds::runtime::video_host {
extern int last_drawn_slot;
extern uint32_t draws, created, destroyed;
}
