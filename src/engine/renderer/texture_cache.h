// Reference-counted PICA200 textures from <map>/textures/*.t3x, with library-owned linear/VRAM storage.
#pragma once

#include <3ds.h>
#include <citro3d.h>

#include <cstdint>
#include <cstdio>
#include "../platform/linear_memory_observer.h"

#include "../assets/scene_file.h"
#include "../scene/scene.h"
#include "resource_trace.h"

namespace ds {

class TextureCache {
public:
    // No destructor: GPU textures must be released by shutdown() before citro3d shuts down.
    TextureCache() = default;
    TextureCache(const TextureCache&) = delete;
    TextureCache& operator=(const TextureCache&) = delete;

    // Textures without references stay resident (no SD reload when the camera comes back) until the
    // resident size exceeds `budget`; then unreferenced ones are evicted, least recently used first.
    bool init(const SceneData* scene, const char* texture_dir, uint32_t budget = 4u << 20);
    void shutdown();
    void setTrace(ResourceTrace* trace){trace_=trace;}
    void preferVram(bool enabled){prefer_vram_=enabled;}
    // The renderer's citro3d frame state. Imports run only between frames (importAllowed).
    void setFrameOpen(bool open){frame_open_=open;}
    // Opt-in until priced on the console (config texture_trilinear): blend two mip levels.
    // Applies to textures loaded afterwards.
    void setTrilinear(bool enabled){trilinear_=enabled;}
    bool trilinear()const{return trilinear_;}
    // Config character_vram (on by default). True when a character texture of `bytes` fits in
    // VRAM and leaves room for the map textures that are not resident yet.
    void setCharacterVram(bool enabled){character_vram_=enabled;}
    bool characterFitsVram(uint32_t bytes)const;
    uint32_t vramLoads()const{return vram_loads_;}
    uint32_t vramFallbacks()const{return vram_fallbacks_;}
    struct ImportRecovery {uint32_t id=0,file_bytes=0,malloc_refusals=0,last_request=0;uintptr_t caller=0;bool recovered=false;};
    uint32_t importRecoveryCount()const{return import_recovery_count_<8?import_recovery_count_:8;}
    uint32_t importRecoveryOverwritten()const{return import_recovery_count_>8?import_recovery_count_-8:0;}
    const ImportRecovery& importRecovery(uint32_t i)const{return import_recoveries_[(importRecoveryOverwritten()+i)%8];}

    bool acquire(uint32_t index);   // loads on first use; false if the file failed (fallback bound)
    void release(uint32_t index);
    // An import refused for linear memory is not a failure: the texture keeps the fallback while
    // referenced and retryRefused imports it once the heap has a block for it. Missing files,
    // undecodable data and dimension mismatches still fail once.
    bool importPending(uint32_t index) const;
    bool ready(uint32_t index) const;  // acquire(index) would load nothing now
    // A reference to a ready texture without acquire's load or budget check: it evicts nothing.
    // release() drops it. False: not ready.
    bool hold(uint32_t index);
    // Once per frame, before the frame opens: imports at most one referenced refused
    // texture, only when the observed largest linear block fits it, and with a growing interval
    // between attempts that pass that check and still fail. References are not touched.
    void retryRefused();
    uint32_t refusedCount() const { return refused_; }
    uint32_t importRefusals() const { return import_refusals_; }
    uint32_t importRetries() const { return import_retries_; }
    // Bounded refusal diagnostics (fixed storage, no allocation). Frames are retryRefused() calls.
    // An episode runs from a texture's first refusal to its import, a terminal failure, or its
    // last release; recovered counts the episodes that ended in an import.
    enum RefusalReason : uint8_t {
        kRefusedObserved = 1,  // the observed largest linear block was short: no SDK call
        kRefusedAllocation,    // the import ran and an allocation failed during it
        kRefusedFileBuffer,    // fopen failed while malloc failed (FILE buffer)
        kRefusedInFrame,       // a VRAM import inside an open citro3d frame: no SDK call
    };
    struct ImportStats {
        uint32_t refusals_observed = 0, refusals_attempted = 0, retries = 0, recovered = 0, terminal = 0;
        uint32_t refusals_in_frame = 0;
        uint32_t pending = 0, oldest_pending = 0;  // pending episodes, frames since the oldest one began
        uint32_t max_recovery = 0;                 // most frames from an episode's start to its import
    };
    ImportStats importStats() const;  // scans the slots: diagnostics only, not per frame
    struct RefusalEvent {
        uint32_t id = 0, frame = 0, request = 0, largest = 0, pending = 0;  // largest: valid if observed
        uint8_t reason = 0, attempts = 0;  // attempts: earlier refusals of the episode that reached the SDK
        bool observed = false;             // a complete observation of the linear heap
    };
    uint32_t refusalEventCount() const { return refusal_event_count_ < 8 ? refusal_event_count_ : 8; }
    uint32_t refusalEventsOverwritten() const { return refusal_event_count_ > 8 ? refusal_event_count_ - 8 : 0; }
    const RefusalEvent& refusalEvent(uint32_t i) const { return refusal_events_[(refusalEventsOverwritten() + i) % 8]; }
    // Background load, one texture at a time: the file is read on another thread into a buffer
    // owned here, then decoded by finishBackgroundRead on the calling thread. The texture stays
    // unreferenced until acquire(), which falls back to its normal load if the read did not work.
    bool beginBackgroundRead(uint32_t index, TextureRead* read);
    void finishBackgroundRead(uint32_t index, bool ok, uint32_t bytes, bool used_fallback);
    struct LoadStats {
        uint32_t direct = 0, background = 0;
        float import_max_ms = 0, import_total_ms = 0;  // main-thread part of background loads
    };
    const LoadStats& loadStats() const { return load_stats_; }
    C3D_Tex* get(uint32_t index);   // never null: returns the fallback for missing/failed textures
    // Tiny texture for units the current combiner does not read. citro3d 1.7.1's C3D_TexBind
    // dereferences the texture for units 1 and 2, so binding NULL crashes on hardware.
    C3D_Tex* dummy() { return &fallback_; }

