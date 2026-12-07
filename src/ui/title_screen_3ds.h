#pragma once
#include "title_screen.h"
#include "gameplay/progression/character_creation.h"
namespace ds { class Renderer; }
namespace ds::app { class InputDevices; }
namespace ds::ui {
class UiRenderer3ds;
// Uses the existing renderer context. No map resources or gameplay progression are loaded yet.
// Releases title GPU resources after waitIdle before returning, including on errors/suspend exit.
TitleAction runTitleScreen3ds(Renderer& renderer, UiRenderer3ds& ui, const char* data_root,
    const char* save_dir, TitleOptions* options, float autoexit, char* error, size_t error_capacity, gameplay::CharacterDraft* draft=nullptr, app::InputDevices* devices=nullptr);
}
