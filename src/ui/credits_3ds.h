#pragma once
namespace ds::ui {
// The closing credits after an ending, until they are over or a button is pressed. Call it with the renderer closed and
// the data still readable (RomFS); without ui/credits it returns at once.
void showCredits3ds(const char* data_root,bool sound);
} // namespace ds::ui
