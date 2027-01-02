#include "ui/ui_system.h"
#include "ui/ui_skin.h"
#include <cstdio>
using namespace ds::ui;
static int failures=0;
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);++failures;}} while(0)
static void key(DualScreenUI& ui,uint32_t key){UIInput in{};in.pressed=in.held=key;ui.update(in,.016f);ui.update({},.016f);}
static bool tap(DualScreenUI& ui,HitKind kind,unsigned index=0){
    const auto& list=ui.lowerScreen();
    for(unsigned i=0;i<list.hitCount();++i){const auto h=list.hitAt(i);if(h.kind==kind&&h.index==index){
        UIInput in{};in.touch_pressed=true;in.touch_x=h.x+h.w/2;in.touch_y=h.y+h.h/2;
        ui.update(in,.016f);ui.update({},.016f);return true;
    }}return false;
}
static void checkMenu(const UiSkin* skin,HudLayout layout){
    DualScreenUI ui;UiConfig config;config.skin=skin;config.hud_layout=layout;CHECK(ui.initialize(config));
    const auto allocated=ui.stats().allocated_bytes;
    CHECK(tap(ui,HitKind::OpenMenu,3));CHECK(ui.screen()==UiScreen::System);
    // The new fourth tab and close control stay on-screen, without overlapping.
    const auto& list=ui.lowerScreen();
    for(unsigned i=0;i<list.hitCount();++i){const auto& a=list.hitAt(i);CHECK(a.x>=0&&a.y>=0&&a.x+a.w<=320&&a.y+a.h<=240);
        if(a.kind!=HitKind::Tab)continue;
        for(unsigned j=i+1;j<list.hitCount();++j){const auto& b=list.hitAt(j);if(b.kind==HitKind::Tab||b.kind==HitKind::CloseMenu)CHECK(a.x+a.w<=b.x||b.x+b.w<=a.x);}
    }
    CHECK(tap(ui,HitKind::QuitGame));CHECK(ui.model().quit_confirm&&!ui.model().quit_yes);
    key(ui,kUiTabNext);CHECK(ui.screen()==UiScreen::System&&ui.model().quit_confirm);
    key(ui,kUiConfirm);CHECK(!ui.model().quit_confirm);CHECK(ui.consumeAction().type==UIActionType::None); // default No
    key(ui,kUiConfirm);key(ui,kUiBack);CHECK(!ui.model().quit_confirm&&ui.menuOpen());
    CHECK(tap(ui,HitKind::QuitGame));CHECK(tap(ui,HitKind::QuitChoice,0));CHECK(!ui.model().quit_confirm);
    // A dialogue superseding the menu cannot inherit a pending Yes.
    key(ui,kUiConfirm);key(ui,kUiLeft);DialogueSnapshot d{};d.active=true;ui.setDialogue(d);
    CHECK(ui.screen()==UiScreen::Dashboard&&!ui.model().quit_confirm);ui.clearDialogue();
    ui.openMenu(UiScreen::Status);key(ui,kUiTabNext);CHECK(ui.screen()==UiScreen::System);
    key(ui,kUiTabNext);CHECK(ui.screen()==UiScreen::Inventory);ui.openMenu(UiScreen::System);
    key(ui,kUiConfirm);key(ui,kUiLeft);key(ui,kUiConfirm);
    CHECK(ui.consumeAction().type==UIActionType::QuitGame);
    key(ui,kUiConfirm);tap(ui,HitKind::QuitChoice,1);CHECK(ui.consumeAction().type==UIActionType::None);
    CHECK(ui.stats().allocated_bytes==allocated);CHECK(!ui.lowerScreen().overflowed());
    ui.shutdown();CHECK(ui.initialize(config));CHECK(tap(ui,HitKind::OpenMenu,3));CHECK(tap(ui,HitKind::QuitGame));
    CHECK(tap(ui,HitKind::QuitChoice,1));CHECK(ui.consumeAction().type==UIActionType::QuitGame);CHECK(ui.consumeAction().type==UIActionType::None);
}
static UIAction next(DualScreenUI& ui){return ui.consumeAction();}
// System page graphics options: rows, left/right, A, touch, greyed resolution, unchanged quit flow.
static void checkGraphics(const UiSkin* skin,HudLayout layout){
    DualScreenUI ui;UiConfig config;config.skin=skin;config.hud_layout=layout;CHECK(ui.initialize(config));
    const auto allocated=ui.stats().allocated_bytes;
    GraphicsSnapshot g;g.supported=true;g.upscaler=kUpscalerOff;g.resolution=kResolution80;ui.setGraphics(g);
    CHECK(tap(ui,HitKind::OpenMenu,3));CHECK(ui.screen()==UiScreen::System&&ui.model().system_cursor==kSystemUpscaler);
    const auto& list=ui.lowerScreen();
    unsigned rows=0;
    for(unsigned i=0;i<list.hitCount();++i){const auto& a=list.hitAt(i);CHECK(a.x>=0&&a.y>=0&&a.x+a.w<=320&&a.y+a.h<=240);
        if(a.kind!=HitKind::SystemRow&&a.kind!=HitKind::OptionPrev&&a.kind!=HitKind::OptionNext&&a.kind!=HitKind::QuitGame)continue;
        ++rows;CHECK(a.y>=34);  // below the header and its tabs
        for(unsigned j=i+1;j<list.hitCount();++j){const auto& b=list.hitAt(j);
            if(b.kind!=HitKind::SystemRow&&b.kind!=HitKind::OptionPrev&&b.kind!=HitKind::OptionNext&&b.kind!=HitKind::QuitGame)continue;
            CHECK(a.x+a.w<=b.x||b.x+b.w<=a.x||a.y+a.h<=b.y||b.y+b.h<=a.y);}
    }
    CHECK(rows==16);  // 5 option rows x (label, prev, next) + Quit Game
    key(ui,kUiRight);auto a=next(ui);CHECK(a.type==UIActionType::SetUpscaler&&a.slot==kUpscalerNearest);
    key(ui,kUiLeft);a=next(ui);CHECK(a.type==UIActionType::SetUpscaler&&a.slot==kUpscalerSharpen);  // wraps
    key(ui,kUiConfirm);a=next(ui);CHECK(a.type==UIActionType::SetUpscaler&&a.slot==kUpscalerNearest);
    CHECK(!ui.model().quit_confirm&&ui.model().graphics.upscaler==kUpscalerOff);  // the UI waits for the runtime
    key(ui,kUiDown);CHECK(ui.model().system_cursor==kSystemResolution);
    key(ui,kUiRight);CHECK(next(ui).type==UIActionType::None);  // greyed while the upscaler is off
    const uint32_t rev=ui.lowerRevision();ui.setGraphics(g);CHECK(ui.lowerRevision()==rev);  // no change, no rebuild
    g.upscaler=kUpscalerBilinear;g.world_width=320;g.world_height=192;ui.setGraphics(g);CHECK(ui.lowerRevision()!=rev);
    key(ui,kUiRight);a=next(ui);CHECK(a.type==UIActionType::SetResolution&&a.slot==kResolution70);
    key(ui,kUiLeft);a=next(ui);CHECK(a.type==UIActionType::SetResolution&&a.slot==kResolution90);
    g.resolution=kResolutionDynamic;ui.setGraphics(g);
    key(ui,kUiLeft);a=next(ui);CHECK(a.type==UIActionType::SetResolution&&a.slot==kResolution50);  // wraps
    key(ui,kUiDown);CHECK(ui.model().system_cursor==kSystemContrast&&ui.model().graphics.contrast==1);
    key(ui,kUiRight);a=next(ui);CHECK(a.type==UIActionType::SetContrast&&a.slot==2);
    g.contrast=2;ui.setGraphics(g);key(ui,kUiRight);a=next(ui);CHECK(a.type==UIActionType::SetContrast&&a.slot==0);  // wraps
    // Camera speed: 50 % .. 200 % in 25 % steps, then 50 % steps to 500 %, then 100 % steps to 1000 % (default 100 %), wraps; the runtime echoes the step back.
    key(ui,kUiDown);CHECK(ui.model().system_cursor==kSystemCamera&&ui.model().camera_speed==kCameraSpeedDefault);
    key(ui,kUiRight);a=next(ui);CHECK(a.type==UIActionType::SetCameraSpeed&&a.slot==kCameraSpeedDefault+1);
    ui.setCameraSpeed(a.slot);CHECK(ui.model().camera_speed==3&&cameraSpeedScale(3)==1.25f);
    ui.setCameraSpeed(0);key(ui,kUiLeft);a=next(ui);CHECK(a.type==UIActionType::SetCameraSpeed&&a.slot==kCameraSpeedCount-1);
    CHECK(cameraSpeedScale(0)==0.5f&&cameraSpeedScale(kCameraSpeedCount-1)==10.0f&&cameraSpeedScale(12)==5.0f&&cameraSpeedScale(13)==6.0f&&cameraSpeedScale(6)==2.0f&&cameraSpeedScale(7)==2.5f&&cameraSpeedStep(1.0f)==kCameraSpeedDefault);
    CHECK(cameraSpeedStep(-3.f)==kCameraSpeedDefault&&cameraSpeedStep(11.f)==kCameraSpeedDefault&&cameraSpeedStep(1.3f)==3);
    for(uint8_t s=0;s<kCameraSpeedCount;++s)CHECK(cameraSpeedStep(cameraSpeedScale(s))==s);
    CHECK(cameraSpeedStep(3.1f)==8&&cameraSpeedStep(5.f)==12&&cameraSpeedStep(5.1f)==12&&cameraSpeedStep(10.f)==17);
    ui.setCameraSpeed(kCameraSpeedDefault);
    // Controls: Auto / Classic / Remastered.
    key(ui,kUiDown);CHECK(ui.model().system_cursor==kSystemControls&&ui.model().control_layout==0);
    key(ui,kUiRight);a=next(ui);CHECK(a.type==UIActionType::SetControls&&a.slot==1);
    key(ui,kUiLeft);a=next(ui);CHECK(a.type==UIActionType::SetControls&&a.slot==2);
    ui.setControls(2,true);CHECK(ui.model().control_layout==2&&ui.model().remastered_controls);
    ui.setControls(0,false);
    key(ui,kUiDown);CHECK(ui.model().system_cursor==kSystemQuit);
    key(ui,kUiRight);CHECK(next(ui).type==UIActionType::None);
    key(ui,kUiConfirm);CHECK(ui.model().quit_confirm&&!ui.model().quit_yes);
    key(ui,kUiBack);CHECK(!ui.model().quit_confirm&&ui.menuOpen());
    key(ui,kUiUp);key(ui,kUiUp);key(ui,kUiUp);key(ui,kUiUp);key(ui,kUiUp);CHECK(ui.model().system_cursor==kSystemUpscaler);
    // Touch: a value half changes it and selects the row; the label only selects; Quit keeps its modal.
    CHECK(tap(ui,HitKind::OptionNext,kSystemResolution));CHECK(ui.model().system_cursor==kSystemResolution);
    a=next(ui);CHECK(a.type==UIActionType::SetResolution&&a.slot==kResolution90);
    CHECK(tap(ui,HitKind::OptionPrev,kSystemUpscaler));a=next(ui);CHECK(a.type==UIActionType::SetUpscaler&&a.slot==kUpscalerNearest);
    CHECK(tap(ui,HitKind::SystemRow,kSystemResolution));CHECK(ui.model().system_cursor==kSystemResolution&&next(ui).type==UIActionType::None);
    CHECK(tap(ui,HitKind::QuitGame));CHECK(ui.model().quit_confirm&&ui.model().system_cursor==kSystemQuit);
    CHECK(!tap(ui,HitKind::OptionNext,kSystemUpscaler));  // the modal hides the rows
    CHECK(tap(ui,HitKind::QuitChoice,0));CHECK(!ui.model().quit_confirm&&next(ui).type==UIActionType::None);
    // Unavailable (no VRAM): the resolution row is greyed and the help line says why.
    g.unavailable=true;ui.setGraphics(g);ui.openMenu(UiScreen::Status);ui.openMenu(UiScreen::System);
    key(ui,kUiDown);key(ui,kUiRight);CHECK(next(ui).type==UIActionType::SetResolution);  // runtime decides; UI still asks
    // Unsupported graphics: back to the single Quit Game button and its old A flow.
    g=GraphicsSnapshot();ui.setGraphics(g);CHECK(ui.model().system_cursor==kSystemQuit);
    key(ui,kUiConfirm);CHECK(ui.model().quit_confirm);key(ui,kUiBack);
    CHECK(ui.stats().allocated_bytes==allocated);CHECK(!ui.lowerScreen().overflowed());
    ui.closeMenu();
}
int main(int argc,char** argv){
    checkMenu(nullptr,HudLayout::Adapted);
    checkGraphics(nullptr,HudLayout::Adapted);
    if(argc!=2){std::fprintf(stderr,"usage: exit_menu_tests <ui_original.dsu>\n");return 2;}
    UiSkin skin;CHECK(skin.loadFile(argv[1])==SkinError::None);
    if(skin.valid()){checkMenu(&skin,HudLayout::Adapted);checkMenu(&skin,HudLayout::Classic);
        checkGraphics(&skin,HudLayout::Adapted);checkGraphics(&skin,HudLayout::Classic);}
    std::printf("System submenu: exit + graphics options, generic + original adapted/classic: %d failures\n",failures);
    return failures?1:0;
}
