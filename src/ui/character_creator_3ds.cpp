#include "character_creator_3ds.h"
#include "app/input_devices_3ds.h"
#include "ui_renderer_3ds.h"
#include "engine/renderer/renderer.h"
#include "engine/anim/animation.h"
#include "gameplay/character/player_appearance.h"
#include "gameplay/combat/equipment_combat.h"
#include "app/app_log.h"
#include <3ds.h>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <malloc.h>
namespace ds::ui {
namespace {
// One renderer, one actor, one animation instance. No Scene streaming or gameplay runtime.
struct Preview {
    Renderer& renderer;
    CharacterData data{};CharacterGpu gpu{};AnimationSystem animation;AnimHandle handle{};
    SceneData empty{};dsf::MapInfo backdrop{};
    unsigned loads=0;uint32_t peak=0;
    // A caster class's outfit lives in armor packs beside the preview (ar_<id>.dsa, mesh-only, same
    // skeleton): loaded when such a class is selected, drawn with the preview's skin.
    struct ArmorPiece {uint32_t id=0;CharacterData data{};CharacterGpu gpu{};};
    ArmorPiece armor[4];uint16_t armor_class=0;bool armor_ok=false;char armor_dir[256]{};
    explicit Preview(Renderer& r):renderer(r){}
    void clearArmor() {
        for(auto& a:armor){renderer.freeCharacter(&a.gpu);freeCharacter(&a.data);a=ArmorPiece();}
        armor_class=0;armor_ok=false;
    }
    void clear() {
        renderer.waitIdle();clearArmor();animation.shutdown();handle={};renderer.freeCharacter(&gpu);freeCharacter(&data);
    }
    // The armor packs of `source_class` (none for a c0000 outfit); false when one is missing.
    bool loadArmor(uint16_t source_class) {
        if(armor_class==source_class)return armor_ok;
        renderer.waitIdle();clearArmor();armor_class=source_class;armor_ok=true;
        const auto* profile=gameplay::creation_source::profile(source_class);
        if(!profile || profile->armor_bit!=gameplay::creation_source::kPackArmor)return armor_ok;
        for(unsigned i=0;i<4;++i) {
            auto& a=armor[i];a.id=profile->armor[i];if(!a.id)continue;
            char path[300];std::snprintf(path,sizeof(path),"%s/ar_%lu.dsa",armor_dir,(unsigned long)a.id);
            bool ok=loadCharacter(path,&a.data)==LoadError::None && renderer.loadCharacter(a.data,armor_dir,&a.gpu);
            for(unsigned t=0;ok && t<a.data.texture_count;++t)ok=a.gpu.tex_ok[t];
            if(ok)releaseCharacterUploadData(&a.data);
            armor_ok=armor_ok && ok;
            ds::app::logf("creation preview armor=%lu result=%s data=%lu gpu=%lu linear_free=%lu",(unsigned long)a.id,
                ok?"ok":"failed",(unsigned long)a.data.size,(unsigned long)a.gpu.gpu_bytes,(unsigned long)linearSpaceFree());
        }
        return armor_ok;
    }
    ~Preview(){clear();renderer.clearCharacterKeyLight();renderer.setSourceTone({});renderer.unbindScene();
        ds::app::logf("creation preview released actors=0 animation_owned=%lu data=%lu gpu=%lu loads=%u peak_owned=%lu linear_free=%lu",
            (unsigned long)animation.memory().total(),(unsigned long)data.size,(unsigned long)gpu.gpu_bytes,loads,(unsigned long)peak,(unsigned long)linearSpaceFree());}
    bool initialize() {
        std::snprintf(backdrop.map_id,sizeof(backdrop.map_id),"preview");
        backdrop.fog_color[0]=.055f;backdrop.fog_color[1]=.065f;backdrop.fog_color[2]=.080f;
        empty.info=&backdrop;RenderSettings settings;settings.fog=false;settings.fovy_deg=35;
        renderer.setSourceTone({});return renderer.bindScene(&empty,"",settings);
    }
    bool load(const char* root,unsigned hair,uint16_t face) {
        clear();char dir[256],path[300];
        int n=std::snprintf(dir,sizeof(dir),"%s/ui/creator/hair%u",root,hair);
        if(n<0||n>=int(sizeof(dir)))return false;
        // The outfits of pack armor come from the folder every map shares.
        n=std::snprintf(armor_dir,sizeof(armor_dir),"%s/chars/c0000",root);
        if(n<0||n>=int(sizeof(armor_dir)))return false;
        char filename[40];if(!gameplay::playerAppearanceFile(filename,sizeof(filename),0,face))return false;
        std::snprintf(path,sizeof(path),"%s/%s.dsa",dir,filename);
        if(loadCharacter(path,&data)!=LoadError::None || !renderer.loadCharacter(data,dir,&gpu)) {clear();return false;}
        // A grey fallback is not a valid character-creation preview.
        for(unsigned i=0;i<data.texture_count;++i)if(!gpu.tex_ok[i]){clear();return false;}
        AnimSystemConfig cfg;cfg.max_instances=1;cfg.max_models=1;cfg.event_capacity=32;
        if(!animation.init(cfg)){clear();return false;}
        int model=animation.registerModel(&data),idle=animation.findClip(model,0);
        handle=animation.create(model);AnimPlayParams p;p.loop=AnimLoop::Loop;
        if(idle<0 || !animation.play(handle,idle,p)){clear();return false;}
        animation.setLodInput(handle,true,240);++loads;
        const uint32_t owned=data.size+gpu.gpu_bytes+animation.memory().total();if(owned>peak)peak=owned;
        ds::app::logf("creation preview hair=%u idle=0 data=%lu gpu=%lu animation=%lu owned=%lu peak=%lu linear_free=%lu heap_used=%lu",
            hair,(unsigned long)data.size,(unsigned long)gpu.gpu_bytes,(unsigned long)animation.memory().total(),
            (unsigned long)owned,(unsigned long)peak,(unsigned long)linearSpaceFree(),(unsigned long)mallinfo().uordblks);
        return true;
    }
    bool supports(uint16_t source_class) {
        const auto* profile=gameplay::creation_source::profile(source_class);if(!profile)return false;
        // A pack outfit (the caster classes) shows its armor packs; the preview holds no weapon pack,
        // so its pack weapons and catalyst are not drawn here.
        if(profile->armor_bit==gameplay::creation_source::kPackArmor)return loadArmor(source_class);
        uint64_t bits=0;for(unsigned i=0;i<data.material_count;++i)if(data.materials[i].reserved && data.materials[i].reserved<=64)bits|=1ull<<(data.materials[i].reserved-1);
        uint64_t required=gameplay::equipmentDisplayMask(profile->weapon,profile->shield)&~kCharacterMaskEnabled;
        for(auto id:profile->armor){const int bit=gameplay::creation_source::armorBit(id);if(bit>=0)required|=1ull<<bit;}
        return (bits&required)==required;
    }
    void draw(const CharacterCreator& menu,float dt) {
        animation.update(dt);animation.evaluate();AnimEvent events[32];animation.takeEvents(events,32);
        const Vec3 eye(0,menu.closeup()?1.65f:1.0f,menu.closeup()?1.05f:3.6f);
        // Renderer SH order is directional XYZ, constant W (shader dph).
        const float sh[3][4]={{0,.08f,0,.65f},{0,.08f,0,.65f},{0,.08f,0,.65f}};
        const float direction[]={-.4f,.65f,.6f},color[]={.35f,.34f,.32f};renderer.setCharacterKeyLight(direction,color);
        const auto& profile=*gameplay::creation_source::profile(menu.draft().source_class);
        uint64_t gear=gameplay::equipmentDisplayMask(profile.weapon,profile.shield);uint32_t worn[4]{};
        for(unsigned i=0;i<4;++i)if(i || menu.helmet()) {
            const int bit=gameplay::creation_source::armorBit(profile.armor[i]);if(bit>=0)gear|=1ull<<bit;
            worn[i]=profile.armor[i];
        }
        const auto pieces=gameplay::wornArmor(worn,4);
        RenderStats stats{};renderer.drawCharacter(gpu,animation.skinMatrices(handle),Vec3(0,0,0),menu.yaw(),eye,0,0,sh,
            gameplay::playerAppearanceMask(gear,true,pieces),&stats);
        if(armor_class==profile.id)for(unsigned i=0;i<4;++i)if(armor[i].id && worn[i]==armor[i].id && armor[i].gpu.data)
            renderer.drawCharacter(armor[i].gpu,animation.skinMatrices(handle),Vec3(0,0,0),menu.yaw(),eye,0,0,sh,
                                   gameplay::armorPackMask(pieces),&stats);
    }
};
}
CreationResult runCharacterCreator3ds(Renderer& renderer,UiRenderer3ds& ui,const char* root,
    gameplay::CharacterDraft* draft,float autoexit,char* error,size_t cap,app::InputDevices* devices) {
    std::unique_ptr<CharacterCreator> menu(new(std::nothrow) CharacterCreator());
    if(!menu){std::snprintf(error,cap,"Character menu allocation failed. Old progress preserved.");return CreationResult::Error;}
    UiSkin skin;char skin_path[256];
    std::snprintf(skin_path,sizeof(skin_path),"%s/ui/ui_original.dsu",root);
    if(skin.loadFile(skin_path)!=SkinError::None || !menu->setSkin(skin)) {
        std::snprintf(error,cap,"Original character menu assets unavailable. Old progress preserved.");
        return CreationResult::Error;
    }
    renderer.waitIdle();
    if(!ui.setSkin(&skin)) {
        std::snprintf(error,cap,"Character menu texture upload failed. Old progress preserved.");
        return CreationResult::Error;
    }
    skin.releasePageData();
    struct SkinCleanup {Renderer& r;UiRenderer3ds& ui;~SkinCleanup(){r.waitIdle();ui.setSkin(nullptr);}} skin_cleanup{renderer,ui};
    ds::app::logf("creation source UI file=%s resident=%lu linear=%lu pages=%lu",skin_path,
        (unsigned long)skin.residentBytes(),(unsigned long)ui.stats().skin_linear_bytes,(unsigned long)skin.pageCount());
    Preview preview(renderer);
    const bool context_ready=preview.initialize();
    bool ready=context_ready && preview.load(root,0,menu->draft().face);
    if(!ready){std::snprintf(error,cap,"Character assets unavailable. Cancel to preserve your old progress.");menu->error(error);}
    unsigned hair=0;uint16_t face=menu->draft().face;const u64 start=svcGetSystemTick();u64 previous=start;
    hidScanInput();
    while(aptMainLoop()) {
        if(aptCheckHomePressRejected())return CreationResult::Quit;
        app::DeviceInput keys;if(devices)keys=devices->scan();else{hidScanInput();keys.down=hidKeysDown();keys.held=hidKeysHeld();}
        const u32 down=keys.down,held=keys.held;
        if((held&(KEY_SELECT|KEY_START))==(KEY_SELECT|KEY_START))return CreationResult::Cancel;
        const u64 now=svcGetSystemTick();float dt=float(double(now-previous)/SYSCLOCK_ARM11);previous=now;if(dt>.1f)dt=.1f;
        if(autoexit>0&&double(now-start)/SYSCLOCK_ARM11>=autoexit)return CreationResult::Cancel;
        TitleInput input{};input.up=down&KEY_DUP;input.down=down&KEY_DDOWN;input.left=down&KEY_DLEFT;input.right=down&KEY_DRIGHT;
        input.accept=down&KEY_A;input.back=down&KEY_B;input.touch=down&KEY_TOUCH;
        if(input.touch){touchPosition p;hidTouchRead(&p);input.touch_x=p.px;input.touch_y=p.py;}
        if(held&KEY_L)menu->rotate(-dt*1.6f);
        if(held&KEY_R)menu->rotate(dt*1.6f);
        const auto result=menu->update(input);
        if(menu->draft().hair!=hair || menu->draft().face!=face) {
            hair=menu->draft().hair;face=menu->draft().face;
            ready=context_ready && preview.load(root,hair,face);
            if(!ready){
                std::snprintf(error,cap,"Appearance unavailable. Choose another style or cancel. Old progress preserved.");menu->error(error);
            }
            previous=svcGetSystemTick();
        }
        if(result==CreationResult::Confirm){if(ready && preview.supports(menu->draft().source_class)){if(draft)*draft=menu->draft();return result;}menu->error(error);}
        if(result==CreationResult::Cancel)return result;
        if(ready && !preview.supports(menu->draft().source_class))menu->error("Class outfit unavailable. Choose another class or cancel. Old progress preserved.");
        renderer.beginFrame();if(ready && preview.supports(menu->draft().source_class))preview.draw(*menu,dt);renderer.finishWorld();
        ui.renderOverlay(menu->upper());ui.renderLowerOverlay(menu->lower());renderer.endFrame();
    }
    return CreationResult::Cancel;
}
}
