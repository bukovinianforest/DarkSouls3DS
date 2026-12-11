#pragma once
#include <cstdint>

#include "gameplay/cutscene/cinematic_video.h"

namespace ds {class Renderer;}
namespace ds::runtime {
// Platform half of a pre-rendered cutscene video (GameRuntime::openCinematicVideo): CinematicVideo::
// kSlots 256x512 ETC1 textures and the SD reader that fills them. The console build is
// cinematic_video_player_3ds.cpp (SlotReader thread, linear textures); host tests link a
// synchronous stand-in. Created at a cutscene's start, destroyed after the GPU is idle.
struct CinematicVideoPlayer;
// Null: no file, memory or thread. `texture_bytes`: the pack's texture size (64 KiB).
CinematicVideoPlayer* createVideoPlayer(const char* path, uint32_t texture_bytes);
void destroyVideoPlayer(CinematicVideoPlayer* player);
gameplay::CinematicVideo::SlotState videoSlotState(const CinematicVideoPlayer* player, uint32_t slot);
// Reads read.bytes at read.offset of the file into the slot's texture at `image_offset`. False: the
// reader refused it (its slot is still in flight, or the reader stopped).
bool requestVideoSlot(CinematicVideoPlayer* player, const gameplay::CinematicVideo::Read& read, uint32_t image_offset);
// The slot's read has just been reported Ready: make it visible to the GPU.
void videoSlotReady(CinematicVideoPlayer* player, uint32_t slot);
bool drawVideoSlot(CinematicVideoPlayer* player, Renderer& renderer, uint32_t slot);
struct VideoReadStats { uint32_t reads=0, failed=0, bytes=0; float max_ms=0, total_ms=0; };
VideoReadStats videoReadStats(const CinematicVideoPlayer* player);
}
