#include "game_runtime.h"
#include "app/linear_phase_log.h"
#include "crow_return_state.h"
#include "homeward_return.h"
#include "bonfire_ui.h"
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
    if(pending && pending_map!=world_maps::place(world_maps::id(cfg.map))) {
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
    if(pending_map==world_maps::place(map_id) && pending && !beginCrowScene(pending))return false;
    persistent_.progression=next;
    if(pending_map==world_maps::place(map_id) && pending)persistent_.crow_return_arrival_=0;
    if(persistent_.homeward_arrival_) {
        if(homewardArrival(persistent_.homeward_arrival_,entry_request_)) {
            // All fallible placement/map activation checks succeeded. Do not
            // invoke a death receipt or light/change the last rested bonfire.
            if(!persistent_.warp_arrival_) {
                active_respawn_entity=persistent_.homeward_arrival_;
                active_respawn_position=player.position();active_respawn_yaw=player.yaw();
                active_respawn_source="Homeward source destination";
            }
            const float healed=player.restoreAtBonfire();
            persistent_.player_.effects().reset();
            persistent_.progression.markPlayerStateChanged();
            logf("%s arrival map=%s spawn=%lu healed=%.9f HP=%.9f Estus=%lu souls=%lu humanity=%lu count=%lu",
                persistent_.warp_arrival_?"Warp":"Homeward",cfg.map,(unsigned long)persistent_.homeward_arrival_,healed,player.health(),
                (unsigned long)persistent_.progression.quantity(201),(unsigned long)persistent_.progression.souls(),
                (unsigned long)persistent_.progression.humanity(),(unsigned long)persistent_.progression.quantity(homeward_source::kGoods));
        } else logf("Homeward rollback: departure restored; committed item remains spent");
        persistent_.homeward_arrival_=0;persistent_.warp_arrival_=false;
    }
    // A death that returns to another map's bonfire leaves its screen up while that map loads.
    if(ui_ready)ui.setDeathPresentation(false,0,false);
    activated_=true;
    logf("map activated: %s spawn=%lu checkpoint=%lu",cfg.map,(unsigned long)spawn_entity,(unsigned long)active_respawn_entity);
    saveProgression(true);
    map_module_.get().activated(*this);
    if(const uint32_t scene=persistent_.story_arrival_?persistent_.story_arrival_:uint32_t(cfg.dev_scene)) {
        persistent_.story_arrival_=0;cfg.dev_scene=0;beginStoryScene(scene);
    }
    if (playersFilm()) consoleClear();   // what the loading printed
    return true;
}

