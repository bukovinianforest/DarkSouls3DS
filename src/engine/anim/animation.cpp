#include "animation.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>

#include "pose_kernels.h"
#include "../core/finite.h"

namespace ds {

namespace {

constexpr uint32_t kMaxClipEvents = 4096;  // events per clip that are tracked (DS1 clips: < 50)
constexpr uint16_t kClipLevel = 0xFFFF;

// Event interval as delivered: [max(start, 0), min(max(end, start), duration)); events starting after
// the clip end (or with a non-finite start) are never delivered.
inline bool reachable(const dsf::TaeEvent& e, float duration) { return isFinite(e.start) && e.start <= duration; }
inline float effStart(const dsf::TaeEvent& e) { return e.start > 0.0f ? e.start : 0.0f; }
inline float effEnd(const dsf::TaeEvent& e, float duration) {
    float s = effStart(e);
    float end = isFinite(e.end) ? e.end : duration;
    if (end < s) end = s;
    return end < duration ? end : duration;
}

inline bool activeAt(const dsf::TaeEvent& e, float duration, float t) {
    return reachable(e, duration) && effStart(e) <= t && t < effEnd(e, duration);
}

constexpr uint32_t kMaxWraps = 2;  // full loops delivered per update; whole extra periods are skipped

inline uint32_t clipEvents(const dsf::CharAnim& a) { return a.event_count < kMaxClipEvents ? a.event_count : kMaxClipEvents; }

// Clip time for play()/seek(): wrapped for looping clips, clamped otherwise.
inline float placeTime(float t, float duration, bool loop) {
    if (!(duration > 0)) return 0.0f;
    if (loop) {
        t = std::fmod(t, duration);
        if (t < 0) t += duration;
        return (t >= 0 && t < duration) ? t : 0.0f;
    }
    return t < 0 ? 0.0f : (t > duration ? duration : t);
}

inline float advanceSilent(float t, float d, float duration, bool loop) {
    if (!(duration > 0)) return 0.0f;
    t += d;
    if (!loop) return t > duration ? duration : t;
    if (t >= duration) t = std::fmod(t, duration);
    return (t >= 0 && t < duration) ? t : 0.0f;
}

}  // namespace

// A point on a clip's timeline where something is delivered: an event start/end or the loop point.
struct AnimationSystem::Boundary {
    float pos;       // clip seconds, 0..duration
    uint16_t event;  // event index within the clip, kClipLevel for the loop/finish marker
    uint8_t order;   // at equal positions: 0 End, 1 loop/finish marker, 2 Begin, 3 End of a zero-length event
    uint8_t kind;    // AnimEventKind (Begin, End, or ClipLooped for the marker)
};

struct AnimationSystem::Model {
    const CharacterData* data = nullptr;
    Skeleton skel;
    Boundary* bounds = nullptr;      // per clip, sorted by (position, order, event)
    uint32_t* clip_first = nullptr;  // anim_count + 1 offsets into `bounds`
    void* block = nullptr;
};

struct AnimationSystem::Instance {
    uint16_t gen = 1;
    bool live = false;
    int16_t model = -1;
    AnimState st = AnimState::Stopped;
    int16_t clip = -1;
    bool loop = false;
    float speed = 1.0f;
    float time = 0.0f;
    // crossfade source: a clip that keeps moving silently, or a frozen pose (fade during a fade)
    int16_t from_clip = -1;
    bool from_loop = false;
    bool from_frozen = false;
    float from_time = 0.0f, from_speed = 0.0f;
    float fade_elapsed = 0.0f, fade_len = 0.0f;  // fade_len 0 = no crossfade
    // level of detail
    int8_t forced_lod = -1;
    uint8_t lod = 0;
    bool pose_valid = false;
    bool dirty = true;   // state changed since the last sample
    bool stale = false;  // samples skipped while invisible
    Mat34* model_m = nullptr;
    Mat34* skin = nullptr;
    LocalTq* frozen = nullptr;
    void* block = nullptr;
};

bool AnimationSystem::init(const AnimSystemConfig& cfg) {
    shutdown();
    if (cfg.max_instances == 0 || cfg.max_instances > handle_slots::kMaxSlots || cfg.max_models == 0 || cfg.max_models > 256 ||
        cfg.event_capacity == 0)
        return false;
    cfg_ = cfg;
    for (auto& iv : cfg_.lod.interval) iv = iv ? iv : 1;
    if (!(cfg_.lod.hysteresis >= 0.0f && cfg_.lod.hysteresis < 0.9f)) cfg_.lod.hysteresis = 0.0f;
    slots_ = static_cast<Instance*>(malloc(sizeof(Instance) * cfg_.max_instances));
    models_ = static_cast<Model*>(malloc(sizeof(Model) * cfg_.max_models));
    events_ = static_cast<AnimEvent*>(malloc(sizeof(AnimEvent) * cfg_.event_capacity));
    if (!slots_ || !models_ || !events_) {
        free(slots_);
        free(models_);
        free(events_);
        slots_ = nullptr;
        models_ = nullptr;
        events_ = nullptr;
        return false;
    }
    for (uint32_t i = 0; i < cfg_.max_instances; i++) new (&slots_[i]) Instance();
    for (uint32_t i = 0; i < cfg_.max_models; i++) new (&models_[i]) Model();
    ev_head_ = ev_count_ = 0;
    frame_ = 0;
    stats_ = AnimStats();
    return true;
}

void AnimationSystem::shutdown() {
    if (slots_)
        for (uint32_t i = 0; i < cfg_.max_instances; i++) free(slots_[i].block);
    if (models_)
        for (uint32_t i = 0; i < cfg_.max_models; i++) {
            freeSkeleton(&models_[i].skel);
            free(models_[i].block);
        }
    free(slots_);
    free(models_);
    free(events_);
    free(scratch_);
    slots_ = nullptr;
    models_ = nullptr;
    events_ = nullptr;
    scratch_ = nullptr;
    scratch_tracks_ = 0;
    ev_head_ = ev_count_ = 0;
    stats_ = AnimStats();
}

bool AnimationSystem::ensureScratch(uint32_t tracks) {
    if (tracks <= scratch_tracks_) return true;
    auto* s = static_cast<LocalTq*>(malloc(sizeof(LocalTq) * tracks * 3));
    if (!s) return false;
    free(scratch_);
    scratch_ = s;
    scratch_tracks_ = tracks;
    return true;
}

AnimMemory AnimationSystem::memory() const {
    AnimMemory out;
    if(slots_)out.registry_bytes+=sizeof(Instance)*cfg_.max_instances;
    if(models_)out.registry_bytes+=sizeof(Model)*cfg_.max_models;
    if(events_)out.event_bytes=sizeof(AnimEvent)*cfg_.event_capacity;
    if(scratch_)out.scratch_bytes=sizeof(LocalTq)*scratch_tracks_*3;
    if(models_)for(uint32_t i=0;i<cfg_.max_models;++i) {
        const auto& m=models_[i];if(!m.data)continue;
        ++out.models;
        if(m.skel.block)out.skeleton_bytes+=(sizeof(Mat34)*2+sizeof(int16_t)*2+1)*m.skel.bone_count;
        if(m.block) {
            uint32_t boundaries=0;
            for(uint32_t a=0;a<m.data->anim_count;++a)boundaries+=clipEvents(m.data->anims[a])*2+1;
            out.boundary_bytes+=((sizeof(uint32_t)*(m.data->anim_count+1)+3)&~size_t(3))+
                sizeof(Boundary)*(boundaries?boundaries:1);
        }
    }
    if(slots_)for(uint32_t i=0;i<cfg_.max_instances;++i) {
        const auto& s=slots_[i];if(!s.live || !s.block)continue;
        ++out.instances;const auto& skeleton=models_[s.model].skel;
        out.pose_bytes+=sizeof(Mat34)*skeleton.bone_count*2+
            sizeof(LocalTq)*(skeleton.track_count?skeleton.track_count:1);
    }
    return out;
}

// --- models -------------------------------------------------------------------------------------

int AnimationSystem::registerModel(const CharacterData* data) {
    if (!slots_ || !data || !data->info || !data->bone_count) return -1;
    for (uint32_t m = 0; m < cfg_.max_models; m++) {
        if (models_[m].data) continue;
        // Boundary table: per clip every event start/end plus the loop point, sorted once here so
        // update() only walks it.
        uint32_t total = 0;
        for (uint32_t a = 0; a < data->anim_count; a++) total += clipEvents(data->anims[a]) * 2 + 1;
        size_t offs_bytes = (sizeof(uint32_t) * (data->anim_count + 1) + 3) & ~size_t(3);
        auto* block = static_cast<uint8_t*>(malloc(offs_bytes + sizeof(Boundary) * (total ? total : 1)));
        Skeleton s;
        if (!block || !buildSkeleton(*data, &s) || !ensureScratch(s.track_count ? s.track_count : 1)) {
            free(block);
            freeSkeleton(&s);
            return -1;
        }
        Model& md = models_[m];
        md.block = block;
        md.clip_first = reinterpret_cast<uint32_t*>(block);
        md.bounds = reinterpret_cast<Boundary*>(block + offs_bytes);
        uint32_t n = 0;
        for (uint32_t a = 0; a < data->anim_count; a++) {
            const dsf::CharAnim& clip = data->anims[a];
            const float D = clip.duration > 0 ? clip.duration : 0.0f;
            md.clip_first[a] = n;
            uint32_t first = n;
            const dsf::TaeEvent* evs = characterClipEvents(*data, a);
            for (uint32_t k = 0; k < clipEvents(clip); k++) {
                const dsf::TaeEvent& e = evs[k];
                if (!reachable(e, D)) continue;
                float start = effStart(e), end = effEnd(e, D);
                md.bounds[n++] = Boundary{start, uint16_t(k), 2, uint8_t(AnimEventKind::Begin)};
                md.bounds[n++] = Boundary{end, uint16_t(k), uint8_t(end > start ? 0 : 3), uint8_t(AnimEventKind::End)};
            }
            md.bounds[n++] = Boundary{D, kClipLevel, 1, uint8_t(AnimEventKind::ClipLooped)};
            for (uint32_t i = first + 1; i < n; i++) {  // insertion sort: stable and tiny
                Boundary x = md.bounds[i];
                uint32_t j = i;
                for (; j > first; j--) {
                    const Boundary& y = md.bounds[j - 1];
                    if (!(x.pos < y.pos || (x.pos == y.pos && (x.order < y.order || (x.order == y.order && x.event < y.event)))))
                        break;
                    md.bounds[j] = y;
                }
                md.bounds[j] = x;
            }
        }
        md.clip_first[data->anim_count] = n;
        md.data = data;
        md.skel = s;
        return int(m);
    }
    return -1;
}

void AnimationSystem::unregisterModel(int model) {
    if (!modelValid(model)) return;
    for (uint32_t i = 0; i < cfg_.max_instances; i++)
        if (slots_[i].live && slots_[i].model == model) destroy(handleOf(i));
    freeSkeleton(&models_[model].skel);
    free(models_[model].block);
    models_[model] = Model();
}

bool AnimationSystem::modelValid(int model) const {
    return models_ && model >= 0 && uint32_t(model) < cfg_.max_models && models_[model].data;
}

uint32_t AnimationSystem::clipCount(int model) const { return modelValid(model) ? models_[model].data->anim_count : 0; }

int AnimationSystem::findClip(int model, uint32_t clip_id) const {
    if (!modelValid(model)) return -1;
    const CharacterData& c = *models_[model].data;
    for (uint32_t i = 0; i < c.anim_count; i++)
        if (c.anims[i].id == clip_id) return int(i);
    return -1;
}

bool AnimationSystem::clipInfo(int model, int clip, AnimClipInfo* out) const {
    if (!modelValid(model) || clip < 0 || uint32_t(clip) >= models_[model].data->anim_count) return false;
    const dsf::CharAnim& a = models_[model].data->anims[clip];
    out->id = a.id;
    out->duration = a.duration;
    out->fps = a.fps;
    out->frames = a.frame_count;
    out->looping = (a.flags & dsf::kAnimLooping) != 0;
    out->event_count = clipEvents(a);
    return true;
}

uint32_t AnimationSystem::boneCount(int model) const { return modelValid(model) ? models_[model].skel.bone_count : 0; }

int AnimationSystem::findBone(int model, const char* name) const {
    if (!modelValid(model) || !name) return -1;
    const CharacterData& c = *models_[model].data;
    for (uint32_t i = 0; i < c.bone_count; i++)
        if (!strncmp(c.bones[i].name, name, sizeof(c.bones[i].name))) return int(i);
    return -1;
}

bool AnimationSystem::boneParent(int model, int bone, int* parent) const {
    if (!modelValid(model) || bone < 0 || uint32_t(bone) >= models_[model].skel.bone_count) return false;
    *parent = models_[model].skel.parent[bone];
    return true;
}

bool AnimationSystem::trackBone(int model, int bone) {
    if (!modelValid(model) || bone < 0 || uint32_t(bone) >= models_[model].skel.bone_count) return false;
    if (ds::trackBone(&models_[model].skel, uint32_t(bone)) == 0) return true;
    // Newly evaluated bones have no matrices yet: refresh existing poses now.
    for (uint32_t i = 0; i < cfg_.max_instances; i++)
        if (slots_[i].live && slots_[i].model == model && slots_[i].pose_valid) sample(i);
    return true;
}

bool AnimationSystem::rootMotion(int model, int clip, float t0, float t1, Vec3* delta, float* yaw_delta) const {
    if (!modelValid(model) || clip < 0) return false;
    return rootMotionDelta(*models_[model].data, uint32_t(clip), t0, t1, delta, yaw_delta);
}

const CharacterData* AnimationSystem::modelData(int model) const { return modelValid(model) ? models_[model].data : nullptr; }

// --- instances ----------------------------------------------------------------------------------

AnimHandle AnimationSystem::handleOf(uint32_t slot) const {
    return handle_slots::handleOf<AnimHandle>(slots_, slot);
}

AnimationSystem::Instance* AnimationSystem::get(AnimHandle h) {
    return const_cast<Instance*>(static_cast<const AnimationSystem*>(this)->get(h));
}

const AnimationSystem::Instance* AnimationSystem::get(AnimHandle h) const {
    return handle_slots::find(static_cast<const Instance*>(slots_), cfg_.max_instances, h);
}

AnimHandle AnimationSystem::create(int model) {
    if (!modelValid(model)) return AnimHandle();
    const Skeleton& s = models_[model].skel;
    for (uint32_t i = 0; i < cfg_.max_instances; i++) {
        Instance& in = slots_[i];
        if (in.live) continue;
        size_t mats = sizeof(Mat34) * s.bone_count;
        auto* block = static_cast<uint8_t*>(malloc(mats * 2 + sizeof(LocalTq) * (s.track_count ? s.track_count : 1)));
        if (!block) return AnimHandle();
        handle_slots::acquire(in);
        in.model = int16_t(model);
        in.block = block;
        in.model_m = reinterpret_cast<Mat34*>(block);
        in.skin = in.model_m + s.bone_count;
        in.frozen = reinterpret_cast<LocalTq*>(block + mats * 2);
        stats_.instances++;
        return handleOf(i);
    }
    return AnimHandle();
}

void AnimationSystem::destroy(AnimHandle h) {
    Instance* in = get(h);
    if (!in) return;
    uint32_t slot = handle_slots::slotOf(h.id);
    endActive(slot, kAnimEvInterrupted);
    free(in->block);
    handle_slots::release(*in);
    stats_.instances--;
}

bool AnimationSystem::valid(AnimHandle h) const { return get(h) != nullptr; }

int AnimationSystem::modelOf(AnimHandle h) const {
    const Instance* in = get(h);
    return in ? in->model : -1;
}

// --- events -------------------------------------------------------------------------------------

void AnimationSystem::push(const AnimEvent& e) {
    if (ev_count_ == cfg_.event_capacity) {
        stats_.dropped++;
        return;
    }
    events_[(ev_head_ + ev_count_) % cfg_.event_capacity] = e;
    ev_count_++;
    stats_.events++;
}

uint32_t AnimationSystem::takeEvents(AnimEvent* out, uint32_t max) {
    uint32_t n = 0;
    while (n < max && ev_count_) {
        out[n++] = events_[ev_head_];
        ev_head_ = (ev_head_ + 1) % cfg_.event_capacity;
        ev_count_--;
    }
    return n;
}

void AnimationSystem::makeEvent(AnimEvent* e, uint32_t slot, int clip, int ev, AnimEventKind kind, uint8_t flags,
                                uint16_t count) const {
    const Instance& in = slots_[slot];
    const CharacterData& c = *models_[in.model].data;
    const dsf::CharAnim& a = c.anims[clip];
    *e = AnimEvent();
    e->instance = handleOf(slot);
    e->clip_id = a.id;
    e->clip = int16_t(clip);
    e->event = int16_t(ev);
    e->kind = kind;
    e->flags = flags;
    e->count = count;
    if (ev >= 0) {
        const dsf::TaeEvent& t = characterClipEvents(c, uint32_t(clip))[ev];
        e->type = t.type;
        e->start = effStart(t);
        e->end = effEnd(t, a.duration);
        e->param_size = t.param_size;
        e->payload_size = uint8_t(t.param_size < sizeof(t.params) ? t.param_size : sizeof(t.params));
        memcpy(e->payload, t.params, e->payload_size);
    } else {
        e->start = e->end = a.duration;
    }
}

void AnimationSystem::endActive(uint32_t slot, uint8_t flags) {
    const Instance& in = slots_[slot];
    if (in.clip < 0 || in.st == AnimState::Stopped) return;
    const CharacterData& c = *models_[in.model].data;
    const dsf::CharAnim& a = c.anims[in.clip];
    const dsf::TaeEvent* evs = characterClipEvents(c, uint32_t(in.clip));
    for (uint32_t k = 0; k < clipEvents(a); k++)
        if (activeAt(evs[k], a.duration, in.time)) {
            AnimEvent e;
            makeEvent(&e, slot, in.clip, int(k), AnimEventKind::End, flags, 1);
            push(e);
        }
}

void AnimationSystem::beginActive(uint32_t slot, uint8_t flags) {
    const Instance& in = slots_[slot];
    if (in.clip < 0 || in.st == AnimState::Stopped) return;
    const CharacterData& c = *models_[in.model].data;
    const dsf::CharAnim& a = c.anims[in.clip];
    const dsf::TaeEvent* evs = characterClipEvents(c, uint32_t(in.clip));
    for (uint32_t k = 0; k < clipEvents(a); k++)
        if (activeAt(evs[k], a.duration, in.time)) {
            AnimEvent e;
            makeEvent(&e, slot, in.clip, int(k), AnimEventKind::Begin, flags, 1);
            push(e);
        }
}

uint32_t AnimationSystem::activeEvents(AnimHandle h, AnimEvent* out, uint32_t max) const {
    const Instance* in = get(h);
    if (!in || in->clip < 0 || in->st == AnimState::Stopped) return 0;
    uint32_t slot = handle_slots::slotOf(h.id);
    const CharacterData& c = *models_[in->model].data;
    const dsf::CharAnim& a = c.anims[in->clip];
    uint32_t n = 0;
    const dsf::TaeEvent* evs = characterClipEvents(c, uint32_t(in->clip));
    for (uint32_t k = 0; k < clipEvents(a) && n < max; k++)
        if (activeAt(evs[k], a.duration, in->time))
            makeEvent(&out[n++], slot, in->clip, int(k), AnimEventKind::Begin, 0, 1);
    return n;
}

// Advances the primary clock of a playing instance by `d` clip seconds and queues, in timeline
// order, every boundary crossed in (T0, T0 + d]. A looping clip is an endless repetition of
// [0, duration); if one step wraps more than kMaxWraps times, whole periods in the middle are
// skipped (each period begins and ends every event once, so skipping keeps Begin/End strictly
// alternating) and the first ClipLooped record carries the skipped loops in `count` with
// kAnimEvSkipped.
void AnimationSystem::advanceMain(uint32_t slot, float d) {
    Instance& in = slots_[slot];
    const Model& m = models_[in.model];
    const dsf::CharAnim& a = m.data->anims[in.clip];
    const float D = a.duration;
    const Boundary* B = m.bounds + m.clip_first[in.clip];
    const uint32_t nb = m.clip_first[in.clip + 1] - m.clip_first[in.clip];
    const float T0 = in.time;
    auto emit = [&](const Boundary& b, AnimEventKind kind, uint8_t flags, uint32_t count) {
        AnimEvent e;
        makeEvent(&e, slot, in.clip, b.event == kClipLevel ? -1 : int(b.event), kind, flags,
                  uint16_t(count > 65535 ? 65535 : count));
        push(e);
    };
    const Boundary marker{D > 0 ? D : 0.0f, kClipLevel, 1, uint8_t(AnimEventKind::ClipLooped)};
    if (!(D > 0)) {  // single-frame clip: nothing to cross
        if (!in.loop) {
            in.st = AnimState::Finished;
            emit(marker, AnimEventKind::ClipFinished, 0, 1);
        }
        return;
    }
    if (!in.loop) {
        float T1 = T0 + d;
        bool finish = !(T1 < D);
        if (finish) T1 = D;
        for (uint32_t i = 0; i < nb; i++) {
            const Boundary& b = B[i];
            if (b.pos <= T0) continue;
            if (b.pos > T1) break;
            if (b.event == kClipLevel) emit(b, AnimEventKind::ClipFinished, 0, 1);  // only reached when finishing
            else emit(b, AnimEventKind(b.kind), 0, 1);
        }
        if (finish && !(T0 < D)) emit(marker, AnimEventKind::ClipFinished, 0, 1);  // started at the end
        if (finish) in.st = AnimState::Finished;
        in.time = T1;
        return;
    }
    // Looping: split the step into the rest of the current loop, whole loops, and the final part.
    // Crossing tests use the same float comparisons as activeAt() on the stored clip time, so the
    // delivered state always matches activeEvents().
    double t1 = double(T0) + double(d);
    double wraps = std::floor(t1 / double(D));
    float tf = float(t1 - wraps * double(D));
    if (!(tf >= 0.0f)) tf = 0.0f;
    if (!(tf < D)) {
        tf = 0.0f;
        wraps += 1.0;
    }
    if (wraps < 1.0) {
        for (uint32_t i = 0; i < nb && B[i].pos <= tf; i++)
            if (B[i].pos > T0) emit(B[i], AnimEventKind(B[i].kind), 0, 1);
        in.time = tf;
        return;
    }
    double full = wraps - 1.0;  // complete loops between the first and the last wrap
    double delivered = full < double(kMaxWraps - 1) ? full : double(kMaxWraps - 1);
    double skipped = full - delivered;
    auto loopPass = [&](float from, bool inclusive, float to, uint32_t looped_count, uint8_t looped_flags) {
        for (uint32_t i = 0; i < nb && B[i].pos <= to; i++) {
            const Boundary& b = B[i];
            if (inclusive ? b.pos < from : b.pos <= from) continue;
            if (b.event == kClipLevel) emit(b, AnimEventKind::ClipLooped, looped_flags, looped_count);
            else emit(b, AnimEventKind(b.kind), 0, 1);
        }
    };
    uint32_t first_count = skipped > 65534.0 ? 65535u : uint32_t(skipped) + 1;
    loopPass(T0, false, D, first_count, skipped > 0 ? kAnimEvSkipped : 0);  // (T0, D] incl. the wrap
    for (double j = 0; j < delivered; j += 1.0) loopPass(0.0f, true, D, 1, 0);  // [0, D]
    // final part [0, tf]: the loop marker at D is beyond tf
    for (uint32_t i = 0; i < nb && B[i].pos <= tf; i++)
        if (B[i].event != kClipLevel) emit(B[i], AnimEventKind(B[i].kind), 0, 1);
    in.time = tf;
}

// --- playback control ---------------------------------------------------------------------------

bool AnimationSystem::play(AnimHandle h, int clip, const AnimPlayParams& p) {
    Instance* in = get(h);
    if (!in) return false;
    const CharacterData& c = *models_[in->model].data;
    if (clip < 0 || uint32_t(clip) >= c.anim_count || !isFinite(p.speed) || p.speed < 0 || !isFinite(p.start_time) ||
        !isFinite(p.fade))
        return false;
    const dsf::CharAnim& a = c.anims[clip];
    bool loop = p.loop == AnimLoop::Loop || (p.loop == AnimLoop::ClipDefault && (a.flags & dsf::kAnimLooping));
    float fade = p.fade > 0 ? (p.fade < kMaxFade ? p.fade : kMaxFade) : 0.0f;
    uint32_t slot = handle_slots::slotOf(h.id);
    endActive(slot, kAnimEvInterrupted);
    if (fade > 0 && in->pose_valid) {
        if (in->fade_len > 0) {
            blendInto(slot, in->frozen);  // fade from wherever the running crossfade is now
            in->from_frozen = true;
            in->from_clip = -1;
        } else if (in->clip >= 0) {
            in->from_clip = in->clip;
            in->from_time = in->time;
            in->from_loop = in->loop;
            in->from_speed = in->st == AnimState::Playing ? in->speed : 0.0f;
            in->from_frozen = false;
        } else {
            bindLocals(c, in->frozen);
            in->from_frozen = true;
            in->from_clip = -1;
        }
        in->fade_elapsed = 0.0f;
        in->fade_len = fade;
    } else {
        in->fade_len = 0.0f;
        in->from_clip = -1;
        in->from_frozen = false;
    }
    in->clip = int16_t(clip);
    in->loop = loop;
    in->speed = p.speed < kMaxSpeed ? p.speed : kMaxSpeed;
    in->time = placeTime(p.start_time, a.duration, loop);
    in->st = AnimState::Playing;
    in->dirty = true;
    beginActive(slot, kAnimEvStarted);
    return true;
}

bool AnimationSystem::pause(AnimHandle h) {
    Instance* in = get(h);
    if (!in || (in->st != AnimState::Playing && in->st != AnimState::Paused)) return false;
    in->st = AnimState::Paused;
    return true;
}

bool AnimationSystem::resume(AnimHandle h) {
    Instance* in = get(h);
    if (!in || (in->st != AnimState::Playing && in->st != AnimState::Paused)) return false;
    in->st = AnimState::Playing;
    return true;
}

bool AnimationSystem::stop(AnimHandle h) {
    Instance* in = get(h);
    if (!in) return false;
    if (in->st == AnimState::Stopped) return true;
    endActive(handle_slots::slotOf(h.id), kAnimEvInterrupted);
    in->st = AnimState::Stopped;
    in->time = 0.0f;
    in->fade_len = 0.0f;
    in->from_clip = -1;
    in->from_frozen = false;
    in->dirty = true;
    return true;
}

bool AnimationSystem::seek(AnimHandle h, float time) {
    Instance* in = get(h);
    if (!in || in->clip < 0 || !isFinite(time)) return false;
    const CharacterData& c = *models_[in->model].data;
    const dsf::CharAnim& a = c.anims[in->clip];
    float t = placeTime(time, a.duration, in->loop);
    if (in->st != AnimState::Stopped) {
        uint32_t slot = handle_slots::slotOf(h.id);
        const dsf::TaeEvent* evs = characterClipEvents(c, uint32_t(in->clip));
        for (int pass = 0; pass < 2; pass++)  // all Ends first, then all Begins
            for (uint32_t k = 0; k < clipEvents(a); k++) {
                bool was = activeAt(evs[k], a.duration, in->time), now = activeAt(evs[k], a.duration, t);
                if (was == now || (pass == 0) != was) continue;
                AnimEvent e;
                makeEvent(&e, slot, in->clip, int(k), was ? AnimEventKind::End : AnimEventKind::Begin, kAnimEvSeek, 1);
                push(e);
            }
        if (in->st == AnimState::Finished && (in->loop || t < a.duration)) in->st = AnimState::Playing;
        else if (in->st == AnimState::Playing && !in->loop && a.duration > 0 && !(t < a.duration))
            in->st = AnimState::Finished;
    }
    in->time = t;
    in->dirty = true;
    return true;
}

bool AnimationSystem::setSpeed(AnimHandle h, float speed) {
    Instance* in = get(h);
    if (!in || !isFinite(speed) || speed < 0) return false;
    in->speed = speed < kMaxSpeed ? speed : kMaxSpeed;
    return true;
}

bool AnimationSystem::setLoop(AnimHandle h, bool loop) {
    Instance* in = get(h);
    if (!in) return false;
    in->loop = loop;
    return true;
}

AnimState AnimationSystem::state(AnimHandle h) const {
    const Instance* in = get(h);
    return in ? in->st : AnimState::Invalid;
}

int AnimationSystem::clip(AnimHandle h) const {
    const Instance* in = get(h);
    return in ? in->clip : -1;
}

float AnimationSystem::time(AnimHandle h) const {
    const Instance* in = get(h);
    return in ? in->time : 0.0f;
}

float AnimationSystem::normalizedTime(AnimHandle h) const {
    const Instance* in = get(h);
    if (!in || in->clip < 0) return 0.0f;
    float d = models_[in->model].data->anims[in->clip].duration;
    return d > 0 ? in->time / d : 0.0f;
}

bool AnimationSystem::finished(AnimHandle h) const { return state(h) == AnimState::Finished; }

float AnimationSystem::speed(AnimHandle h) const {
    const Instance* in = get(h);
    return in ? in->speed : 0.0f;
}

bool AnimationSystem::looping(AnimHandle h) const {
    const Instance* in = get(h);
    return in && in->loop;
}

bool AnimationSystem::fading(AnimHandle h) const {
    const Instance* in = get(h);
    return in && in->fade_len > 0;
}

// --- level of detail ----------------------------------------------------------------------------

uint8_t AnimationSystem::autoLod(const Instance& in, bool visible, float px) const {
    if (!visible) return 3;
    if (!isFinite(px) || px < 0) px = 0;
    const AnimLodConfig& L = cfg_.lod;
    float stay = 1.0f - L.hysteresis, enter = 1.0f + L.hysteresis;
    uint8_t cur = in.lod;
    float t0 = L.lod0_px * (cur == 3 ? 1.0f : (cur == 0 ? stay : enter));
    float t1 = L.lod1_px * (cur == 3 ? 1.0f : (cur <= 1 ? stay : enter));
    return px >= t0 ? 0 : (px >= t1 ? 1 : 2);
}

void AnimationSystem::setLodInput(AnimHandle h, bool visible, float projected_px) {
    Instance* in = get(h);
    if (in) in->lod = autoLod(*in, visible, projected_px);
}

void AnimationSystem::setForcedLod(AnimHandle h, int lod) {
    Instance* in = get(h);
    if (in && lod >= -1 && lod <= 3) in->forced_lod = int8_t(lod);
}

int AnimationSystem::lod(AnimHandle h) const {
    const Instance* in = get(h);
    if (!in) return -1;
    return in->forced_lod >= 0 ? in->forced_lod : in->lod;
}

// --- per frame ----------------------------------------------------------------------------------

void AnimationSystem::update(float dt) {
    if (!slots_) return;
    if (!isFinite(dt) || dt < 0) dt = 0;
    stats_.events = 0;
    for (uint32_t i = 0; i < cfg_.max_instances; i++) {
        Instance& in = slots_[i];
        if (!in.live) continue;
        bool running = in.st == AnimState::Playing || in.st == AnimState::Finished;
        if (in.fade_len > 0 && running) {
            in.fade_elapsed += dt;
            if (!in.from_frozen && in.from_clip >= 0) {
                const dsf::CharAnim& fa = models_[in.model].data->anims[in.from_clip];
                in.from_time = advanceSilent(in.from_time, dt * in.from_speed, fa.duration, in.from_loop);
            }
            if (in.fade_elapsed >= in.fade_len) {
                in.fade_len = 0.0f;
                in.from_clip = -1;
                in.from_frozen = false;
                in.dirty = true;
            }
        }
        if (in.st == AnimState::Playing && in.clip >= 0) {
            float d = dt * in.speed;
            if (d > 0) advanceMain(i, d);
        }
    }
}

// Locals of a running crossfade at the current clocks. `out` may be the instance's frozen pose
// (snapshot when a new fade starts mid-fade) but not scratch buffers 0 and 1.
void AnimationSystem::blendInto(uint32_t slot, LocalTq* out) {
    Instance& in = slots_[slot];
    const Model& m = models_[in.model];
    const CharacterData& c = *m.data;
    uint32_t nt = m.skel.track_count;
    LocalTq* a = scratch_;
    LocalTq* b = scratch_ + scratch_tracks_;
    const LocalTq* from = in.frozen;
    ClipSample cs;
    if (!in.from_frozen) {
        if (in.from_clip >= 0 && sampleClip(c, in.from_clip, in.from_time, in.from_loop, &cs)) sampleLocals(cs, nt, a);
        else bindLocals(c, a);
        from = a;
    }
    if (in.clip >= 0 && sampleClip(c, in.clip, in.time, in.loop, &cs)) sampleLocals(cs, nt, b);
    else bindLocals(c, b);
    float x = in.fade_len > 0 ? in.fade_elapsed / in.fade_len : 1.0f;
    x = x < 0 ? 0 : (x > 1 ? 1 : x);
    blendLocals(from, b, x * x * (3.0f - 2.0f * x), nt, out);
}

void AnimationSystem::sample(uint32_t slot) {
    Instance& in = slots_[slot];
    const Model& m = models_[in.model];
    if (in.fade_len > 0) {
        LocalTq* blended = scratch_ + 2 * scratch_tracks_;
        blendInto(slot, blended);
        buildPoseLocals(m.skel, blended, in.model_m, in.skin);
        stats_.blended++;
    } else {
        ClipSample cs;
        bool ok = in.clip >= 0 && sampleClip(*m.data, in.clip, in.time, in.loop, &cs);
        buildPose(m.skel, ok ? &cs : nullptr, in.model_m, in.skin);
    }
    in.pose_valid = true;
    in.dirty = false;
    in.stale = false;
    stats_.sampled++;
}

void AnimationSystem::evaluate() {
    if (!slots_) return;
    frame_++;
    stats_.sampled = stats_.blended = stats_.skipped = stats_.invisible = 0;
    memset(stats_.lod_count, 0, sizeof(stats_.lod_count));
    for (uint32_t i = 0; i < cfg_.max_instances; i++) {
        Instance& in = slots_[i];
        if (!in.live) continue;
        uint8_t lod = in.forced_lod >= 0 ? uint8_t(in.forced_lod) : in.lod;
        stats_.lod_count[lod]++;
        if (lod >= 3) {
            in.stale = true;
            stats_.invisible++;
            continue;
        }
        bool moving = (in.st == AnimState::Playing && in.speed > 0) || in.fade_len > 0;
        bool due = !in.pose_valid || in.dirty || in.stale;
        if (!due && moving) {
            uint32_t iv = cfg_.lod.interval[lod];
            due = iv <= 1 || (frame_ + i) % iv == 0;
        }
        if (!due) {
            stats_.skipped++;
            continue;
        }
        sample(i);
    }
}

bool AnimationSystem::poseValid(AnimHandle h) const {
    const Instance* in = get(h);
    return in && in->pose_valid;
}

const Mat34* AnimationSystem::skinMatrices(AnimHandle h) const {
    const Instance* in = get(h);
    return (in && in->pose_valid) ? in->skin : nullptr;
}

bool AnimationSystem::boneModelTransform(AnimHandle h, int bone, Mat34* out) const {
    const Instance* in = get(h);
    if (!in || !in->pose_valid) return false;
    const Skeleton& s = models_[in->model].skel;
    if (bone < 0 || uint32_t(bone) >= s.bone_count) return false;
    if (s.flags[bone] & kBoneEval) {
        *out = in->model_m[bone];
        return true;
    }
    // Static bones below an evaluated ancestor (e.g. FLVER dummies): compose their reference locals.
    int chain[64];
    int n = 0;
    int b = bone;
    while (b >= 0 && !(s.flags[b] & kBoneEval)) {
        if (s.track[b] >= 0 || n == 64) return false;
        chain[n++] = b;
        b = s.parent[b];
    }
    Mat34 m = b >= 0 ? in->model_m[b] : s.static_local[chain[--n]];
    while (n > 0) {
        Mat34 r;
        kernels::compose(m, s.static_local[chain[--n]], r);
        m = r;
    }
    *out = m;
    return true;
}

}  // namespace ds
