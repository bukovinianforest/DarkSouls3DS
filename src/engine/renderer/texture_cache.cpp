#include "texture_cache.h"
#include "../platform/linear_memory_observer.h"

#include <tex3ds.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ds {

namespace {
constexpr uint32_t kLinearAlign = 0x80;  // libctru linearAlloc, used by citro3d for texels and tex3ds staging
constexpr uint32_t kRetryFrames = 8;     // first interval after a refused attempt, doubled up to 256
}

void TextureCache::trace(ResourceOp op,uint32_t id,const C3D_Tex* texture,uint32_t requested) {
    if(!trace_)return;
    ResourceEvent e;e.owner=ResourceOwner::Texture;e.op=op;e.id=id;
    e.address=texture ? reinterpret_cast<uintptr_t>(texture->data) : 0;
    e.size=texture ? C3D_TexCalcTotalSize(texture->size,texture->maxLevel) : requested;
    e.tick=svcGetSystemTick();e.frame=trace_->frame;e.linear_free=linearSpaceFree();trace_->record(e);
}
void TextureCache::destroy(C3D_Tex* texture) {
    // Copy the descriptor before C3D_TexDelete invalidates it. Observation is after actual free.
    const auto old=*texture;C3D_TexDelete(texture);trace(ResourceOp::Released,~0u,&old);
}

bool TextureCache::init(const SceneData* scene, const char* texture_dir, uint32_t budget) {
    scene_ = scene;
    slot_count_ = scene->texture_count;
    budget_ = budget;
    snprintf(dir_, sizeof(dir_), "%s", texture_dir);
    slots_ = static_cast<Slot*>(calloc(scene->texture_count ? scene->texture_count : 1, sizeof(Slot)));
    deferred_ = static_cast<C3D_Tex*>(calloc(scene->texture_count ? scene->texture_count : 1, sizeof(C3D_Tex)));
    if (!slots_ || !deferred_) return false;
    fallback_ok_ = makeFallback();
    return fallback_ok_;
}

void TextureCache::flushDeferred() {
    for (uint32_t i = 0; i < deferred_count_; i++) destroy(&deferred_[i]);
    deferred_count_ = 0;
}

void TextureCache::shutdown() {
    flushDeferred();
    if (slots_) {
        for (uint32_t i = 0; i < slot_count_; i++)
            if (slots_[i].loaded) {trace(ResourceOp::Retire,i,&slots_[i].tex);destroy(&slots_[i].tex);}
        free(slots_);
        slots_ = nullptr;
    }
    free(deferred_);
    deferred_ = nullptr;
    if (fallback_ok_) {trace(ResourceOp::Retire,~0u,&fallback_);destroy(&fallback_);}
    fallback_ok_ = false;
    resident_ = bytes_ = failed_ = slot_count_ = 0;
    scene_ = nullptr;
    prefer_vram_=false;vram_loads_=vram_fallbacks_=0;
    import_recovery_count_=0;
    refused_=retry_clock_=import_refusals_=import_retries_=0;
    refusals_observed_=refusals_in_frame_=recovered_=max_recovery_=refusal_event_count_=0;
    free(read_buffer_);  // null once the scene closed: Scene waits for its reader job first
    read_buffer_ = nullptr;
    load_stats_ = LoadStats();
}

bool TextureCache::makeFallback() {
    // 8x8 magenta/grey checker (RGBA8) so missing textures are obvious but never crash.
    if (!C3D_TexInit(&fallback_, 8, 8, GPU_RGBA8)) {trace(ResourceOp::Failed,~0u,nullptr,256);return false;}
    trace(ResourceOp::Allocated,~0u,&fallback_);
    auto* px = static_cast<uint32_t*>(fallback_.data);
    for (int i = 0; i < 64; i++) px[i] = (i & 9) ? 0xFF00FFFF : 0x606060FF;  // tiled order: pattern only
    C3D_TexFlush(&fallback_);
    C3D_TexSetFilter(&fallback_, GPU_NEAREST, GPU_NEAREST);
    C3D_TexSetWrap(&fallback_, GPU_REPEAT, GPU_REPEAT);
    return true;
}

