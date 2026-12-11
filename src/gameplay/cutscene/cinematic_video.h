#pragma once
#include <cstddef>
#include <cstdint>

namespace ds::gameplay {
// Pre-rendered cuts of a cutscene (owner 2026-12-09: the far cuts of 100100 as a pre-render of this
// engine). A DSV1 pack (tools/asset_converter/dsconv/cinematic_video.py) holds, per cut, one image
// per 1/30 s frame; consecutive equal frames share an image. Every image is the visible part of a
// 256x512 ETC1 texture in the screen-dither layout. This class parses the pack's metadata and
// schedules a ring of kSlots textures: which image to read into which slot, and which slot to show.
// It owns no memory beyond itself, no file and no thread (the runtime's reader does the I/O).
class CinematicVideo {
public:
    // Eight 64 KiB textures (512 KiB linear): the image on screen, the one the GPU may still read
    // from the previous frame, and six read ahead (0.2 s at 30 fps).
    static constexpr uint32_t kSlots=8, kMaxClips=4, kMaxFrames=2048, kHeaderBytes=64;
    static constexpr uint32_t kTextureWidth=256, kTextureHeight=512;
    enum class SlotState : uint8_t { Empty, Pending, Ready, Failed };
    struct Read { uint32_t slot=0, image=0, offset=0, bytes=0; };
    struct Clip { uint32_t cut=0, first=0, count=0; };
    // Bytes of header, clips and table, from the first kHeaderBytes of the file; 0: not a DSV1 pack.
    static uint32_t metadataBytes(const uint8_t* header, uint32_t size);
    // Parses metadata (metadataBytes long) of a pack of `file_bytes` bytes for `scene`. False: invalid,
    // another scene, more than kMaxClips/kMaxFrames, or not 256x512 ETC1; the object is then closed.
    bool open(const uint8_t* metadata, uint32_t size, uint32_t scene, uint64_t file_bytes);
    void close();
    bool valid() const { return clip_count_!=0; }
    // The pack's clip of `cut`, or -1.
    int clip(uint32_t cut) const;
    uint32_t imageOffset() const { return image_offset_; }   // where an image goes in its texture
    uint32_t textureBytes() const { return texture_bytes_; }
    // One frame. `playing`: the clip of the cut on screen (-1: none) at `time` seconds into the cut;
    // `upcoming`: the clip to prebuffer while none plays (-1: none). `states`: each slot's reader
    // state (Pending until the reader reports it). Writes at most kSlots reads the reader may start
    // now, in order; the caller marks their slots Pending. Returns the slot to draw, -1 if `playing`
    // < 0 or nothing is ready (an older resident image is held while the wanted one is read).
    // A slot is never read into while it is drawn this frame or was drawn the frame before: the
    // GPU may still sample it until the next frame begins.
    int tick(int playing, float time, int upcoming, const SlotState* states, Read* reads, uint32_t* read_count);
    // Image of the playing clip's frame at `time` (the frame index rounds time * fps).
    int imageAt(int clip, float time) const;
    uint32_t imageCount() const { return image_count_; }
    uint32_t heldFrames() const { return held_; }       // ticks that showed an older image than wanted
    uint32_t blankFrames() const { return blank_; }     // ticks of a playing clip with nothing to show
    uint32_t skippedImages() const { return skipped_; } // images never requested: the reader fell behind
    int slotImage(uint32_t slot) const { return slot<kSlots ? slot_image_[slot] : -1; }
private:
    Clip clips_[kMaxClips]{};
    uint16_t table_[kMaxFrames]{};
    uint32_t clip_count_=0, frame_count_=0, image_count_=0, fps_=30;
    uint32_t texture_bytes_=0, image_offset_=0, image_bytes_=0, image_stride_=0, images_offset_=0;
    int32_t slot_image_[kSlots]{};
    int32_t next_=0, shown_=-1, drawn_=-1;
    uint32_t held_=0, blank_=0, skipped_=0;
};
}
