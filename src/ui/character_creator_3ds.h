#pragma once
#include "character_creator.h"
namespace ds { class Renderer; }
namespace ds::app { class InputDevices; }
namespace ds::ui {
class UiRenderer3ds;
CreationResult runCharacterCreator3ds(Renderer&,UiRenderer3ds&,const char* root,
    gameplay::CharacterDraft* draft,float autoexit,char* error,size_t error_capacity,app::InputDevices* devices=nullptr);
}
