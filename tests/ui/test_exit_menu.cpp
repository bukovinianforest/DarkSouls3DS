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
int main(int argc,char** argv){
    checkMenu(nullptr,HudLayout::Adapted);
    if(argc!=2){std::fprintf(stderr,"usage: exit_menu_tests <ui_original.dsu>\n");return 2;}
    UiSkin skin;CHECK(skin.loadFile(argv[1])==SkinError::None);
    if(skin.valid()){checkMenu(&skin,HudLayout::Adapted);checkMenu(&skin,HudLayout::Classic);}
    std::printf("Exit submenu: generic + original adapted/classic, cancel/confirm/modal/one-shot: %d failures\n",failures);
    return failures?1:0;
}
