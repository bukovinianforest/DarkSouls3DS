#include "cinematic_video_player.h"

#include <new>

#include "engine/platform/slot_reader_3ds.h"
#include "engine/renderer/renderer.h"

namespace ds::runtime {
using gameplay::CinematicVideo;
static_assert(CinematicVideo::kSlots<=SlotReader::kSlots, "one reader slot per texture");

struct CinematicVideoPlayer {
    SlotReader reader;
    C3D_Tex textures[CinematicVideo::kSlots]{};
};

void destroyVideoPlayer(CinematicVideoPlayer* p) {
    if(!p)return;
    p->reader.stop();  // waits for the read in flight: no write into a freed texture
    for(auto& t:p->textures)if(t.data)C3D_TexDelete(&t);
    delete p;
}

CinematicVideoPlayer* createVideoPlayer(const char* path, uint32_t texture_bytes) {
    auto* p=new(std::nothrow) CinematicVideoPlayer;
    if(!p)return nullptr;
    for(auto& t:p->textures) {
        if(!C3D_TexInit(&t,CinematicVideo::kTextureWidth,CinematicVideo::kTextureHeight,GPU_ETC1) || t.size!=texture_bytes) {
            destroyVideoPlayer(p);
            return nullptr;
        }
        C3D_TexSetFilter(&t,GPU_NEAREST,GPU_NEAREST);
        C3D_TexSetWrap(&t,GPU_CLAMP_TO_EDGE,GPU_CLAMP_TO_EDGE);
    }
    if(!p->reader.start(path)) {destroyVideoPlayer(p);return nullptr;}
    return p;
}

CinematicVideo::SlotState videoSlotState(const CinematicVideoPlayer* p, uint32_t slot) {
    switch(p->reader.state(slot)) {
        case SlotReader::kPending: return CinematicVideo::SlotState::Pending;
        case SlotReader::kReady: return CinematicVideo::SlotState::Ready;
        case SlotReader::kFailed: return CinematicVideo::SlotState::Failed;
        default: return CinematicVideo::SlotState::Empty;
    }
}

bool requestVideoSlot(CinematicVideoPlayer* p, const CinematicVideo::Read& r, uint32_t image_offset) {
    if(r.slot>=CinematicVideo::kSlots || image_offset+r.bytes>p->textures[r.slot].size)return false;
    uint8_t* dst=static_cast<uint8_t*>(p->textures[r.slot].data)+image_offset;
    // No dirty CPU line of this memory (an earlier owner's) may be written back over the read.
    GSPGPU_FlushDataCache(dst,r.bytes);
    return p->reader.request(r.slot,r.offset,r.bytes,dst);
}

void videoSlotReady(CinematicVideoPlayer* p, uint32_t slot) {
    if(slot<CinematicVideo::kSlots)GSPGPU_FlushDataCache(p->textures[slot].data,p->textures[slot].size);
}

bool drawVideoSlot(CinematicVideoPlayer* p, Renderer& renderer, uint32_t slot) {
    return slot<CinematicVideo::kSlots && renderer.drawScreenImage(p->textures[slot]);
}

VideoReadStats videoReadStats(const CinematicVideoPlayer* p) {
    VideoReadStats out;
    if(!p)return out;
    const auto s=p->reader.stats();
    out.reads=s.reads;out.failed=s.failed;out.bytes=s.bytes;out.max_ms=s.max_ms;out.total_ms=s.total_ms;
    return out;
}
}
