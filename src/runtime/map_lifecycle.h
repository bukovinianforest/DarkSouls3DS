#pragma once

namespace ds::runtime {
// This is the map owner's teardown contract, also exercised without GPU/DSP hardware.
// Hooks free only their own resources and are safe for a partially acquired session.
class MapLifecycle {
public:
    bool begin() {
        if (owned_) return false;
        owned_ = true; quiesced_ = false;
        return true;
    }
    bool owned() const { return owned_; }
    template<class Resources> void quiesce(Resources& r) {
        if (!owned_ || quiesced_) return;
        r.waitForGpu();
        r.releaseSurfaces();
        quiesced_ = true;
    }
    template<class Resources> void shutdown(Resources& r) {
        if (!owned_) return;
        quiesce(r);
        r.closeMusic();
        r.closeAmbience();
        r.closeSound();
        r.releaseCinematics();
        r.releaseActors();
        r.releaseLighting();
        r.releaseFrameDiagnostics();
        r.closeScene();      // Scene cancels/waits for its pending reader job.
        r.stopReader();
        r.detachSpatial();  // Queries borrow collision data.
        r.releaseCollision();
        r.unbindRenderer();
        owned_ = quiesced_ = false;
    }
private:
    bool owned_ = false, quiesced_ = false;
};
} // namespace ds::runtime
