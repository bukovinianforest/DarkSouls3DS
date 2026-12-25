// Gameplay -> UI snapshots. The UI never keeps its own inventory: these functions read the game's
// state (ProgressionState, CharacterController values, the boss controller's bar) and fill the
// fixed snapshot structs. Fields the game does not have stay unsupported (docs/UI_INTEGRATION.md).
#pragma once

#include "../gameplay/character/character_controller.h"
#include "../gameplay/progression/progression_state.h"
#include "../gameplay/progression/bonfire_menu.h"
#include "ui_types.h"

namespace ds::ui {

// Goods held in ProgressionState (via its snapshot(); goods 2010 = the Dungeon Cell Key).
void inventoryFromProgression(const gameplay::ProgressionState& state, InventorySnapshot* out);

// What CharacterController reports. The controller may retain a source stamina debt below zero;
// presentation clamps its meter to 0..100 without changing the authoritative resource.
struct PlayerVitals {
    uint32_t souls = 0;
    float health = 0, health_max = 100;
    float stamina = 0, stamina_max = 100;
    gameplay::CharacterState state = gameplay::CharacterState::Idle;
    bool guarding = false;
    bool locked_on = false;
    const char* context_hint = nullptr;  // the prompt the game shows now ("A: Open door"), or nullptr
    const char* location = nullptr;      // map id
    uint32_t humanity = 0;
    uint32_t action_clip = 0;
    bool form_supported=false, human=false;
};
LevelUpSnapshot levelUpPreview(const gameplay::LevelUpService& service,const gameplay::ProgressionState& state,
                               bool two_hand=false,float current_health=-1.0f);
PlayerStatusSnapshot playerStatus(const PlayerVitals& vitals);
// The part of a list the lower screen shows: the selected row in the middle where the ends allow it. The rows are empty.
ServiceSnapshot serviceWindow(const char* title,unsigned cursor,unsigned total);
ServiceSnapshot improveService(const gameplay::ImproveMenu& menu,const gameplay::ProgressionState& state);
DialogueSnapshot improveDialogue(const gameplay::ImproveMenu& menu,const gameplay::ProgressionState& state);  // yes or no
ServiceSnapshot bonfireService(const gameplay::BonfireMenu& menu,const gameplay::ProgressionState& state); // the lists
DialogueSnapshot bonfireDialogue(const gameplay::BonfireMenu& menu,const gameplay::ProgressionState& state);

// The current game's equipment: the right hand holds the weapon it draws (known by model name
// only, e.g. "WP_A_0204"); there are no other slots or quick items yet.
EquipmentSnapshot currentGameEquipment(const char* right_hand_model);
void equipmentDetails(EquipmentSnapshot*,const gameplay::ProgressionState&,const gameplay::ProgressionState* preview=nullptr,bool two_hand=false,float current_health=-1.0f,int focused_slot=-1);
EquipmentSnapshot equipmentFromProgression(const gameplay::ProgressionState& state);

// Boss bar (AsylumDemonController::healthBarVisible() / hp() / maxHp()).
void setBossBar(HudState* hud, bool visible, const char* name, float hp, float hp_max);
void setSecondBossBar(HudState* hud, bool visible, const char* name, float hp, float hp_max);

}  // namespace ds::ui
