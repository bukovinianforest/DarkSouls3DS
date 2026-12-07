// HID keys and the touch screen -> UIInput. Platform independent: the HID bit values are libctru's
// (KEY_A = bit 0 ...; ui_renderer_3ds.cpp checks them against <3ds.h>).
#pragma once

#include <cstdint>

#include "ui_types.h"

namespace ds::ui {

namespace hid {
constexpr uint32_t kA = 1u << 0, kB = 1u << 1, kSelect = 1u << 2, kStart = 1u << 3;
constexpr uint32_t kDRight = 1u << 4, kDLeft = 1u << 5, kDUp = 1u << 6, kDDown = 1u << 7;
constexpr uint32_t kR = 1u << 8, kL = 1u << 9, kX = 1u << 10, kY = 1u << 11;
constexpr uint32_t kZL = 1u << 14, kZR = 1u << 15, kTouch = 1u << 20;
}  // namespace hid

// Which HID keys produce which UI buttons. 0 = unbound. `menu` is unbound by default: the game uses
// START for pause, so the integration decides (docs/UI_INTEGRATION.md); the demo binds START.
struct UiKeyBindings {
    uint32_t up = hid::kDUp, down = hid::kDDown, left = hid::kDLeft, right = hid::kDRight;
    uint32_t confirm = hid::kA, back = hid::kB, tab_prev = hid::kL, tab_next = hid::kR;
    uint32_t menu = 0;
};

class UiInputMapper {
public:
    // D-pad up/down/left/right repeat while held: first after `repeat_delay`, then every
    // `repeat_interval` seconds. Other buttons and touch never repeat.
    explicit UiInputMapper(const UiKeyBindings& bindings = UiKeyBindings(), float repeat_delay = 0.40f,
                           float repeat_interval = 0.10f);

    // keys_down / keys_held: hidKeysDown() / hidKeysHeld(). touch_x/y: hidTouchRead() while
    // hid::kTouch is held (ignored otherwise). Coordinates outside 0..319 x 0..239 never press.
    UIInput map(uint32_t keys_down, uint32_t keys_held, int touch_x, int touch_y, float dt);

    // HID keys bound to any of `buttons` (UiButton bits): what the gameplay must not also act on.
    uint32_t hidMask(uint32_t buttons) const;
    const UiKeyBindings& bindings() const { return bindings_; }
    void reset();

private:
    uint32_t buttonsOf(uint32_t keys) const;

    UiKeyBindings bindings_;
    float repeat_delay_, repeat_interval_;
    uint32_t repeat_button_ = 0;  // the D-pad button currently repeating
    float repeat_timer_ = 0;
    bool touch_down_ = false;     // a touch is in progress (pressed edge already reported)
};

}  // namespace ds::ui
