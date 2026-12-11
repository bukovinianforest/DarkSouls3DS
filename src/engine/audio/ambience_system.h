// Ambience: the MSB's ambient sound regions (ambience.dsb) as looping streams. Each stream plays at
// most once, from the region nearest to the listener that uses it: full stereo inside the region,
// collapsing to a panned source towards its nearest point outside, fading to silence at the event's
// max distance. Platform independent; the streams are a backend's (ndsp on the 3DS, a recorder in tests).
//
//   Ndsp3dsStreamer streamer;  streamer.init(&ambience);
//   AmbienceSystem amb;  amb.init(&streamer, &ambience);
//   per frame: amb.setListener(eye, view_yaw); amb.update();   // also refills the stream buffers
#pragma once

#include <cstdint>

#include "../assets/scene_file.h"
#include "../math3d.h"

namespace ds {

class StreamBackend {
public:
    virtual ~StreamBackend() = default;
    virtual uint32_t slotCount() const = 0;
    // Plays `stream` from `first_block` on, looping until stopped.
    virtual bool start(uint32_t slot, uint32_t stream, uint32_t first_block) = 0;
    // Queue a finite intro followed by a loop. Unsupported backends fail closed. Both streams must
    // share rate, channels and ADPCM coefficients; the transition is on the DSP buffer clock.
    virtual bool startIntroLoop(uint32_t, uint32_t, uint32_t) { return false; }
    // Finite playback, including the last partial block; active stays true until the DSP drains.
    // Unsupported backends fail closed, preserving the looping contract of start().
    virtual bool startOneShot(uint32_t, uint32_t) { return false; }
    virtual bool active(uint32_t) const { return false; }
    virtual void stop(uint32_t slot) = 0;
    // channel 0 -> left, channel 0 -> right, channel 1 -> left, channel 1 -> right (mono streams: [0], [1])
    virtual void setGains(uint32_t slot, const float gains[4]) = 0;
    virtual void pump() = 0;  // refills buffers (main thread, once per frame)
};

struct AmbienceConfig {
    // 4x the effects' master: the banks' ambience volumes (0.17-0.34) were inaudible on the 3DS
    // speakers; 4x judged about right against the footsteps on the console (run 32)
    float master = 6.4f;
    float fade = 0.2f;          // fade to silence over the last fade * max_distance
    float stereo_width = 3.0f;  // metres outside a region over which the stereo bed collapses to a point
    uint32_t seed = 0x2545F491u;
};

// Emitters that can be switched off individually; emitters at an index >= this are always enabled
// (setEmitterEnabled on them is ignored).
constexpr uint32_t kMaxAmbientEmitters = 256;

// Index of the single emitter whose sound_id matches and whose name equals `name` (compared within the
// 16 name bytes); -1 if none, -2 if more than one.
int32_t findAmbientEmitter(const AmbienceData& data, uint32_t sound_id, const char* name);

class AmbienceSystem {
public:
    AmbienceSystem() = default;
    ~AmbienceSystem() { shutdown(); }
    AmbienceSystem(const AmbienceSystem&) = delete;
    AmbienceSystem& operator=(const AmbienceSystem&) = delete;

    bool init(StreamBackend* backend, const AmbienceData* data, const AmbienceConfig& cfg = AmbienceConfig());
    void shutdown();
    bool initialized() const { return backend_ != nullptr; }

    void setListener(const Vec3& position, float yaw);
    void update();

    // A disabled emitter is skipped when the loudest emitter per stream is chosen. All start enabled
    // (init() re-enables them); indices >= kMaxAmbientEmitters are always enabled.
    void setEmitterEnabled(uint32_t emitter, bool enabled);
    bool emitterEnabled(uint32_t emitter) const;

    // Distance from `p` to emitter `e`'s region (0 inside) and the region's nearest point.
    float distance(uint32_t e, const Vec3& p, Vec3* nearest = nullptr) const;
    // The four gains stream channel(s) get from emitter `e` for the current listener and, optionally,
    // its level before panning (what decides which streams get the slots); false if inaudible.
    bool gains(uint32_t e, float out[4], float* level = nullptr) const;
    int slotStream(uint32_t slot) const { return slot < kMaxSlots ? slot_stream_[slot] : -1; }  // -1 = idle
    uint32_t playing() const;
    uint32_t starts() const { return starts_; }

private:
    static constexpr uint32_t kMaxSlots = 8;
    StreamBackend* backend_ = nullptr;
    const AmbienceData* data_ = nullptr;
    AmbienceConfig cfg_;
    uint32_t slots_ = 0;
    int slot_stream_[kMaxSlots];
    Vec3 listener_;
    float yaw_ = 0;
    uint32_t rng_ = 1, starts_ = 0;
    uint32_t disabled_[kMaxAmbientEmitters / 32] = {};  // bit set = disabled
};

}  // namespace ds
