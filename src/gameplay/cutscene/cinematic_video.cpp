#include "cinematic_video.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "../../engine/core/crc32.h"

namespace ds::gameplay {
namespace {
uint32_t u32(const uint8_t* p, uint32_t at) { uint32_t v; std::memcpy(&v,p+at,4); return v; }
uint16_t u16(const uint8_t* p, uint32_t at) { uint16_t v; std::memcpy(&v,p+at,2); return v; }
constexpr uint32_t kVersion=1, kGpuEtc1=12, kClipBytes=16;
}

uint32_t CinematicVideo::metadataBytes(const uint8_t* h, uint32_t size) {
    if(!h || size<kHeaderBytes || std::memcmp(h,"DSV1",4) || u32(h,4)!=kVersion)return 0;
    const uint32_t clips=u32(h,16), frames=u32(h,20), table=u32(h,52);
    if(!clips || clips>kMaxClips || !frames || frames>kMaxFrames || table!=kHeaderBytes+kClipBytes*clips)return 0;
    return table+2*frames;
}

bool CinematicVideo::open(const uint8_t* m, uint32_t size, uint32_t scene, uint64_t file_bytes) {
    close();
    const uint32_t meta=metadataBytes(m,size);
    if(!meta || size<meta)return false;
    const uint32_t clips=u32(m,16), frames=u32(m,20), images=u32(m,24);
    const uint32_t texture=u32(m,36), offset=u32(m,40), bytes=u32(m,44), stride=u32(m,48), data=u32(m,56);
    if(u32(m,8)!=scene || u32(m,12)==0 || u32(m,12)>60 || !images || images>frames ||
       u16(m,28)!=kTextureWidth || u16(m,30)!=kTextureHeight || u32(m,32)!=kGpuEtc1 ||
       texture!=kTextureWidth*kTextureHeight/2 || !bytes || offset+bytes!=texture || offset%1024 ||
       stride<bytes || data<meta || file_bytes!=uint64_t(data)+uint64_t(images)*stride)return false;
    if(crc32(m+kHeaderBytes,meta-kHeaderBytes,crc32(m,60))!=u32(m,60))return false;
    uint32_t previous=0;
    for(uint32_t i=0;i<frames;++i) {
        const uint16_t image=u16(m,u32(m,52)+2*i);
        if(image>=images || image<previous)return false;   // play order: the ring reads forward
        table_[i]=image;previous=image;
    }
    uint32_t expect=0;
    for(uint32_t i=0;i<clips;++i) {
        const uint8_t* c=m+kHeaderBytes+kClipBytes*i;
        Clip clip{u32(c,0),u32(c,4),u32(c,8)};
        if(clip.first!=expect || !clip.count || clip.count>frames-clip.first)return false;
        for(uint32_t j=0;j<i;++j)if(clips_[j].cut==clip.cut)return false;
        clips_[i]=clip;expect+=clip.count;
    }
    if(expect!=frames)return false;
    fps_=u32(m,12);frame_count_=frames;image_count_=images;texture_bytes_=texture;
    image_offset_=offset;image_bytes_=bytes;image_stride_=stride;images_offset_=data;
    clip_count_=clips;
    return true;
}

void CinematicVideo::close() {
    clip_count_=frame_count_=image_count_=0;
    for(auto& s:slot_image_)s=-1;
    next_=0;shown_=-1;drawn_=-1;held_=blank_=skipped_=0;
}

int CinematicVideo::clip(uint32_t cut) const {
    for(uint32_t i=0;i<clip_count_;++i)if(clips_[i].cut==cut)return int(i);
    return -1;
}

int CinematicVideo::imageAt(int clip, float time) const {
    if(clip<0 || uint32_t(clip)>=clip_count_)return -1;
    const Clip& c=clips_[clip];
    const float f=std::floor(time*float(fps_)+0.5f);
    const uint32_t frame=!(f>0.0f) ? 0u : f>=float(c.count) ? c.count-1 : uint32_t(f);
    return table_[c.first+frame];
}

int CinematicVideo::tick(int playing, float time, int upcoming, const SlotState* states, Read* reads,
                         uint32_t* read_count) {
    *read_count=0;
    if(!valid())return -1;
    int32_t want=-1, base=-1, first=0, last=0;
    if(playing>=0 && uint32_t(playing)<clip_count_) {
        want=base=imageAt(playing,time);
        first=table_[clips_[playing].first];
        last=table_[clips_[playing].first+clips_[playing].count-1];
    } else if(upcoming>=0 && uint32_t(upcoming)<clip_count_)base=table_[clips_[upcoming].first];
    const int32_t previous=drawn_;
    auto resident=[&](int32_t image) {
        const uint32_t s=uint32_t(image)%kSlots;
        return slot_image_[s]==image && states[s]==SlotState::Ready;
    };
    // The newest resident image of the playing clip that is not ahead of the wanted one.
    shown_=-1;
    if(want>=0)
        for(uint32_t s=0;s<kSlots;++s)
            if(states[s]==SlotState::Ready && slot_image_[s]>=first && slot_image_[s]<=want && slot_image_[s]>shown_)
                shown_=slot_image_[s];
    if(base>=0) {
        if(next_<base) {
            // The reader fell behind: read from a few frames ahead (within the clip: the next clip
            // starts at its first image), so that what it reads is still wanted when it arrives, and
            // hold the newest image until then.
            const int32_t target=want>=0 ? std::max(base,std::min(base+int32_t(kSlots/2),last)) : base;
            skipped_+=uint32_t(target-next_);
            next_=target;
        }
        while(next_<int32_t(image_count_) && next_<base+int32_t(kSlots) && *read_count<kSlots) {
            const uint32_t s=uint32_t(next_)%kSlots;
            if(states[s]==SlotState::Pending)break;
            if(!resident(next_)) {
                if(int32_t(s)==previous)break;  // the GPU may still read it: next frame
                if(shown_>=0 && s==uint32_t(shown_)%kSlots) {
                    if(next_!=want)break;
                    shown_=-1;  // the wanted image needs the slot of the held one
                }
                slot_image_[s]=next_;
                reads[(*read_count)++]=Read{s,uint32_t(next_),images_offset_+uint32_t(next_)*image_stride_,image_bytes_};
            }
            ++next_;
        }
    }
    if(want>=0) {
        if(shown_<0)++blank_;
        else if(shown_!=want)++held_;
    }
    drawn_=shown_>=0 ? int32_t(uint32_t(shown_)%kSlots) : -1;
    return drawn_;
}
}
