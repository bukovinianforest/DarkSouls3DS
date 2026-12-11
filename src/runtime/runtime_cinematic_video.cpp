#include "game_runtime.h"

#include <new>

#include "cinematic_video_player.h"
#include "gameplay/cutscene/cinematic_video.h"

namespace ds::runtime {
using namespace ds::app;
using gameplay::CinematicVideo;

bool GameRuntime::openCinematicVideo(uint32_t scene) {
    closeCinematicVideo();
    char path[256];
    std::snprintf(path,sizeof(path),"%s/cinematics/s%lu.dsv",map_.map_dir,(unsigned long)scene);
    FILE* f=std::fopen(path,"rb");
    if(!f) {logf("cinematic video: scene=%lu none (%s); cuts render the world",(unsigned long)scene,path);return false;}
    // Header, clips and frame table: at most 64 + 4 * 16 + 2 * 2048 bytes, read once at the start.
    static uint8_t metadata[CinematicVideo::kHeaderBytes+16*CinematicVideo::kMaxClips+2*CinematicVideo::kMaxFrames];
    uint32_t size=0;
    long file_bytes=-1;
    bool ok=std::fread(metadata,1,CinematicVideo::kHeaderBytes,f)==CinematicVideo::kHeaderBytes;
    if(ok) {
        size=CinematicVideo::metadataBytes(metadata,CinematicVideo::kHeaderBytes);
        ok=size>=CinematicVideo::kHeaderBytes && size<=sizeof(metadata) &&
           std::fread(metadata+CinematicVideo::kHeaderBytes,1,size-CinematicVideo::kHeaderBytes,f)==size-CinematicVideo::kHeaderBytes;
    }
    if(ok && std::fseek(f,0,SEEK_END)==0)file_bytes=std::ftell(f);
    std::fclose(f);
    video_=ok && file_bytes>0 ? new(std::nothrow) CinematicVideo : nullptr;
    if(!video_ || !video_->open(metadata,size,scene,uint64_t(file_bytes))) {
        logf("cinematic video: scene=%lu invalid pack %s (%lu bytes); cuts render the world",(unsigned long)scene,path,
             (unsigned long)file_bytes);
        closeCinematicVideo();
        return false;
    }
    const uint32_t linear_before=uint32_t(linearSpaceFree());
    video_player_=createVideoPlayer(path,video_->textureBytes());
    if(!video_player_) {
        logf("cinematic video: scene=%lu no textures or reader (linear_free=%lu); cuts render the world",
             (unsigned long)scene,(unsigned long)linear_before);
        closeCinematicVideo();
        return false;
    }
    logf("cinematic video: scene=%lu pack=%s images=%lu textures=%lu linear_free=%lu->%lu",(unsigned long)scene,path,
         (unsigned long)video_->imageCount(),(unsigned long)(CinematicVideo::kSlots*video_->textureBytes()),
         (unsigned long)linear_before,(unsigned long)linearSpaceFree());
    return true;
}

bool GameRuntime::cinematicVideoCovers(unsigned cut_index) const {
    return video_ && map_.crow_transfer.active() && cut_index<map_.crow_transfer.cutCount() &&
           video_->clip(map_.crow_transfer.cutId(cut_index))>=0;
}

void GameRuntime::updateCinematicVideo() {
    video_playing_=false;video_slot_=-1;
    if(!video_ || !map_.crow_transfer.active())return;
    CinematicVideo::SlotState states[CinematicVideo::kSlots];
    for(uint32_t s=0;s<CinematicVideo::kSlots;++s) {
        states[s]=videoSlotState(video_player_,s);
        if((video_pending_>>s & 1u) && states[s]!=CinematicVideo::SlotState::Pending) {
            video_pending_&=~(1u<<s);
            if(states[s]==CinematicVideo::SlotState::Ready)videoSlotReady(video_player_,s);
        }
    }
    const uint32_t cut=map_.crow_transfer.cut();
    const int playing=video_->clip(cut);
    int upcoming=-1;
    for(unsigned i=map_.crow_transfer.cutIndex()+1;i<map_.crow_transfer.cutCount() && upcoming<0;++i)
        upcoming=video_->clip(map_.crow_transfer.cutId(i));
    CinematicVideo::Read reads[CinematicVideo::kSlots];
    uint32_t count=0;
    video_slot_=video_->tick(playing,map_.crow_transfer.time(),upcoming,states,reads,&count);
    for(uint32_t i=0;i<count;++i)
        if(!requestVideoSlot(video_player_,reads[i],video_->imageOffset())) {
            // The schedule now believes the slot is being filled: never show it. Back to the world.
            logf("cinematic video: reader refused slot %lu image %lu; cuts render the world",
                 (unsigned long)reads[i].slot,(unsigned long)reads[i].image);
            renderer.waitIdle();
            closeCinematicVideo();
            return;
        } else video_pending_|=1u<<reads[i].slot;
    video_playing_=playing>=0;
    if(video_playing_)++video_frames_;
    if(cut!=video_cut_) {
        const auto r=videoReadStats(video_player_);
        logf("cinematic video: cut=%lu playing=%u frames=%lu held=%lu blank=%lu skipped=%lu reads=%lu failed=%lu max_ms=%.1f mean_ms=%.1f",
             (unsigned long)cut,unsigned(video_playing_),(unsigned long)video_frames_,(unsigned long)video_->heldFrames(),
             (unsigned long)video_->blankFrames(),(unsigned long)video_->skippedImages(),(unsigned long)r.reads,
             (unsigned long)r.failed,r.max_ms,r.reads ? r.total_ms/float(r.reads) : 0.0f);
        video_cut_=cut;
    }
}

void GameRuntime::drawCinematicVideo() {
    // Nothing read yet (a failed or late read): black, not a half-loaded world.
    if(video_slot_<0 || !drawVideoSlot(video_player_,renderer,uint32_t(video_slot_)))renderer.drawFade(1.0f);
}

void GameRuntime::closeCinematicVideo() {
    if(video_) {
        const auto r=videoReadStats(video_player_);
        logf("cinematic video: closed frames=%lu held=%lu blank=%lu skipped=%lu reads=%lu failed=%lu bytes=%lu max_ms=%.1f total_ms=%.1f",
             (unsigned long)video_frames_,(unsigned long)video_->heldFrames(),(unsigned long)video_->blankFrames(),
             (unsigned long)video_->skippedImages(),(unsigned long)r.reads,(unsigned long)r.failed,(unsigned long)r.bytes,
             r.max_ms,r.total_ms);
    }
    if(video_player_)destroyVideoPlayer(video_player_);
    video_player_=nullptr;
    delete video_;
    video_=nullptr;
    video_slot_=-1;video_playing_=false;video_frames_=0;video_cut_=0;video_pending_=0;
}
}