bool GameRuntime::initialize() {
    if (shutting_down_) return false;
    if (initialized_) return true;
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
        if(map_.bonfire_menu.active()){map_.bonfire_menu.interrupt(player);if(ui_ready)showBonfireMenu(ui,map_.bonfire_menu,persistent_.progression);}
        if(ui_ready)ui.postMessage(persistent_.warp_arrival_?"Warp failed":"Return failed; bone was used",3.0f,true);
        persistent_.warp_arrival_=false;
        logf("Homeward unavailable after commit: departure retained; no refund");
    }
}
void GameRuntime::updateSeams() {
    if(!map_.seams.count() || !maps_ || maps_->pending() || cfg.dev_tour>0)return;
    const auto* seam=map_.seams.update(player.position(),gameplayCollision(),&map_.player_collision_layers);
    const uint32_t map=world_maps::id(cfg.map);
    if(map_.seams.stopped() && player.health()>0) {  // an invisible wall: this build has no map behind the border
        player.shortMove(map_.seams.anchor(),player.yaw(),&gameplayCollision(),true);
        if(ui_ready && (!closed_way_notice_ || frame-closed_way_notice_>kClosedWayNotice)) {
            closed_way_notice_=frame;
            ui.postMessage("This area is not in this version",4.f,true);
            logf("map seam: closed at (%.3f %.3f %.3f)",map_.seams.anchor().x,map_.seams.anchor().y,map_.seams.anchor().z);
        }
        return;
    }
    if(!map_.seams.near() && persistent_.blocked_seam_map_==map && !world_maps::hasModule(map))persistent_.blocked_seam_map_=0;
    // Any action is ended like at the lift doorway (burg_module.cpp): the floor of this map is already behind.
    const auto state=player.state();
    if(!seam || persistent_.blocked_seam_map_==map || player.health()<=0 || state==CharacterState::Dead || state==CharacterState::Climbing)return;
    const char* target=world_maps::name(seam->map);
    if(!target)return;
    const Vec3 p=player.position(),anchor=map_.seams.anchored()?map_.seams.anchor():p;
    if(!maps_->requestAdjacent(target,p,player.yaw(),anchor,!persistent_.player_.canTravel()))return;
    persistent_.blocked_seam_map_=map; // cleared by arriving, or after a failed change by leaving the border
    logf("map seam: %s -> %s pos=(%.3f %.3f %.3f) yaw=%.3f anchor=(%.3f %.3f %.3f)",cfg.map,target,p.x,p.y,p.z,player.yaw(),
         anchor.x,anchor.y,anchor.z);
}
// A fall or an old save can leave the player on a floor that belongs to the map's other zone (world_maps::otherSide),
// far from the border where updateSeams() watches.
bool GameRuntime::otherZoneFloor(const Vec3& p) {
    SurfaceHit floor;
    return gameplayCollision().ground(p+Vec3(0,MapSeams::kAbove,0),MapSeams::kAbove+MapSeams::kBelow,&floor) && floor.normal.y>=.65f &&
           floor.part>=0 && uint32_t(floor.part)<map_.coll.part_count && (map_.coll.parts[floor.part].flags&dsf::kCollPartOtherZone);
}
void GameRuntime::updateZoneSide() {
    const uint32_t map=world_maps::id(cfg.map),other=world_maps::otherSide(map);
    if(persistent_.refused_zone_map_!=map)persistent_.refused_zone_map_=0;
    if(!other || persistent_.refused_zone_map_ || map_.seams.near() || !maps_ || maps_->pending() || cfg.dev_tour>0 ||
       (++map_.zone_tick&15)!=0 || player.health()<=0 || !persistent_.player_.canTravel())return;
    const Vec3 p=player.position();
    if(!otherZoneFloor(p))return;
    persistent_.refused_zone_map_=map;       // until another map runs: one attempt, whatever its outcome
    const char* target=world_maps::name(other);
    const bool sent=maps_->requestAdjacent(target,p,player.yaw(),p,false);
    logf("map zone: %s -> %s pos=(%.3f %.3f %.3f): %s",cfg.map,target,p.x,p.y,p.z,sent?"sent":"refused");
}
bool GameRuntime::sendPlayer(uint32_t map,const Vec3& p,float yaw,uint32_t scene) {
    const char* target=world_maps::name(map);
    const bool here=map==world_maps::id(cfg.map);
    const bool sent=target && player.health()>0 && (here?player.shortMove(p,yaw,&gameplayCollision(),true):
        maps_ && !maps_->pending() && maps_->requestAdjacent(target,p,yaw,player.position(),true));
    logf("event script: player -> %s (%.2f %.2f %.2f) yaw=%.2f: %s",target?target:"?",p.x,p.y,p.z,yaw,sent?"sent":"refused");
    if(sent && !here)persistent_.story_arrival_=scene;
    if(!sent || !here)return sent;
    last_safe_soul_position=player.position();
    follow.reset(player.position(),player.yaw(),&cameraCollision());
    if(!scene || !beginStoryScene(scene)){preloadMap();fade_in=kFadeIn;}
    return true;
}
void GameRuntime::setRespawnPoint(uint32_t entity) {
    Vec3 position=player.position();float yaw=player.yaw();
    const uint32_t map=persistent_.mapNow(world_maps::checkpointMap(entity));
    if(!map || (map==world_maps::id(cfg.map) && !sceneSpawnPoint(entity,&position,&yaw))) {
        logf("event script: respawn point %lu unknown",(unsigned long)entity);return;
    }
    // In another map only its number counts: a death goes there by the number (respawn()).
    active_respawn_entity=entity;active_respawn_position=position;active_respawn_yaw=yaw;
    active_respawn_source="event script";
    logf("event script: respawn point %lu",(unsigned long)entity);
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
            if(map_.crow_transfer.telling())poseStoryProps();
            map_module_.get().cinematicFrame(*this,f.dt);
            updateCinematicVideo();
            if(old_cut!=map_.crow_transfer.cut())logf("crow scene=%lu cut=%lu pose_bytes=%lu",
                (unsigned long)map_.crow_transfer.scene(),(unsigned long)map_.crow_transfer.cut(),
                (unsigned long)map_.crow_transfer.residentBytes());
        } else if(!updatePlayer(f))break;
        if(maps.pending())break; // committed transport owns the remainder of this frame
        prepareView(f);
        if(!crow_frame)updateCombat(f);
        streamWeaponPacks();
        updateAudio(f);
        if(!crow_frame)updateUi(f);
        render(f);
        finishFrame(f);
        if(!crow_frame) {
            map_module_.get().afterGameplayFrame(*this,previous_position);
            updateSeams();
            updateZoneSide();
        }
        if(!crow_frame && map_.crow_nest.departureReady() && !beginCrowScene(map_.crow_nest.departureScene())) {
            map_.crow_nest.abort(player);
            if(ui_ready)ui.postMessage("Crow cinematic unavailable",4.0f,true);
        }
        map_module_.get().afterFrame(*this);
        if(persistent_.story_ended_) {
            logf("the story has ended: map %s",cfg.map);
            break;
        }
    }
    maps_=nullptr;
}
} // namespace ds::runtime
