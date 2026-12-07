#include "ui_input.h"

namespace ds::ui {

UiInputMapper::UiInputMapper(const UiKeyBindings& bindings, float repeat_delay, float repeat_interval)
    : bindings_(bindings), repeat_delay_(repeat_delay), repeat_interval_(repeat_interval > 0.01f ? repeat_interval : 0.01f) {}

void UiInputMapper::reset() {
    repeat_button_ = 0;
    repeat_timer_ = 0;
    touch_down_ = false;
}

uint32_t UiInputMapper::buttonsOf(uint32_t keys) const {
    uint32_t b = 0;
    if (keys & bindings_.up) b |= kUiUp;
    if (keys & bindings_.down) b |= kUiDown;
    if (keys & bindings_.left) b |= kUiLeft;
    if (keys & bindings_.right) b |= kUiRight;
    if (keys & bindings_.confirm) b |= kUiConfirm;
    if (keys & bindings_.back) b |= kUiBack;
    if (keys & bindings_.tab_prev) b |= kUiTabPrev;
    if (keys & bindings_.tab_next) b |= kUiTabNext;
    if (keys & bindings_.menu) b |= kUiMenu;
    return b;
}

uint32_t UiInputMapper::hidMask(uint32_t buttons) const {
    uint32_t keys = 0;
    if (buttons & kUiUp) keys |= bindings_.up;
    if (buttons & kUiDown) keys |= bindings_.down;
    if (buttons & kUiLeft) keys |= bindings_.left;
    if (buttons & kUiRight) keys |= bindings_.right;
    if (buttons & kUiConfirm) keys |= bindings_.confirm;
    if (buttons & kUiBack) keys |= bindings_.back;
    if (buttons & kUiTabPrev) keys |= bindings_.tab_prev;
    if (buttons & kUiTabNext) keys |= bindings_.tab_next;
    if (buttons & kUiMenu) keys |= bindings_.menu;
    return keys;
}

UIInput UiInputMapper::map(uint32_t keys_down, uint32_t keys_held, int touch_x, int touch_y, float dt) {
    UIInput in;
    in.held = buttonsOf(keys_held);
    in.pressed = buttonsOf(keys_down);

    // D-pad auto-repeat: only the most recently pressed direction repeats, and only while held.
    constexpr uint32_t kDirections = kUiUp | kUiDown | kUiLeft | kUiRight;
    const uint32_t new_dir = in.pressed & kDirections;
    if (new_dir) {
        repeat_button_ = new_dir & (~new_dir + 1);  // lowest bit: one direction at a time
        repeat_timer_ = repeat_delay_;
    } else if (repeat_button_ && (in.held & repeat_button_)) {
        if (!(dt >= 0.0f) || dt > 1.0f) dt = 0.0f;  // NaN, negative or a long stall: no burst of repeats
        repeat_timer_ -= dt;
        if (repeat_timer_ <= 0.0f) {
            in.pressed |= repeat_button_;
            repeat_timer_ += repeat_interval_;
            if (repeat_timer_ <= 0.0f) repeat_timer_ = repeat_interval_;
        }
    } else {
        repeat_button_ = 0;
    }

    // Touch: one press per finger-down; nothing repeats while it stays down.
    const bool touching = (keys_held & hid::kTouch) != 0;
    const bool valid = touch_x >= 0 && touch_x < kBottomWidth && touch_y >= 0 && touch_y < kBottomHeight;
    if (touching) {
        in.touch_held = true;
        if (valid) {
            in.touch_x = int16_t(touch_x);
            in.touch_y = int16_t(touch_y);
        }
        if (!touch_down_) {
            touch_down_ = true;
            in.touch_pressed = valid;  // a touch that starts at an invalid position never presses
        }
    } else if (touch_down_) {
        touch_down_ = false;
        in.touch_released = true;
    }
    return in;
}

}  // namespace ds::ui