bool TextureCache::load(uint32_t index) {
    const auto& e = scene_->textures[index];
    // Every import path holds a linear block of the texel size: citro3d's linear texture, or
    // tex3ds' staging copy of a VRAM texture. Observed without such a block, it cannot succeed.
    const auto linear=observeLinearMemory(kLinearAlign);
    if(!importAllowed())return refuse(index,kRefusedInFrame,linear);
    if(linear.complete && linear.largest<e.gpu_bytes)return refuse(index,kRefusedObserved,linear);
    const uint32_t linear_failures=observeLinearAllocationStats().failures;
    const auto malloc_before=observeMallocFailure();
    char path[256];
    snprintf(path, sizeof(path), "%s/%s.t3x", dir_, e.file);
    u64 t0 = svcGetSystemTick();
    FILE* f=nullptr;
    if(variant_[0] && e.kind==dsf::kTexDiffuse) {
        char variant_path[256];snprintf(variant_path,sizeof(variant_path),"%s/%s/%s.t3x",dir_,variant_,e.file);
        f=fopen(variant_path,"rb");if(!f)++missing_style_textures_;
    }
    if(!f)f=fopen(path,"rb");
    Slot& s = slots_[index];
    if (!f) {
        if(observeMallocFailure().sequence!=malloc_before.sequence)return refuse(index,kRefusedFileBuffer,linear);
        s.failed = 1;
        failed_++;
        return false;
    }
    trace(ResourceOp::Request,index,nullptr,e.gpu_bytes);
    // GPU-only world texels need not pin holes in the streaming linear heap.
    // Keep tex3ds' existing decode/upload/delete owner, formats and mip levels.
    // It releases a partial texture on failure; retry the original linear path
    // only after rewinding the regular source file. No per-frame migration.
    bool vram=prefer_vram_ && vramSpaceFree()>=e.gpu_bytes;
    Tex3DS_Texture t3x = Tex3DS_TextureImportStdio(f, &s.tex, nullptr, vram);
    if(!t3x && vram){++vram_fallbacks_;vram=false;
        if(!std::fseek(f,0,SEEK_SET))t3x=Tex3DS_TextureImportStdio(f,&s.tex,nullptr,false);}
    if(!t3x && prefer_vram_) {
        // The SDK's stdio decompressor requires a16KiB normal-heap read buffer
        // even for raw T3X payloads. Reuse its memory importer when that transient
        // owner cannot fit. The identical file lives temporarily in the existing
        // linear pool, bounded by this cache's current budget; no custom decoder.
        uint32_t file_bytes=0;void* source=nullptr;
        if(!std::fseek(f,0,SEEK_END)) {
            const long size=std::ftell(f);
            if(size>0 && uint64_t(size)<=budget_){file_bytes=uint32_t(size);source=linearAlloc(file_bytes);}
        }
        if(source && !std::fseek(f,0,SEEK_SET) && std::fread(source,1,file_bytes,f)==file_bytes) {
            vram=vramSpaceFree()>=e.gpu_bytes;
            t3x=Tex3DS_TextureImport(source,file_bytes,&s.tex,nullptr,vram);
            if(!t3x && vram){++vram_fallbacks_;vram=false;t3x=Tex3DS_TextureImport(source,file_bytes,&s.tex,nullptr,false);}
        }
        linearFree(source);
        const auto malloc_after=observeMallocFailure();
        import_recoveries_[import_recovery_count_%8]={index,file_bytes,malloc_after.sequence-malloc_before.sequence,
            malloc_after.bytes,malloc_after.caller,t3x!=nullptr};++import_recovery_count_;
    }
    if(t3x && vram)++vram_loads_;
    fclose(f);
    if (!t3x) {
        // Import failure can be decode or allocation: only an allocation observed failing during
        // this import is memory (retried); anything else fails once. Builds without the observer
        // see no allocation failures.
        if(observeLinearAllocationStats().failures!=linear_failures ||
           observeMallocFailure().sequence!=malloc_before.sequence)return refuse(index,kRefusedAllocation,linear);
        trace(ResourceOp::Failed,index,nullptr,e.gpu_bytes);
        s.failed = 1;
        failed_++;
        return false;
    }
    trace(ResourceOp::Allocated,index,&s.tex);
    Tex3DS_TextureFree(t3x);  // only the sub-texture table; the C3D_Tex keeps its data
    ++load_stats_.direct;
    return adopt(index,t0);
}

