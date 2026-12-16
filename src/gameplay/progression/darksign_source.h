// Darksign numeric source bindings (hand-written; checked against the extracted GameParam).
//   EquipParamGoods 117: refId 3226 (refCategory 2), goodsUseAnim 6 and opmeMenuType 1 as Homeward Bone
//   330, isConsume 0, maxNum 1. SpEffectParam 3226: stateInfo 16 (return to the last bonfire, as 3220),
//   clearSoul 1 (all souls lost), heroPointDamage 99 (all Humanity lost). No bloodstain is described.
// The use clip, its TAE65 commit and the destination rule are Homeward Bone's (homeward_source).
#pragma once
#include <cstdint>
namespace ds::gameplay::darksign_source {
inline constexpr uint32_t kGoods=117, kEffect=3226;
} // namespace ds::gameplay::darksign_source
