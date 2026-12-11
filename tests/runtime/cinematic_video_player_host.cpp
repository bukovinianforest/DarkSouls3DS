// Host stand-in of the console's cinematic video player (src/runtime/cinematic_video_player_3ds.cpp):
// the same pack reads, done at once into heap buffers; draws record the slot and image they show.
#include "runtime/cinematic_video_player.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

#include "cinematic_video_player_host.h"

namespace ds::runtime {
using gameplay::CinematicVideo;
namespace video_host {int last_drawn_slot=-1;uint32_t draws=0,created=0,destroyed=0;}

struct CinematicVideoPlayer {
    FILE* file=nullptr;
    uint8_t* textures[CinematicVideo::kSlots]{};
    uint32_t texture_bytes=0;
    CinematicVideo::SlotState state[CinematicVideo::kSlots]{};
    VideoReadStats stats;
};

void destroyVideoPlayer(CinematicVideoPlayer* p) {
    if(!p)return;
    if(p->file)std::fclose(p->file);
    for(auto* t:p->textures)std::free(t);
    delete p;
    ++video_host::destroyed;
}

CinematicVideoPlayer* createVideoPlayer(const char* path, uint32_t texture_bytes) {
    auto* p=new(std::nothrow) CinematicVideoPlayer;
    if(!p)return nullptr;
    p->texture_bytes=texture_bytes;
    p->file=std::fopen(path,"rb");
    bool ok=p->file!=nullptr;
    for(auto*& t:p->textures)ok=ok && (t=static_cast<uint8_t*>(std::calloc(1,texture_bytes)))!=nullptr;
    if(!ok){destroyVideoPlayer(p);return nullptr;}
    ++video_host::created;
    return p;
}

CinematicVideo::SlotState videoSlotState(const CinematicVideoPlayer* p, uint32_t slot) { return p->state[slot]; }

bool requestVideoSlot(CinematicVideoPlayer* p, const CinematicVideo::Read& r, uint32_t image_offset) {
    if(r.slot>=CinematicVideo::kSlots || image_offset+r.bytes>p->texture_bytes ||
       p->state[r.slot]==CinematicVideo::SlotState::Pending)return false;
    const bool ok=std::fseek(p->file,long(r.offset),SEEK_SET)==0 &&
                  std::fread(p->textures[r.slot]+image_offset,1,r.bytes,p->file)==r.bytes;
    p->state[r.slot]=ok ? CinematicVideo::SlotState::Ready : CinematicVideo::SlotState::Failed;
    ++p->stats.reads;
    if(ok)p->stats.bytes+=r.bytes;else ++p->stats.failed;
    return true;
}

void videoSlotReady(CinematicVideoPlayer*, uint32_t) {}

bool drawVideoSlot(CinematicVideoPlayer*, Renderer&, uint32_t slot) {
    video_host::last_drawn_slot=int(slot);++video_host::draws;
    return true;
}

VideoReadStats videoReadStats(const CinematicVideoPlayer* p) { return p ? p->stats : VideoReadStats{}; }
}
