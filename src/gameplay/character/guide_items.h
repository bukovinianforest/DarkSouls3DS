#pragma once
#include "../../engine/math3d.h"
#include <cstdint>

namespace ds::gameplay::guide_items {
// Prism Stone (EquipParamGoods 370: goodsUseAnim 7, Bullet 130 -> 131 -> 132, no attack row) and Binoculars (371:
// goodsUseAnim 4, SpEffect 3240 with stateInfo 15, never consumed). Clips by chr/c0000.esd machine 1, states 13 and 5 to 7:
// the stone's one, and raise, hold (looped) and lower. The releases are their TAE65 at dummy 1.
constexpr uint32_t kPrismStone=370,kBinoculars=371;
constexpr uint8_t kStonePack=250,kLensPack=251;         // chars/c0000/wp_a<pack>.dsa (dsconv.weapon_packs.GUIDE_PACKS)
constexpr uint32_t kStoneClip=7580,kRaiseClip=7560,kHoldClip=7561,kLowerClip=7562;
constexpr float kStoneRelease=1.26666665f,kRaiseRelease=1.93333328f;
// The magnification of the original view was not found: this one is the port's own.
constexpr float kLensFov=17.f;
constexpr bool guide(uint32_t goods) { return goods==kPrismStone || goods==kBinoculars; }

// The stones that lie on the current map; the oldest makes way for a new one. The original's own limit was not found.
class PathStones {
public:
    static constexpr unsigned kMost=24;
    void add(const Vec3& at) { at_[next_]=at;next_=(next_+1)%kMost;if(count_<kMost)++count_; }
    void clear() { count_=next_=0; }
    unsigned count() const { return count_; }
    const Vec3& at(unsigned i) const { return at_[i]; }
private:
    Vec3 at_[kMost]{};
    unsigned count_=0,next_=0;
};
} // namespace ds::gameplay::guide_items
