#pragma once
namespace ds::ui {
// Final software screen, after all game/GPU/save owners have shut down but before gfxExit.
// APT closure takes precedence; a new physical button press or touch dismisses the screen.
void showDonationExit3ds();
}
