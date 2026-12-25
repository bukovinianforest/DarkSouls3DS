#pragma once
#include "ui_draw_list.h"
#include "ui_skin.h"
#include "app/input_devices.h"
namespace ds::ui {
enum class TitleAction : uint8_t { None, NewGame, Continue, Quit, Error };
enum class TitlePage : uint8_t { Main, ConfirmNewGame, Options, Credits, Controls };
struct TitleInput {
    bool up=false, down=false, left=false, right=false, accept=false, back=false;
    bool tab_left=false, tab_right=false;
    bool touch=false; int touch_x=0, touch_y=0;
};
struct TitleOptions { bool sound=true; float ambience_gain=1.0f; };
// Fixed storage, platform independent. Save validation and file operations remain outside the view.
class TitleScreen {
public:
    TitleScreen();
    TitleScreen(const TitleScreen&) = delete;
    TitleScreen& operator=(const TitleScreen&) = delete;
    // `refusal`: why the existing save cannot be continued, shown under the menu; a static text or null.
    bool initialize(const UiSkin& skin, bool can_continue, bool existing_save, TitleOptions options, const char* refusal=nullptr);
    TitleAction update(const TitleInput& input);
    const UiDrawList& upper() const { return upper_; }
    const UiDrawList& lower() const { return lower_; }
    TitlePage page() const { return page_; }
    int selection() const { return selection_; }
    void setDeviceStatus(const app::DeviceStatus& status) { device_=status; }
    app::DeviceMode viewedDevice() const { return viewed_; }
    unsigned controlsPage() const { return controls_page_; }
    TitleOptions options() const { return options_; }
    bool canContinue() const { return can_continue_; }
private:
    void rebuild();
    void controls();
    app::DeviceStatus device_{};
    app::DeviceMode viewed_=app::DeviceMode::Old;
    unsigned controls_page_=0;
    void line(int y,const char* text,uint32_t color,bool small=false);
    const UiSkin* skin_=nullptr;
    int logo_=-1,cursor_=-1,selection_=0;
    bool can_continue_=false,existing_save_=false;
    const char* refusal_=nullptr;
    TitleOptions options_{};
    TitlePage page_=TitlePage::Main;
    UiDrawList upper_,lower_;
    DrawCmd upper_cmds_[384]{},lower_cmds_[96]{};
    char upper_text_[512]{},lower_text_[1536]{};
    HitRegion upper_hits_[1]{},lower_hits_[16]{};
};
} // namespace ds::ui