bool TextureCache::refuse(uint32_t index, RefusalReason reason, const LinearMemorySnapshot& linear) {
    Slot& s = slots_[index];
    const bool attempted = reason != kRefusedObserved && reason != kRefusedInFrame;
    trace(ResourceOp::CapacityPressure,index,nullptr,scene_->textures[index].gpu_bytes);
    if (!s.refused) ++refused_;
    s.refused = 1;
    if (!s.refused_since) s.refused_since = retry_clock_ + 1;
    ++import_refusals_;
    refusals_observed_ += reason == kRefusedObserved;
    refusals_in_frame_ += reason == kRefusedInFrame;
    RefusalEvent& e = refusal_events_[refusal_event_count_++ % 8];
    e.id = index; e.frame = retry_clock_; e.request = scene_->textures[index].gpu_bytes;
    e.largest = linear.complete ? linear.largest : 0; e.observed = linear.complete;
    e.pending = refused_; e.reason = reason; e.attempts = s.refusals;
    // A refusal before any SDK call may retry as soon as a block fits; an attempt that passed
    // that check and still failed waits 8, 16, ... 256 frames.
    s.retry_at = retry_clock_;
    if (attempted) {
        s.retry_at += kRetryFrames << (s.refusals < 5 ? s.refusals : 5);
        if (s.refusals < 255) ++s.refusals;
    }
    return false;
}

TextureCache::ImportStats TextureCache::importStats() const {
    ImportStats st;
    st.refusals_observed = refusals_observed_;
    st.refusals_attempted = import_refusals_ - refusals_observed_ - refusals_in_frame_;
    st.refusals_in_frame = refusals_in_frame_;
    st.retries = import_retries_;
    st.recovered = recovered_;
    st.terminal = failed_;
    st.pending = refused_;
    st.max_recovery = max_recovery_;
    if (refused_ && scene_ && slots_)
        for (uint32_t i = 0; i < scene_->texture_count; i++)
            if (slots_[i].refused && slots_[i].refused_since && retry_clock_ + 1 - slots_[i].refused_since > st.oldest_pending)
                st.oldest_pending = retry_clock_ + 1 - slots_[i].refused_since;
    return st;
}

bool TextureCache::importPending(uint32_t index) const {
    return scene_ && slots_ && index < scene_->texture_count && slots_[index].refused;
}

bool TextureCache::ready(uint32_t index) const {
    if (!scene_ || !slots_ || index >= scene_->texture_count) return false;
    const Slot& s = slots_[index];
    return s.loaded || s.failed || s.refused;
}

bool TextureCache::hold(uint32_t index) {
    if (!ready(index)) return false;
    slots_[index].refs++;
    return true;
}

