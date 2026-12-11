#pragma once

namespace ds {
// One final-pass resolve per frame: begin() arms it, finish() reports and clears it.
struct DitherFrameState {
    bool pending=false;
    void begin(){pending=true;}
    bool finish(){if(!pending)return false;pending=false;return true;}
};
} // namespace ds
