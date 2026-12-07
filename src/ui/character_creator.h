#pragma once
#include "title_screen.h"
#include "gameplay/progression/character_creation.h"
namespace ds::ui {
enum class CreationResult { Editing, Cancel, Confirm, Error, Quit };
class CharacterCreator {
public:
    CharacterCreator();
    bool setSkin(const UiSkin& skin);
    CreationResult update(const TitleInput& input);
    void rotate(float delta);
    void error(const char* text);
    const gameplay::CharacterDraft& draft() const { return draft_; }
    const UiDrawList& upper() const { return upper_; }
    const UiDrawList& lower() const { return lower_; }
    bool closeup() const { return closeup_; }
    bool helmet() const { return helmet_; }
    float yaw() const { return yaw_; }
    unsigned page() const { return page_; }
    bool keyboard() const { return keyboard_; }
private:
    void rebuild();
    unsigned rows() const;
    CreationResult activate(int command);
    void page(unsigned p);
    gameplay::CharacterDraft draft_{};
    const UiSkin* skin_=nullptr;
    UiDrawList upper_,lower_;
    DrawCmd top_cmds_[24]{},bottom_cmds_[192]{};
    char top_text_[256]{},bottom_text_[2048]{};
    HitRegion top_hits_[1]{},bottom_hits_[64]{};
    unsigned page_=0,selection_=0,gift_=0,key_=0;
    bool face_menu_=false;uint16_t previous_face_=1000;
    bool keyboard_=false,upper_case_=true,closeup_=false,helmet_=true;
    float yaw_=0;
    char error_[96]{};
};
}