void TextureCache::retryRefused() {
    ++retry_clock_;
    if (!refused_ || !scene_ || !slots_) return;
    const auto linear = observeLinearMemory(kLinearAlign);
    for (uint32_t i = 0; i < scene_->texture_count; i++) {
        Slot& s = slots_[i];
        if (!s.refused || !s.refs || int32_t(retry_clock_ - s.retry_at) < 0) continue;
        if (linear.complete && linear.largest < scene_->textures[i].gpu_bytes) continue;
        s.refused = 0;
        --refused_;
        ++import_retries_;
        if (load(i)) {
            s.refusals = 0;
            ++recovered_;
            if (retry_clock_ + 1 - s.refused_since > max_recovery_) max_recovery_ = retry_clock_ + 1 - s.refused_since;
            s.refused_since = 0;
            enforceBudget();
        } else if (!s.refused) {
            s.refused_since = 0;  // a terminal failure ends the episode
        }
        return;
    }
}

bool TextureCache::adopt(uint32_t index, u64 started) {
    const auto& e = scene_->textures[index];
    Slot& s = slots_[index];
    if (s.tex.width != e.width || s.tex.height != e.height) {
        trace(ResourceOp::Retire,index,&s.tex);destroy(&s.tex);
        s.failed = 1;
        failed_++;
        return false;
    }
    bool lightmap = e.kind == dsf::kTexLightmap;
    C3D_TexSetFilter(&s.tex, GPU_LINEAR, GPU_LINEAR);
    if (e.mip_levels > 1) C3D_TexSetFilterMipmap(&s.tex, trilinear_ ? GPU_LINEAR : GPU_NEAREST);
    C3D_TexSetWrap(&s.tex, lightmap ? GPU_CLAMP_TO_EDGE : GPU_REPEAT, lightmap ? GPU_CLAMP_TO_EDGE : GPU_REPEAT);
    trace(ResourceOp::Ready,index,&s.tex);
    s.loaded = 1;
    resident_++;
    bytes_ += e.gpu_bytes;
    last_load_ms_ = float(svcGetSystemTick() - started) / float(SYSCLOCK_ARM11 / 1000);
    return true;
}

bool TextureCache::beginBackgroundRead(uint32_t index, TextureRead* read) {
    if (!scene_ || index >= scene_->texture_count || read_buffer_) return false;
    const Slot& s = slots_[index];
    if (s.loaded || s.failed || s.refused) return false;  // a refused import retries on its own
    const auto& e = scene_->textures[index];
    // A .t3x is its GPU data plus a 21-byte header in the converted maps. A larger file does not
    // fit and simply takes the normal load path.
    constexpr uint32_t kFileOverhead = 64;
    const uint32_t capacity = e.gpu_bytes + kFileOverhead;
    read_buffer_ = static_cast<uint8_t*>(malloc(capacity));
    if (!read_buffer_) return false;
    snprintf(read_path_, sizeof(read_path_), "%s/%s.t3x", dir_, e.file);
    *read = TextureRead();
    if (variant_[0] && e.kind == dsf::kTexDiffuse) {
        snprintf(read_fallback_, sizeof(read_fallback_), "%s", read_path_);
        snprintf(read_path_, sizeof(read_path_), "%s/%s/%s.t3x", dir_, variant_, e.file);
        read->fallback = read_fallback_;
    }
    read->path = read_path_;
    read->buffer = read_buffer_;
    read->capacity = capacity;
    return true;
}

