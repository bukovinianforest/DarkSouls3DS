#include "title_screen_3ds.h"
#include "app/input_devices_3ds.h"
#include "character_creator_3ds.h"
#include "ui_renderer_3ds.h"
#include "engine/renderer/renderer.h"
#include "gameplay/progression/save_location.h"
#include "engine/platform/audio_3ds.h"
#include <3ds.h>
#include <cstdio>
#include <memory>
#include <new>
namespace ds::ui {
namespace {
struct TitleAudio {
    SoundBankData bank{};
    Ndsp3dsBackend backend;
    AudioSystem audio;
    ~TitleAudio(){audio.shutdown();backend.shutdown();freeSoundBank(&bank);}
    const char* initialize(const char* root){
        char path[256];const int n=std::snprintf(path,sizeof(path),"%s/ui/title/title.dsb",root);
        if(n<0||n>=int(sizeof(path)))return "optional title audio: path too long";
        if(loadSoundBank(path,&bank)!=LoadError::None)return "optional title audio: title.dsb unavailable/invalid";
        if(!backend.init())return "optional title audio: DSP initialization failed";
        if(!audio.init(&backend,&bank))return "optional title audio: sample upload failed";
        return nullptr;
    }
    void play(uint32_t id){audio.play(uint8_t('f'),id,dsf::kSoundAnyMaterial,Vec3(0,0,0));}
    void mute(){for(uint32_t i=0;i<backend.voiceCount();++i)backend.stop(i);}
};
}
TitleAction runTitleScreen3ds(Renderer& renderer, UiRenderer3ds& ui, const char* root,
    const char* save_dir, TitleOptions* options, float autoexit, char* error, size_t error_cap, gameplay::CharacterDraft* draft, app::InputDevices* devices){
    UiSkin skin;
    // TitleScreen has fixed command arenas. Keep them off the small libctru main stack.
    std::unique_ptr<TitleScreen> menu(new(std::nothrow) TitleScreen());
    auto fail=[&](const char* why){std::snprintf(error,error_cap,"%s",why);return TitleAction::Error;};
    char path[256];
    int n=std::snprintf(path,sizeof(path),"%s/ui/title/title.dsu",root);
    if(n<0||n>=int(sizeof(path)))return fail("Title asset path is too long.");
    if(skin.loadFile(path)!=SkinError::None)return fail("Missing/invalid ui/title/title.dsu. Convert the title pack.");
    if(!menu||!ui.initialize(1024))return fail("Title UI initialization failed.");
    // Ensure skin outlives its uploaded pages on every return path.
    struct Cleanup{Renderer& r;UiRenderer3ds& u;~Cleanup(){r.waitIdle();u.shutdown();}} cleanup{renderer,ui};
    if(!ui.setSkin(&skin))return fail("Title texture upload failed.");
    skin.releasePageData();
    if(!gameplay::asylumSavePath(root,save_dir,path,sizeof(path)))return fail("Invalid save path.");
    gameplay::AsylumSaveData save{};
    const auto probe=gameplay::inspectAsylumSave(root,path,&save,!save_dir[0]);
    const bool can_continue=probe==gameplay::SaveMigration::Existing||probe==gameplay::SaveMigration::Recovered||
                            probe==gameplay::SaveMigration::Migrated;
    if(probe==gameplay::SaveMigration::IoError)return fail("Cannot safely inspect the save directory.");
    if(!menu->initialize(skin,can_continue,probe!=gameplay::SaveMigration::NewGame,*options,gameplay::saveRefusalText(probe)))
        return fail("Title pack is missing required logo/cursor/font data.");
    TitleAudio sound;
    if(const char* warning=sound.initialize(root))std::snprintf(error,error_cap,"%s",warning);
    // Optional audio failure never blocks the menu; the caller writes the warning to its async log, or why there is no Continue.
    if(const char* refusal=gameplay::saveRefusalText(probe))std::snprintf(error,error_cap,"%s kept=%s (%s)",refusal,path,gameplay::saveMigrationName(probe));
    TitleAction action=TitleAction::None;
    u64 finishing=0;
    const u64 started=svcGetSystemTick();
    // Ignore the key that launched the application. Only new key presses select menu entries.
    hidScanInput();
    while(aptMainLoop()){
        if(aptCheckHomePressRejected()){action=TitleAction::Quit;break;}
        app::DeviceInput keys;
        if(devices){keys=devices->scan();menu->setDeviceStatus(devices->status());}
        else {hidScanInput();keys.down=hidKeysDown();keys.held=hidKeysHeld();}
        const u32 down=keys.down,held=keys.held;
        if((held&(KEY_SELECT|KEY_START))==(KEY_SELECT|KEY_START)){action=TitleAction::Quit;break;}
        if(autoexit>0&&double(svcGetSystemTick()-started)/SYSCLOCK_ARM11>=autoexit){action=TitleAction::Quit;break;}
        touchPosition p{};if(down&KEY_TOUCH)hidTouchRead(&p);
        TitleInput input{};
        input.up=down&KEY_DUP;input.down=down&KEY_DDOWN;input.left=down&KEY_DLEFT;input.right=down&KEY_DRIGHT;
        input.tab_left=down&KEY_L;input.tab_right=down&KEY_R;
        input.accept=down&KEY_A;input.back=down&KEY_B;input.touch=down&KEY_TOUCH;
        input.touch_x=p.px;input.touch_y=p.py;
        if(action==TitleAction::None){
            const auto old_page=menu->page();const int old_selection=menu->selection();
            const auto old_options=menu->options();
            action=menu->update(input);
            const auto now=menu->options();
            if(old_options.sound&&!now.sound)sound.mute();
            if(now.sound){
                if(input.back)sound.play(200);
                else if((input.accept||input.touch) && (old_page!=menu->page() ||
                        action==TitleAction::NewGame || action==TitleAction::Continue ||
                        old_options.sound!=now.sound || old_options.ambience_gain!=now.ambience_gain))sound.play(100);
                else if(old_selection!=menu->selection())sound.play(400);
            }
            if(action==TitleAction::NewGame) {
                sound.mute();
                const auto created=runCharacterCreator3ds(renderer,ui,root,draft,autoexit,error,error_cap,devices);
                if(created==CreationResult::Quit)return TitleAction::Quit;
                if(created==CreationResult::Error)return TitleAction::Error;
                if(created!=CreationResult::Confirm){
                    action=TitleAction::None;
                    // Creator temporarily owns the original menu skin; restore title pages
                    // after its GPU-completion cleanup, before rebuilding title draw commands.
                    renderer.waitIdle();
                    std::snprintf(path,sizeof(path),"%s/ui/title/title.dsu",root);
                    if(skin.loadFile(path)!=SkinError::None || !ui.setSkin(&skin))
                        return fail("Cannot restore title UI after character creation.");
                    skin.releasePageData();
                    menu->initialize(skin,can_continue,probe!=gameplay::SaveMigration::NewGame,now,gameplay::saveRefusalText(probe));
                    if(devices)devices->barrier();
                    hidScanInput();
                }
            }
            if(action!=TitleAction::None)finishing=svcGetSystemTick();
        }
        sound.audio.update();
        // Drain the confirmation cue without sleeping or loading files in the frame loop.
        // The half-second cap is an adaptation, not a claim about native ESD fade duration.
        if(action!=TitleAction::None && (!sound.audio.stats().active ||
           double(svcGetSystemTick()-finishing)/SYSCLOCK_ARM11>=0.5))break;
        renderer.beginFrame();
        renderer.finishWorld(); // the UI is drawn after the source-tone pass, untoned
        ui.renderOverlay(menu->upper());ui.renderLowerOverlay(menu->lower());
        renderer.endFrame();
    }
    *options=menu->options();
    return action==TitleAction::None?TitleAction::Quit:action;
}
} // namespace ds::ui
