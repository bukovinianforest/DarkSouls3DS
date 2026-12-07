#pragma once
#include <cstdint>
#include <cstring>

namespace ds::gameplay {
// DS1 TAE.Template.DS1: 128 CenterBody; 129 BySlot; 130 ByDummyPoly_PlayerVoice.
// Preserve the original IDs. Slot lifetime/FMOD layer control is not inferred here.
struct TaeSoundCue {
    uint8_t type=0;
    uint32_t id=0;
    int32_t dummy=-1, slot=-1;
};
// A repeated one-shot clip restarts; it does not play the skipped tail as a loop would.
inline bool taeSoundCrossed(float start,float previous,float now,bool same_clip,bool looping) {
    if(!same_clip || (!looping && now<previous))return start>=0 && start<=now;
    if(looping && now<previous)return start>previous || start<=now;
    return start>previous && start<=now;
}
inline bool decodeTaeSound(uint32_t event_type,const uint8_t* bytes,uint32_t size,TaeSoundCue* out) {
    const uint32_t required=event_type==128 ? 8u : (event_type==129 || event_type==130) ? 16u : 0u;
    if(!required || !bytes || !out || size<required)return false;
    int32_t type,id;std::memcpy(&type,bytes,4);std::memcpy(&id,bytes+4,4);
    if(type<0 || type>255 || id<0)return false;
    TaeSoundCue cue;cue.type=uint8_t(type);cue.id=uint32_t(id);
    if(required==16){std::memcpy(&cue.dummy,bytes+8,4);std::memcpy(&cue.slot,bytes+12,4);}
    *out=cue;return true;
}
} // namespace ds::gameplay
