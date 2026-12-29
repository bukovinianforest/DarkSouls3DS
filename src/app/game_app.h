#pragma once
#include "app_config.h"
#include "input_devices_3ds.h"
#include "app_lifecycle.h"
#include "app_log.h"
#include "engine/renderer/renderer.h"
#include "ui/ui_renderer_3ds.h"
#include "ui/ui_skin.h"
#include "ui/ui_system.h"
#include "ui/ui_input.h"
#include "ui/title_startup.h"
#include "ui/title_screen.h"
#include "gameplay/progression/character_creation.h"
namespace ds::app {
class GameApp {
public:
    GameApp() = default;
    ~GameApp() { shutdown(); }
    GameApp(const GameApp&) = delete;
    GameApp& operator=(const GameApp&) = delete;
    int run();
    bool initialize();
    void initializeUi(const ds::gameplay::ProgressionState& progression);
    void shutdown();
    int exitCode() const { return exit_code_; }
    bool romfsReady() const { return lifecycle_.romfs(); }
    Config& config() { return cfg; }
    Renderer& graphics() { return renderer; }
    ds::ui::UiRenderer3ds& uiRenderer() { return ui_renderer; }
    ds::ui::UiSkin& uiSkin() { return ui_skin; }
    ds::ui::DualScreenUI& interface() { return ui; }
    ds::ui::UiInputMapper& uiInput() { return ui_input; }
    bool uiReady() const { return ui_ready; }
    ds::ui::TitleAction titleAction() const { return title_action; }
    const ds::gameplay::CharacterDraft& characterDraft() const { return character_draft_; }
    InputDevices& inputDevices() { return input_devices_; }
    AppLog& log() { return log_; }
private:
    ds::gameplay::CharacterDraft character_draft_{};
    InputDevices input_devices_;
    Config cfg;
    PrintConsole bottom{};
    AppLog log_;
    Renderer renderer;
    ds::ui::UiRenderer3ds ui_renderer;
    ds::ui::UiSkin ui_skin;
    ds::ui::DualScreenUI ui;
    ds::ui::UiInputMapper ui_input;
    friend class AppLifecycle;
    AppLifecycle lifecycle_;
    void waitForGpu();
    void closeUi();
    void closeRenderer();
    void closeLog();
    void closeRomfs();
    void closePlatform();
    bool ui_ready = false;
    int exit_code_ = 1;
    bool credits_ = false;      // an ending has been seen: its credits follow when the renderer is closed
    ds::ui::TitleAction title_action = ds::ui::TitleAction::None;
};
}
