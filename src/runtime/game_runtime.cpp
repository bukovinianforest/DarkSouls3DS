#include "game_runtime.h"
#include "app/linear_phase_log.h"
#include "crow_return_state.h"
#include "homeward_return.h"
namespace ds::runtime {
using namespace ds::app;
GameRuntime::GameRuntime(ds::app::GameApp& owner, PersistentSession& persistent)
    : app(owner), cfg(owner.config()), renderer(owner.graphics()), ui_renderer(owner.uiRenderer()),
      ui_skin(owner.uiSkin()), ui(owner.interface()), ui_input(owner.uiInput()),
      title_action(owner.titleAction()), persistent_(persistent), map_(renderer), player(persistent.player_.controller()) {}
void GameRuntime::suspend() {
    fixed_clock.reset();combat_input.clear();releaseLock(LockLoss::Reset);
    ui.clearDialogue();map_.lifecycle_.quiesce(map_);
    renderer.beginFrame();renderer.drawFade(1.0f);renderer.endFrame();
}
bool GameRuntime::requestMap(const char* id, uint32_t spawn_entity) {
    return maps_ && persistent_.player_.canTravel() && maps_->request(id,spawn_entity);
}
bool GameRuntime::activate(uint32_t spawn_entity) {
    if (!initialized_ || shutting_down_) return false;
    const uint32_t pending=persistent_.crow_return_arrival_;
    const uint32_t pending_map=crowArrivalMap(pending);
    if(pending && pending_map!=world_maps::id(cfg.map)) {
        persistent_.progression=persistent_.map_transfer_before_;persistent_.crow_return_arrival_=0;
        logf("crow return: previous map restored; progression rollback complete");
    }
    if (spawn_entity) {
        Vec3 position; float yaw=0;
        if (!sceneSpawnPoint(spawn_entity,&position,&yaw)) return false;
        if (!persistent_.player_.place(position,yaw,gameplayCollision())) return false;
        follow.reset(player.position(),player.yaw(),&cameraCollision());
        last_safe_soul_position=player.position();
    }
    const uint32_t map_id=world_maps::id(cfg.map);
    if(!map_id)return false;
    ProgressionState next=persistent_.progression;
    if(!next.enterMap(map_id))return false;
    if(!map_module_.get().enterMap(*this,next))return false;
    if(pending_map==map_id && pending && !beginCrowScene(pending))return false;
    persistent_.progression=next;
    if(pending_map==map_id && pending)persistent_.crow_return_arrival_=0;
    if(persistent_.homeward_arrival_) {
        if(homewardArrival(persistent_.homeward_arrival_,entry_request_)) {
            // All fallible placement/map activation checks succeeded. Do not
            // invoke a death receipt or light/change the last rested bonfire.
            active_respawn_entity=persistent_.homeward_arrival_;
            active_respawn_position=player.position();active_respawn_yaw=player.yaw();
            active_respawn_source="Homeward source destination";
            const float healed=player.restoreAtBonfire();
            persistent_.player_.effects().reset();
            persistent_.progression.markPlayerStateChanged();
            logf("Homeward arrival map=%s spawn=%lu healed=%.9f HP=%.9f Estus=%lu souls=%lu humanity=%lu count=%lu",
                cfg.map,(unsigned long)active_respawn_entity,healed,player.health(),
                (unsigned long)persistent_.progression.quantity(201),(unsigned long)persistent_.progression.souls(),
                (unsigned long)persistent_.progression.humanity(),(unsigned long)persistent_.progression.quantity(homeward_source::kGoods));
        } else logf("Homeward rollback: departure restored; committed item remains spent");
        persistent_.homeward_arrival_=0;
    }
    activated_=true;
    logf("map activated: %s spawn=%lu checkpoint=%lu",cfg.map,(unsigned long)spawn_entity,(unsigned long)active_respawn_entity);
    saveProgression(true);
    map_module_.get().activated(*this);
    return true;
}

bool GameRuntime::initialize() {
    if (shutting_down_) return false;
    if (initialized_) return true;
    if(ui_ready)ui.setDeathPresentation(false,0,false);
    if(persistent_.crow_return_arrival_ &&
       !stageCrowReturnMap(persistent_.progression,persistent_.map_transfer_before_,
                           persistent_.crow_return_arrival_,world_maps::id(cfg.map)))return false;
    if(persistent_.homeward_arrival_ &&
       !stageHomewardMap(persistent_.progression,persistent_.map_transfer_before_,
                        persistent_.homeward_arrival_,entry_request_))return false;
    logLinearPhase(LinearPhase::WorldLoad,cfg.map,true);
    if (!prepareSession() || !loadScene()) return false;
    logLinearPhase(LinearPhase::Required,cfg.map,false);
    // Upload SDAT before character/REMO allocations consume the normal heap. The
    // retained bank is metadata only; samples already belong to the DSP backend.
    initializeResidentSound();
    initializeActors();
    initializeCinematic();
    initializeAudio();
    initializeDemos();
    if (!initializePlayer()) return false;
    logLinearPhase(LinearPhase::Preload,cfg.map,false);
    preloadMap();
    logLinearPhase(LinearPhase::Effects,cfg.map,false);
    if(!map_.scene.requiredCoverageReady()) {
        logf("adjacent visuals: required coverage unavailable (%lu bytes); reject activation",(unsigned long)map_.scene.requiredCoverageBytes());
        return false;
    }
    if (!initializeSessionDiagnostics()) return false;
    if(!initializeLighting())return false;
    if(!initializeRenderLab())return false;
    logLinearPhase(LinearPhase::Admission,cfg.map,true);
    initialized_ = true;
    return true;
}
void GameRuntime::recoverHomeward() {
    if(persistent_.homeward_arrival_) {
        // Availability may change between the committed request and process().
        // No map was unloaded in this case; retain the debit and departure HP.
        persistent_.progression=persistent_.map_transfer_before_;
        persistent_.homeward_arrival_=0;
        saveProgression(true);
        if(ui_ready)ui.postMessage("Return failed; bone was used",3.0f,true);
        logf("Homeward unavailable after commit: departure retained; no refund");
    }
}
void GameRuntime::run(MapManager& maps) {
    if (!initialized_ || !activated_ || shutting_down_) return;
    maps_=&maps;
    recoverHomeward();
    if(persistent_.crow_return_arrival_) {
        // Availability rejection leaves this same runtime alive. Load/activation
        // failures use MapManager's bounded reload of the departure anchor.
        persistent_.progression=persistent_.map_transfer_before_;persistent_.crow_return_arrival_=0;
        map_.crow_nest.abort(player);saveProgression(true);
        follow.reset(player.position(),player.yaw(),&cameraCollision());preloadMap();fade_in=kFadeIn;
        logf("crow return: unavailable destination; ordinary gameplay restored");
    }
    while (!maps.pending() && aptMainLoop()) {
        Frame f;
        if (!pollInput(f)) break;
        const Vec3 previous_position=player.position();
        const bool crow_frame=map_.crow_transfer.state()!=CrowTransfer::State::Idle;
        if(crow_frame) {
            const uint32_t old_cut=map_.crow_transfer.cut();
            if(cfg.dev_prerender)f.dt=prerenderStep();
            map_.crow_transfer.update(f.dt,map_.cameras,&map_.audio);
            if(!map_.crow_transfer.active()) {finishCrowTransfer();continue;}
            map_module_.get().cinematicFrame(*this,f.dt);
            updateCinematicVideo();
            if(old_cut!=map_.crow_transfer.cut())logf("crow scene=%lu cut=%lu pose_bytes=%lu",
                (unsigned long)map_.crow_transfer.scene(),(unsigned long)map_.crow_transfer.cut(),
                (unsigned long)map_.crow_transfer.residentBytes());
        } else if(!updatePlayer(f))break;
        if(maps.pending())break; // committed transport owns the remainder of this frame
        prepareView(f);
        if(!crow_frame)updateCombat(f);
        updateAudio(f);
        if(!crow_frame)updateUi(f);
        render(f);
        finishFrame(f);
        if(!crow_frame)map_module_.get().afterGameplayFrame(*this,previous_position);
        if(!crow_frame && map_.crow_nest.departureReady() && !beginCrowScene(map_.crow_nest.departureScene())) {
            map_.crow_nest.abort(player);
            if(ui_ready)ui.postMessage("Crow cinematic unavailable",4.0f,true);
        }
        map_module_.get().afterFrame(*this);
    }
    maps_=nullptr;
}
} // namespace ds::runtime