    // Textures released while the GPU may still sample them are deleted here, after the frame sync.
    void flushDeferred();

    uint32_t residentCount() const { return resident_; }
    uint32_t residentBytes() const { return bytes_; }
    uint32_t failedCount() const { return failed_; }
    float lastLoadMs() const { return last_load_ms_; }
    void setStyleVariant(const char* variant){snprintf(variant_,sizeof(variant_),"%s",variant);}
    uint32_t missingStyleTextures()const{return missing_style_textures_;}

private:
    struct Slot {
        C3D_Tex tex;
        uint32_t last_release;
        uint16_t refs;
        uint8_t loaded;
        uint8_t failed;
        uint8_t prepared;  // loaded in the background and not acquired yet
        uint8_t refused;   // import refused for linear memory (see importPending)
        uint8_t refusals;  // consecutive refused imports that reached the SDK
        uint32_t retry_at; // retry_clock_ of the next allowed attempt
        uint32_t refused_since;  // retry_clock_ + 1 at the episode's first refusal; 0: no episode
    };
    bool load(uint32_t index);
    // tex3ds frees a VRAM import's linear staging copy as soon as C3D_TexLoadImage returns.
    // Between frames that call waits for its GPU copy; inside an open frame citro3d only queues
    // the copy, which the GPU runs at C3D_FrameEnd from freed memory. A cache that may import
    // to VRAM therefore imports only between frames: inside one, load() refuses (retryRefused
    // imports the texture before the next frame) and finishBackgroundRead drops its read.
    bool importAllowed() const { return !(frame_open_ && prefer_vram_); }
    bool adopt(uint32_t index, u64 started);  // validate and configure a freshly imported texture
    // records a memory refusal with the observation taken before the import; returns false
    bool refuse(uint32_t index, RefusalReason reason, const LinearMemorySnapshot& linear);
    void evict(uint32_t index);
    void enforceBudget();
    bool makeFallback();
    void trace(ResourceOp op,uint32_t id,const C3D_Tex* texture,uint32_t requested=0);
    void destroy(C3D_Tex* texture);
    ResourceTrace* trace_=nullptr;

    const SceneData* scene_ = nullptr;
    Slot* slots_ = nullptr;
    uint32_t slot_count_ = 0; // owned allocation extent; Scene::close may already clear its metadata
    C3D_Tex* deferred_ = nullptr;   // capacity texture_count: each texture is released at most once per frame
    uint32_t deferred_count_ = 0;
    C3D_Tex fallback_;
    bool fallback_ok_ = false;
    char dir_[192] = {};
    uint32_t resident_ = 0, bytes_ = 0, failed_ = 0, budget_ = 4u << 20, release_clock_ = 0;
    float last_load_ms_ = 0;
    char variant_[12] = {};
    uint32_t missing_style_textures_=0;
    bool prefer_vram_=false,trilinear_=false,character_vram_=false,frame_open_=false;
    uint32_t vram_loads_=0,vram_fallbacks_=0;
    uint32_t refused_=0,retry_clock_=0,import_refusals_=0,import_retries_=0;
    uint32_t refusals_observed_=0,refusals_in_frame_=0,recovered_=0,max_recovery_=0;
    RefusalEvent refusal_events_[8]{};uint32_t refusal_event_count_=0;
    ImportRecovery import_recoveries_[8]{};uint32_t import_recovery_count_=0;
    uint8_t* read_buffer_ = nullptr;  // owned between beginBackgroundRead and finishBackgroundRead
    char read_path_[256] = {}, read_fallback_[256] = {};
    LoadStats load_stats_{};
};

}  // namespace ds
