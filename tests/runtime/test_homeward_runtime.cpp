// Actual CPU map, action, collision, inventory and save owners. GPU/audio and
// platform lifecycle are not modeled; these are HOST fixtures, not native play.
#include "runtime/game_runtime.h"
#include "runtime/homeward_return.h"
#include "runtime/map_paths.h"
#include <cassert>
#include <memory>
#include <filesystem>
#include <cstdio>
#include <unistd.h>
using namespace ds;using namespace ds::gameplay;
namespace ds::runtime {
class RuntimeInputHarness {
    struct Host final:MapHost {
        ds::app::GameApp& app;PersistentSession& persistent;std::unique_ptr<GameRuntime> runtime;
        bool missing=false,ui=false;unsigned fail_load=0,fail_spawn=0;unsigned generations=0;
        Host(ds::app::GameApp& a,PersistentSession& p):app(a),persistent(p){}
        bool available(const MapRequest& request)override {
            if(missing)return false;
            const auto dir=std::filesystem::path(app.config().data_root)/"maps"/request.id;
            if((request.requires_collision || request.has_position) && !std::filesystem::is_regular_file(dir/"collision.dsc"))return false;
            if(!request.spawn_entity)return std::filesystem::is_regular_file(dir/"scene.dsm");
            SceneSpawnProbe probe;Vec3 p;float yaw;
            return readSceneSpawn((dir/"scene.dsm").c_str(),int32_t(request.spawn_entity),&probe)==LoadError::None &&
                   findMapSpawn(probe,request.spawn_entity,&p,&yaw);
        }
        void suspend()override {assert(runtime);runtime->fixed_clock.reset();runtime->combat_input.clear();}
        void unload()override {
            // This fixture acquires scene/actor/player owners only. Production
            // shutdown's partial-initialization path releases precisely these.
            if(runtime){runtime->initialized_=false;runtime->shutdown(false);runtime.reset();}
        }
        bool load(const MapRequest& request)override {
            assert(!runtime);++generations;std::strcpy(app.config().map,request.id);
            if(persistent.homeward_arrival_ && !stageHomewardMap(persistent.progression,persistent.map_transfer_before_,
                                                                persistent.homeward_arrival_,request))return false;
            if(fail_load){--fail_load;return false;}
            runtime=std::make_unique<GameRuntime>(app,persistent);auto& r=*runtime;
            r.setEntryAnchor(request);r.map_.lifecycle_.begin();std::strcpy(r.map_.map_id_,request.id);
            r.ui_ready=r.ui_active=ui; // prepareSession: the screens belong to the app and outlive the map
            if(!r.loadScene())return false;
            r.initializeActors();if(!r.initializePlayer())return false;
            r.initialized_=true;return true;
        }
        bool activate(const MapRequest& request)override {
            if(fail_spawn){--fail_spawn;return false;}
            return runtime && runtime->activate(request.spawn_entity);
        }
    };
public:
    static void runCase(const char* assets,const char* saves,unsigned mode) {
        ds::app::GameApp app;PersistentSession persistent;auto& p=persistent.progression;auto& cfg=app.config();
        assert(std::strlen(assets)<sizeof(cfg.data_root));std::strcpy(cfg.data_root,assets);
        cfg.async=cfg.sound=cfg.ui=cfg.title_screen=cfg.anim_lod=false;cfg.game=cfg.original_ai=true;
        p.newGame(73);assert(p.initializeKnightEquipment());assert(p.setFlag(11810002));
        assert(p.add(201,5));
        if(mode!=2)assert(BonfireController().interact(1021960,p)==BonfireController::Result::Rested);
        assert(p.consume(201));assert(p.add(330,1));assert(p.assignQuickSlot(4,330));assert(p.selectQuickSlot(4));
        assert(p.addSouls(432)==432);assert(p.loseSouls({-51.8f,-60.1f,-55.7f}));assert(p.addSouls(1234)==1234);
        auto snap=p.snapshot();snap.humanity=3;snap.human=true;assert(p.restore(snap));
        const uint32_t start=mode==0?world_maps::Firelink:world_maps::Burg;
        assert(p.enterMap(start));Host host(app,persistent);MapManager maps;
        assert(maps.request(world_maps::name(start)));assert(maps.process(host)==MapChange::Ready);
        auto& r=*host.runtime;r.maps_=&maps;
        for(unsigned i=0;i<60;++i)r.player.update({},0,1.f/60,&r.gameplayCollision());
        assert(r.player.grounded());assert(r.player.resumeHealth(61));
        auto& effects=persistent.player_.effects();assert(effects.setResistance(ds::gameplay::ailment_source::kPoison,66));
        effects.contact(ds::gameplay::ailment_source::ofAttack(120100),true,1,0);assert(effects.buildup(ds::gameplay::ailment_source::kPoison)>0);
        const auto before=p.snapshot();const Vec3 departure=r.player.position();
        const uint32_t target=homewardDestination(p);assert(target==(mode==2?1020980u:1022960u));
        const auto path=std::filesystem::path(saves)/(mode==9?"retry9/slot.sav":"homeward-"+std::to_string(mode)+".sav");
        assert(path.string().size()<sizeof(persistent.progression_save_path));
        std::strcpy(persistent.progression_save_path,path.c_str());persistent.progression_save_enabled=true;
        assert(persistent.save_worker.start(path.c_str()));persistent.worker_started_=true;
        if(mode==3){host.missing=true;assert(!r.beginConsumable(330,true));host.missing=false;}
        // Missing source action cannot reserve a transfer or debit the item.
        auto& data=const_cast<CharacterData&>(playerView(&r.map_.actors));const auto count=data.anim_count;
        data.anim_count=unsigned(animationIndex(data,7570));assert(!r.beginConsumable(330,true));data.anim_count=count;
        assert(p.quantity(330)==1 && !maps.pending());
        if(mode==0) {
            assert(r.ui.initialize());r.ui_ready=r.ui_active=true;
            const auto press=[&](u32 key) {
                runtime_hid_host::advance(1.f/60);runtime_hid_host::down=runtime_hid_host::held=key;
                runtime_hid_host::up=0;RuntimeFrame f{};assert(r.pollInput(f));
                runtime_hid_host::advance(1.f/60);runtime_hid_host::down=runtime_hid_host::held=0;
                runtime_hid_host::up=key;assert(r.pollInput(f));runtime_hid_host::up=0;
            };
            assert(r.beginConsumable(330));assert(r.homeward_confirmation_ && !r.effect_item_use.active());
            press(KEY_A); // Default No through the real UI/input owner.
            assert(!r.homeward_confirmation_ && !r.effect_item_use.active() && p.quantity(330)==1);
            assert(r.beginConsumable(330));press(KEY_B);
            assert(!r.homeward_confirmation_ && !r.effect_item_use.active() && p.quantity(330)==1);
            assert(r.beginConsumable(330));press(KEY_DUP);press(KEY_A);
            assert(!r.homeward_confirmation_ && r.effect_item_use.active() && p.quantity(330)==1);
            r.ui.shutdown();r.ui_ready=r.ui_active=false;
        } else assert(r.beginConsumable(330,true));
        assert(!r.beginConsumable(330,true));
        unsigned steps=0;
        for(;steps<300 && !maps.pending() && r.effect_item_use.active();++steps) {
            if(mode==4 && steps==20)assert(r.player.damage(1));
            if(mode==5 && steps==20)host.missing=true;
            RuntimeFrame f{};f.dt=1.f/60;f.frame_ms=1000.f/60;r.frame=steps;assert(r.updatePlayer(f));
        }
        if(mode==4 || mode==5) {
            assert(!maps.pending() && p.quantity(330)==1);assert(!r.effect_item_use.takeCommit().goods);
            host.missing=false;r.saveProgression(true);
        } else {
            assert(maps.pending() && p.quantity(330)==0 && steps>=106 && steps<=107);
            assert(!r.commitHomeward(target,330) && !r.beginConsumable(330,true));
            if(mode==6)host.fail_load=1;
            if(mode==7)host.fail_spawn=1;
            if(mode==8)host.missing=true;
            const auto result=maps.process(host);
            assert(result==(mode==6?MapChange::LoadFailed:mode==7?MapChange::SpawnFailed:
                           mode==8?MapChange::Unavailable:MapChange::Ready));
            assert(maps.active() && host.runtime);auto& arrived=*host.runtime;
            if(mode==8)arrived.recoverHomeward();
            assert(!persistent.homeward_arrival_ && p.quantity(330)==0);
            arrived.maps_=&maps;assert(!arrived.beginConsumable(330,true));
            if(mode>=6 && mode<=8) {
                assert(p.currentMap()==start && arrived.player.health()<=61 && arrived.player.health()>60);
                assert(length(arrived.player.position()-departure)<.1f && effects.buildup(ds::gameplay::ailment_source::kPoison)>0);
            } else {
                Vec3 pos;float yaw;assert(arrived.sceneSpawnPoint(target,&pos,&yaw));
                assert(p.currentMap()==world_maps::Firelink && arrived.player.grounded());
                assert(length(arrived.player.position()-pos)<.5f && arrived.player.health()==arrived.player.maxHealth());
                assert(!effects.buildup(ds::gameplay::ailment_source::kPoison) && !effects.active(ds::gameplay::ailment_source::kPoison));
                assert(p.quantity(201)==(mode==2?4u:10u));
            }
            arrived.saveProgression(true);
        }
        if(mode==9) {
            for(unsigned n=0;n<500 && !persistent.save_worker.failures();++n)usleep(1000);
            assert(persistent.save_worker.failures()>0 && p.quantity(330)==0);
            std::filesystem::create_directories(path.parent_path());
            auto& current=*host.runtime;current.saveProgression(false);
            runtime_hid_host::tick+=6*SYSCLOCK_ARM11;
            current.saveProgression(false);
            for(unsigned n=0;n<500 && persistent.save_worker.writtenRevision()!=p.revision();++n)usleep(1000);
            assert(persistent.save_worker.writtenRevision()==p.revision() && p.quantity(330)==0);
        }
        assert(p.souls()==1234 && p.humanity()==3 && p.human());
        assert(p.recovery().souls==before.recovery.souls && p.recoveryMap()==before.recovery_map);
        assert(p.quickItem(4)==330 && p.activeQuickSlot()==4 && p.restedBonfire()==before.rested_bonfire);
        assert(persistent.save_worker.seal(persistent.save_data,p.revision()));assert(persistent.save_worker.stop());AsylumSaveData loaded;assert(AsylumSaveCodec::loadFile(path.c_str(),&loaded));
        ProgressionState restored;assert(restored.restore(loaded.progression));
        assert(restored.quantity(330)==p.quantity(330) && restored.souls()==p.souls() && restored.humanity()==3);
        assert(restored.quickItem(4)==330 && restored.recovery().souls==p.recovery().souls);
        assert(restored.currentMap()==p.currentMap());
        maps.shutdown(host);assert(!host.runtime);
        std::printf("PASS HOMEWARD CPU mode=%u steps=%u maps=%u count=%u saved=1\n",mode,steps,host.generations,p.quantity(330));
    }
    // With the Lordvessel, from the bonfire of Firelink to the one of the Undead Parish; `lost`: that map went missing
    // while the clip played.
    static void runWarp(const char* assets,const char* saves,bool lost) {
        constexpr uint32_t from=1021960,to=1011964;
        ds::app::GameApp app;PersistentSession persistent;auto& p=persistent.progression;auto& cfg=app.config();
        std::strcpy(cfg.data_root,assets);
        cfg.async=cfg.sound=cfg.ui=cfg.title_screen=cfg.anim_lod=false;cfg.game=cfg.original_ai=true;
        p.newGame(73);assert(p.initializeKnightEquipment() && p.setFlag(11810002) && p.add(201,5));
        assert(BonfireController().interact(from,p)==BonfireController::Result::Rested);
        assert(p.setFlag(bonfire_source::kMenuGate) && p.add(warp_source::kLordvessel,1) && p.setFlag(215) && p.enterMap(world_maps::Firelink));
        Host host(app,persistent);MapManager maps;
        assert(maps.request(world_maps::name(world_maps::Firelink)) && maps.process(host)==MapChange::Ready);
        auto& r=*host.runtime;r.maps_=&maps;
        const auto path=std::filesystem::path(saves)/(lost?"warp-lost.sav":"warp.sav");
        std::strcpy(persistent.progression_save_path,path.c_str());persistent.progression_save_enabled=true;
        assert(persistent.save_worker.start(path.c_str()));persistent.worker_started_=true;
        for(unsigned i=0;i<60;++i)r.player.update({},0,1.f/60,&r.gameplayCollision());
        assert(r.player.grounded() && r.active_respawn_entity==1022960);
        assert(r.initializeSessionDiagnostics()); // the menu's clips
        const Vec3 departure=r.player.position();auto& menu=r.map_.bonfire_menu;using Stage=BonfireMenu::Stage;
        unsigned frames=0;
        const auto step=[&]{
            RuntimeFrame f{};f.dt=1.f/60;f.frame_ms=1000.f/60;r.frame=++frames;assert(r.updatePlayer(f));
            r.streamWeaponPacks();r.commitWeaponPacks();releaseResidencyGpu(&r.map_.actors,&r.renderer);
        };
        const auto pick=[&](BonfireMenu::Entry entry) {
            BonfireMenu::Entry rows[BonfireMenu::kMaxEntries];const unsigned n=BonfireMenu::entries(p,rows);
            unsigned row=0;while(row<n && rows[row]!=entry)++row;
            assert(row<n);menu.setCursor(row);(void)menu.pick(p,&r.player);
        };
        assert(menu.open(from,p,r.player));
        for(unsigned i=0;i<600 && menu.stage()==Stage::Entering;++i)step();
        assert(menu.stage()==Stage::Actions && p.flag(200));
        pick(BonfireMenu::Entry::Warp);assert(menu.stage()==Stage::Places && menu.places(p,nullptr)==1);
        (void)menu.pick(p,&r.player);assert(menu.stage()==Stage::PlaceConfirm && menu.target()==to);
        unsigned waited=0;
        for(;waited<120 && menu.stage()==Stage::PlaceConfirm;++waited){step();(void)menu.choose(0,p,&r.player);}
        assert(menu.stage()==Stage::Warping && r.player.actionClipId()==warp_source::kClip);
        const auto& view=playerView(&r.map_.actors);const int clip=animationIndex(view,warp_source::kClip);assert(clip>=0);
        assert(sourceOpacity(view,unsigned(clip),1)>.99f && sourceOpacity(view,unsigned(clip),3.95f)<.02f);
        const float health=r.player.health();
        unsigned steps=0;
        for(;steps<600 && !maps.pending();++steps) {
            if(steps==200 && lost)host.missing=true;
            step();if(lost && menu.stage()!=Stage::Warping)break;
        }
        assert(r.player.health()==health);
        if(lost) {
            // Refused at the end of the clip: the player is back at the bonfire's side, nothing was lost.
            assert(!maps.pending() && !persistent.homeward_arrival_ && !persistent.warp_arrival_ && !menu.active());
            assert(length(r.player.position()-departure)<.5f && p.currentMap()==world_maps::Firelink);
        } else {
            assert(maps.pending() && steps>=239 && steps<=242 && persistent.warp_arrival_);
            const uint32_t place=BonfireController::spawnFor(to);
            assert(maps.process(host)==MapChange::Ready);auto& arrived=*host.runtime;
            Vec3 spot;float yaw;assert(arrived.sceneSpawnPoint(place,&spot,&yaw));
            assert(p.currentMap()==world_maps::Burg && length(arrived.player.position()-spot)<.5f);
            assert(!persistent.homeward_arrival_ && !persistent.warp_arrival_ && !arrived.map_.bonfire_menu.active());
            // The respawn point stays at the bonfire of the last rest (warp_source_tables.h).
            assert(p.restedBonfire()==from && arrived.active_respawn_entity==1022960);
            maps.shutdown(host);
        }
        if(host.runtime)maps.shutdown(host);
        std::printf("PASS WARP lost=%u pack=%u steps=%u\n",unsigned(lost),waited,steps);
    }
    // The miracle Homeward: asked first, the use is spent and the map changes when its cast lets go; without a use nothing happens.
    static void runMiracle(const char* assets,const char* saves) {
        constexpr uint32_t kMiracle=5210,kTalisman=1360000,from=1021960;
        ds::app::GameApp app;PersistentSession persistent;auto& p=persistent.progression;auto& cfg=app.config();
        std::strcpy(cfg.data_root,assets);
        cfg.async=cfg.sound=cfg.ui=cfg.title_screen=cfg.anim_lod=false;cfg.game=cfg.original_ai=true;
        p.newGame(74);assert(p.initializeKnightEquipment() && p.setFlag(11810002));
        assert(BonfireController().interact(from,p)==BonfireController::Result::Rested);
        assert(p.add(inventoryKey(ItemKind::Weapon,kTalisman),1) && p.add(kMiracle,1) && p.enterMap(world_maps::Burg));
        auto wise=p.snapshot();const unsigned was=wise.stats.sum();
        for(auto& v:wise.stats.values)v=30;
        wise.stats.level=uint16_t(wise.stats.level+wise.stats.sum()-was);assert(p.restore(wise));
        assert(p.equipHand(true,kTalisman));assert(p.attuneSpells(&kMiracle,1));assert(p.selectedSpell()==kMiracle);
        const unsigned uses=p.selectedSpellUses();assert(uses);
        Host host(app,persistent);MapManager maps;
        assert(maps.request(world_maps::name(world_maps::Burg)) && maps.process(host)==MapChange::Ready);
        auto& r=*host.runtime;r.maps_=&maps;
        const auto path=std::filesystem::path(saves)/"miracle.sav";
        std::strcpy(persistent.progression_save_path,path.c_str());persistent.progression_save_enabled=true;
        assert(persistent.save_worker.start(path.c_str()));persistent.worker_started_=true;
        unsigned frames=0;
        const auto step=[&]{
            RuntimeFrame f{};f.dt=1.f/30;f.frame_ms=1000.f/30;r.frame=++frames;assert(r.updatePlayer(f));
            if(!maps.pending())r.updateCombat(f);
            r.streamWeaponPacks();r.commitWeaponPacks();releaseResidencyGpu(&r.map_.actors,&r.renderer);
        };
        for(unsigned i=0;i<300 && !r.spell_use.ready(kMiracle,0);++i)step();
        const uint32_t target=homewardDestination(p);assert(target==1022960);
        assert(r.spell_use.ready(kMiracle,0) && r.ui.initialize());r.ui_ready=r.ui_active=true;
        const auto press=[&](u32 key) {
            runtime_hid_host::advance(1.f/30);runtime_hid_host::down=runtime_hid_host::held=key;
            runtime_hid_host::up=0;RuntimeFrame f{};assert(r.pollInput(f));
            runtime_hid_host::advance(1.f/30);runtime_hid_host::down=runtime_hid_host::held=0;
            runtime_hid_host::up=key;assert(r.pollInput(f));runtime_hid_host::up=0;
        };
        assert(r.beginSpellCast(0) && r.homeward_confirmation_ && !r.spell_use.active());press(KEY_A); // No
        assert(!r.homeward_confirmation_ && !r.spell_use.active() && p.selectedSpellUses()==uses);
        assert(r.beginSpellCast(0));press(KEY_DUP);press(KEY_A);                                      // Yes
        assert(!r.homeward_confirmation_ && r.spell_use.active() && !maps.pending());
        r.ui.shutdown();r.ui_ready=r.ui_active=false;
        unsigned steps=0;
        for(;steps<300 && !maps.pending();++steps)step();
        std::printf("MIRACLE steps=%u pending=%u uses=%u of %u\n",steps,unsigned(maps.pending()),unsigned(p.selectedSpellUses()),uses);
        assert(maps.pending() && p.selectedSpellUses()==uses-1);
        assert(maps.process(host)==MapChange::Ready);auto& arrived=*host.runtime;
        assert(p.currentMap()==world_maps::Firelink && arrived.active_respawn_entity==target && !persistent.homeward_arrival_);
        assert(arrived.player.state()!=CharacterState::Acting && p.selectedSpellUses()==uses-1);
        maps.shutdown(host);
        std::puts("PASS MIRACLE");
    }
    // Death on a map without a lit bonfire returns to the bonfire of another map: the player lives there, so the
    // death screen, which stops the lower screen, must be gone.
    static void runDeathAcrossMaps(const char* assets) {
        ds::app::GameApp app;PersistentSession persistent;auto& p=persistent.progression;auto& cfg=app.config();
        std::strcpy(cfg.data_root,assets);
        cfg.async=cfg.sound=cfg.ui=cfg.title_screen=cfg.anim_lod=false;cfg.game=cfg.original_ai=true;
        p.newGame(73);assert(p.initializeKnightEquipment() && p.setFlag(11810002) && p.add(201,5));
        assert(BonfireController().interact(1021960,p)==BonfireController::Result::Rested && p.enterMap(world_maps::Burg));
        assert(app.interface().initialize());
        Host host(app,persistent);host.ui=true;MapManager maps;
        assert(maps.request(world_maps::name(world_maps::Burg)) && maps.process(host)==MapChange::Ready);
        auto& r=*host.runtime;r.maps_=&maps;
        r.active_respawn_entity=1022960;       // the last rest was in Firelink
        assert(r.player.kill());
        r.ui.setDeathPresentation(true,255,false);
        r.respawn("death");
        assert(maps.pending() && maps.process(host)==MapChange::Ready);
        assert(p.currentMap()==world_maps::Firelink && host.runtime->player.health()>0);
        assert(!app.interface().model().death_active);
        maps.shutdown(host);app.interface().shutdown();
        std::puts("PASS DEATH ACROSS MAPS");
    }
};
}
int main(int argc,char** argv) {
    if(argc!=3)return 2;
    setvbuf(stdout,nullptr,_IOLBF,0);std::filesystem::create_directories(argv[2]);
    ds::runtime::RuntimeInputHarness::runDeathAcrossMaps(argv[1]);
    for(unsigned mode=0;mode<10;++mode)ds::runtime::RuntimeInputHarness::runCase(argv[1],argv[2],mode);
    for(bool lost:{false,true})ds::runtime::RuntimeInputHarness::runWarp(argv[1],argv[2],lost);
    ds::runtime::RuntimeInputHarness::runMiracle(argv[1],argv[2]);
}