void TextureCache::finishBackgroundRead(uint32_t index, bool ok, uint32_t bytes, bool used_fallback) {
    uint8_t* source = read_buffer_;
    read_buffer_ = nullptr;
    // Inside an open frame the read is dropped (importAllowed): acquire() loads it through load().
    // So is the read of a texture refused meanwhile: retryRefused owns its import.
    if (ok && source && importAllowed() && scene_ && index < scene_->texture_count && !slots_[index].loaded &&
        !slots_[index].failed && !slots_[index].refused) {
        const u64 t0 = svcGetSystemTick();
        const auto& e = scene_->textures[index];
        Slot& s = slots_[index];
        trace(ResourceOp::Request,index,nullptr,e.gpu_bytes);
        bool vram = prefer_vram_ && vramSpaceFree() >= e.gpu_bytes;
        Tex3DS_Texture t3x = Tex3DS_TextureImport(source, bytes, &s.tex, nullptr, vram);
        if (!t3x && vram) {
            ++vram_fallbacks_;
            vram = false;
            t3x = Tex3DS_TextureImport(source, bytes, &s.tex, nullptr, false);
        }
        if (t3x) {
            if (vram) ++vram_loads_;
            if (used_fallback) ++missing_style_textures_;
            trace(ResourceOp::Allocated,index,&s.tex);
            Tex3DS_TextureFree(t3x);
            if (adopt(index, t0)) {
                // The most recently used until its cell commits and acquires it.
                s.last_release = ++release_clock_;
                s.prepared = 1;
                ++load_stats_.background;
                const float ms = float(svcGetSystemTick() - t0) / float(SYSCLOCK_ARM11 / 1000);
                load_stats_.import_total_ms += ms;
                if (ms > load_stats_.import_max_ms) load_stats_.import_max_ms = ms;
            }
        }
    }
    free(source);
}

bool TextureCache::acquire(uint32_t index) {
    if (index >= scene_->texture_count) return false;
    Slot& s = slots_[index];
    s.refs++;
    if (!s.loaded && !s.failed && !s.refused) {
        bool ok = load(index);
        enforceBudget();
        return ok;
    }
    if (s.prepared) {  // its budget check was left for the moment it is referenced
        s.prepared = 0;
        enforceBudget();
    }
    return s.loaded;
}

void TextureCache::evict(uint32_t index) {
    Slot& s = slots_[index];
    trace(ResourceOp::Retire,index,&s.tex);
    deferred_[deferred_count_++] = s.tex;  // deleted after the GPU finished the current frame
    s.loaded = 0;
    s.prepared = 0;
    resident_--;
    bytes_ -= scene_->textures[index].gpu_bytes;
}

void TextureCache::enforceBudget() {
    // The deferred-delete queue holds texture_count entries; stop evicting for this frame when full.
    while (bytes_ > budget_ && deferred_count_ < scene_->texture_count) {
        int victim = -1;
        for (uint32_t i = 0; i < scene_->texture_count; i++) {
            const Slot& s = slots_[i];
            if (s.loaded && s.refs == 0 && (victim < 0 || s.last_release < slots_[victim].last_release)) victim = int(i);
        }
        if (victim < 0) break;  // everything resident is in use
        evict(uint32_t(victim));
    }
}

void TextureCache::release(uint32_t index) {
    if (index >= scene_->texture_count) return;
    Slot& s = slots_[index];
    if (s.refs == 0) return;
    if (--s.refs == 0 && s.loaded) {
        s.last_release = ++release_clock_;
        enforceBudget();
    } else if (s.refs == 0 && s.refused) {  // unreferenced: the next acquire starts afresh
        s.refused = 0;
        s.refusals = 0;
        s.refused_since = 0;
        --refused_;
    }
}

bool TextureCache::characterFitsVram(uint32_t bytes) const {
    if (!character_vram_ || !scene_ || !slots_ || !scene_->textures) return false;
    constexpr uint64_t kMargin = 256u << 10;  // transient imports and small GPU owners
    uint64_t missing = 0;
    const uint32_t count = scene_->texture_count < slot_count_ ? scene_->texture_count : slot_count_;
    for (uint32_t i = 0; i < count; i++)
        if (!slots_[i].loaded && !slots_[i].failed) missing += scene_->textures[i].gpu_bytes;
    // The world cache never holds more than its budget, so that bounds what it can still claim.
    const uint64_t room = budget_ > bytes_ ? budget_ - bytes_ : 0;
    const uint64_t reserve = (missing < room ? missing : room) + kMargin;
    return uint64_t(vramSpaceFree()) >= reserve + bytes;
}

C3D_Tex* TextureCache::get(uint32_t index) {
    if (index < scene_->texture_count && slots_[index].loaded) return &slots_[index].tex;
    return &fallback_;
}

}  // namespace ds
