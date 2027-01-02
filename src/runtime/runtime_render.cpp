#include "game_runtime.h"
#include "encounter_flames.h"
#include "gameplay/props/breakable_treasures.h"
namespace ds::runtime {
using namespace ds::app;
// A point of the player's model (bind pose) on a bone of this frame's skin, in the world; the model faces yaw + pi.
static Vec3 playerPoint(const CharacterController& player,const Mat34& bone,const float (&at)[3]) {
    const Vec3 q=applyMat34(bone,vec3(at));
    const float yaw=player.yaw()+float(M_PI),c=std::cos(yaw),s=std::sin(yaw);
    return player.drawnFeet()+Vec3(c*q.x+s*q.z,q.y,-s*q.x+c*q.z);
}
void GameRuntime::render(Frame& frame_state) {
    // --- render ---------------------------------------------------------------------------
    switchMapLight();
    if (map_.lighting_on) {
        map_.lighting.update(frame_state.part, frame_state.dt);
        // Cast Light hangs over the player's shoulder: c0000's dummy 211, 1.829 m up and .153 m behind.
        // The Skull Lantern lights from the raised left hand; it is asked first, as in the original.
        Vec3 lamp=player.position()+Vec3(std::sin(player.yaw())*.153f,1.829f,std::cos(player.yaw())*.153f);
        const bool lantern=lanternRaised(persistent_.progression.shield(),player.guarding()) && map_.actors.player_skin &&
                           map_.actors.left_hand_bone>=0;
        if(lantern)lamp=playerPoint(player,map_.actors.player_skin[map_.actors.left_hand_bone],kLanternDummy);
        map_.lighting.setLamp(game_mode && (lantern || persistent_.player_.effects().lit())?&lamp:nullptr);
        Renderer::MapLamp on_map;
        const auto* light=map_.lighting.lamp();
        if(light)on_map={lamp,{light->color[0],light->color[1],light->color[2]},light->fade_begin,light->fade_end};
        renderer.setMapLamp(light?&on_map:nullptr);
        renderer.setFogOverride(map_.lighting.worldFog(), map_.lighting.characterFog());
        renderer.setSourceTone(map_.lighting.sourceTone());
    } else {
        renderer.setMapLamp(nullptr);
        renderer.setSourceTone(SourceTone());   // no tone of the place, but still the player's contrast
    }
    // A texture read that this frame's streaming update saw finish is imported here
    // (StreamConfig::defer_texture_imports): its copy waits for the GPU's previous frame, as
    // beginFrame does, instead of holding up the frame's CPU work after the update. The GPU wait
    // counts as wait_ms, the import itself as stream_ms.
    float import_wait = 0.0f;
    if (map_.scene.textureImportReady()) {
        import_wait = renderer.waitGpu();
        map_.scene.finishTextureImport(&map_.sstats, ticks, kTicksPerMs);
    }
    // The same boundary for the weapon pack view: the pose of this frame is already evaluated and the
    // next update reads the rebuilt view; a dropped pack's keys are released here.
    commitWeaponPacks();
    frame_state.wait_ms= import_wait + renderer.beginFrame();
    // As beginFrame's deferred geometry: the previous frame, the last to draw a unit that
    // slept in this frame's update, has completed here.
    releaseResidencyGpu(&map_.actors, &renderer);
    // Same boundary for weapon pack meshes that left the view at this frame's commit.
    releasePlayerWeaponPackGpu(&map_.actors, &renderer, false);
    // Same boundary for breakable props: debris models evicted since the last frame, and the meshes of
    // props broken in this frame's update (the previous frame no longer reads their blobs).
    map_.breakables.cache.releasePending(&renderer);
    flushBreakableHides();
    capturePrerender();
    // These explicitly isolated movie scenarios capture an already presented
    // source pose. Wall time includes SD preparation and can otherwise capture
    // the final gameplay buffer before the movie's first submitted frame.
    const bool crow_capture=cfg.dev_crow_input==1 || cfg.dev_crow_input==2 || (cfg.dev_crow_input==6 && world_maps::id(cfg.map)==world_maps::Asylum);
    const bool world_capture=cfg.dev_crow_input==6 && world_maps::id(cfg.map)==world_maps::Firelink;
    const bool burg_world_capture=cfg.dev_burg_input==40;
    const bool tower_capture=TaurusTowerInput::enabled(cfg.dev_burg_input);
    const bool victory_capture=BurgInputTest::victory(cfg.dev_burg_input);
    const bool critical_capture=BurgInputTest::combatFixture(cfg.dev_burg_input);
    const bool moveset_capture=BurgInputTest::movesetFixture(cfg.dev_burg_input);
    bool moveset_pose=false;
    if(moveset_capture && map_.actors.player_model>=0){
        const auto& data=playerView(&map_.actors);const uint32_t id=player.actionClipId();const int index=animationIndex(data,id);
        const float time=index>=0?player.actionClipTime()*data.anims[index].duration:0;
        const auto* kick=moveset_source::kick(id);
        float hit_start=0,hit_end=0;const bool hit_bound=index>=0 && attackWindow(data,index,&hit_start,&hit_end);
        moveset_pose=kick?time>=kick->start+.04f && time<kick->end:
            (id==233600 || id==234600)?hit_bound && time>=hit_start+.02f && time<hit_end:
            cfg.dev_burg_input==55?(id>=234000 && id<=234002 && player.actionClipTime()>.25f):
            cfg.dev_burg_input==66?id==233001 && player.actionClipTime()>.25f:
            cfg.dev_burg_input==67?player.state()==CharacterState::Rolling && player.stateTime()>.1f:false;
        if(cfg.dev_burg_input==59 || cfg.dev_burg_input==64)moveset_pose=development_.moveset_input.phase()>=2;
        if(cfg.dev_burg_input==57)moveset_pose&=development_.moveset_input.guardImpactObserved();
        moveset_pose|=development_.moveset_input.failed() || development_.moveset_input.complete();
    }
    const bool capture_due=victory_capture ? (development_.victory_input.captureReady() || development_.victory_input.failed())
                           : tower_capture ? (development_.tower_input.captureReady() || development_.tower_input.failed())
                           : burg_world_capture ? (development_.burg_world_input.complete() || development_.burg_world_input.failed())
                           : critical_capture ? (map_.actors.critical.active()?map_.actors.critical.clock.time>=1.0f:
                               ((player.actionClipId()==233500 || player.actionClipId()==233900) && player.actionClipTime()>=.15f) ||
                               development_.critical_seconds>=8.f)
                           : moveset_capture ? moveset_pose
                           : crow_capture ? (map_.crow_transfer.active() && map_.crow_transfer.time()>=2.0f)
                           : world_capture ? persistent_.crow_return_input_.world().complete()
                                           : msSince(run_start)>=cfg.screenshot_after*1000.0f;
    if (!screenshot_attempted && cfg.screenshot_after > 0.0f && capture_due) {
        screenshot_attempted = true;
        screenshot_saved = snapshotScreens(&screenshot);
        if(crow_capture)logf("crow native capture: scene=%lu source_time=%.6f; previous submitted frame",
                            (unsigned long)map_.crow_transfer.scene(),map_.crow_transfer.time());
        if(world_capture)logf("crow ordinary route native capture: actual nest reached; previous submitted frame");
        if(burg_world_capture)logf("Burg ordinary route native capture: complete=%u failed=%u reason=%s; previous submitted frame",
            unsigned(development_.burg_world_input.complete()),unsigned(development_.burg_world_input.failed()),development_.burg_world_input.reason());
        if(tower_capture)logf("Taurus tower native capture: landed=%u failed=%u reason=%s; previous submitted frame",
            unsigned(development_.tower_input.captureReady()),unsigned(development_.tower_input.failed()),development_.tower_input.reason());
        if(moveset_capture)logf("moveset native capture: mode=%d clip=%lu action_time=%.6f state=%u SP=%.6f phase=%u failed=%u; previous submitted frame",cfg.dev_burg_input,(unsigned long)player.actionClipId(),player.actionClipTime(),unsigned(player.state()),player.stamina(),development_.moveset_input.phase(),unsigned(development_.moveset_input.failed()));
        // Snapshot reads the previously submitted display buffer, not this frame's moving camera.
        const auto& v=renderer.lastWorldView();
        logf("screenshot previous world view: fovy=%.9g near=%.9g far=%.9g matrix=%.9g,%.9g,%.9g,%.9g;%.9g,%.9g,%.9g,%.9g;%.9g,%.9g,%.9g,%.9g;%.9g,%.9g,%.9g,%.9g",
            renderer.lastWorldFov(),renderer.settings().znear,renderer.settings().zfar,
            v.m[0][0],v.m[0][1],v.m[0][2],v.m[0][3],v.m[1][0],v.m[1][1],v.m[1][2],v.m[1][3],
            v.m[2][0],v.m[2][1],v.m[2][2],v.m[2][3],v.m[3][0],v.m[3][1],v.m[3][2],v.m[3][3]);
        logf("screenshot capture: %s (both display buffers copied; file output deferred to shutdown)",
             screenshot_saved ? "buffered" : "failed");
    }
    frame_state.t0 = ticks();
    const auto& body=player.settings();
    const auto& projection=renderer.settings();
    const bool was_player_hidden=local_player_visibility.hidden();
    const bool draw_local_player=local_player_visibility.update(
        game_mode && !frame_state.active_camera && !map_.crow_transfer.active(),
        frame_state.eye,player.position(),body.radius,body.height,projection.znear,
        projection.fovy_deg,400.0f/240.0f,follow.settings().probe_radius);
    if(was_player_hidden!=local_player_visibility.hidden())
        logf("local player presentation: frame=%lu hidden=%u eye=(%.5f %.5f %.5f) feet=(%.5f %.5f %.5f) distance=%.5f",
             (unsigned long)frame,unsigned(local_player_visibility.hidden()),frame_state.eye.x,frame_state.eye.y,frame_state.eye.z,
             player.position().x,player.position().y,player.position().z,follow.collisionDistance());
    if(map_.surfaces_ready)map_.surfaces.advance(paused ? 0.0f : frame_state.dt);
    renderer.advanceSway(paused ? 0.0f : frame_state.dt);
    frame_state.ui_upper_ms=0;
    frame_state.cmdbuf=0;
    RenderStats total{};
    for(unsigned eye=0;eye<renderer.eyeCount();++eye) {
        if(eye)frame_state.wait_ms+=renderer.beginRightEye();
        renderEye(frame_state,draw_local_player,eye==0);
        frame_state.cmdbuf=std::max(frame_state.cmdbuf,renderer.cmdBufUsage());
        total.draw_calls+=rstats.draw_calls;
        total.triangles+=rstats.triangles;
        total.vertices+=rstats.vertices;
        total.texture_binds+=rstats.texture_binds;
        total.matrix_uploads+=rstats.matrix_uploads;
        total.state_changes+=rstats.state_changes;
        total.buffer_setups+=rstats.buffer_setups;
        total.char_draws+=rstats.char_draws;
        total.char_triangles+=rstats.char_triangles;
        total.invalid_draws+=rstats.invalid_draws;
    }
    map_.surfaces.setReplay(false);
    rstats=total;
    if (ui_active && !map_.crow_transfer.active()) {
        uint64_t ui_t0 = ticks();
        frame_state.ui_lower_drawn = ui_renderer.renderLowerScreen(ui) ? 1u : 0u;
        frame_state.ui_lower_ms = msSince(ui_t0);
    }
    if(ui_active && map_.crow_transfer.active()) {
        // Clear through the existing lower-screen backend; no stale inventory during a movie.
        ds::ui::DrawCmd command{};ds::ui::UiDrawList black;
        black.attach({&command,1,nullptr,0,nullptr,0});black.rect(0,0,320,240,0xff000000u);
        ui_renderer.renderLowerOverlay(black);
    }
    frame_state.cmdbuf=std::max(frame_state.cmdbuf,renderer.cmdBufUsage());
    renderer.endFrame();
    frame_state.submit_ms= msSince(frame_state.t0);

}

void GameRuntime::capturePrerender() {
    // After beginFrame: the previous frames have been presented. The last ones all show the held time.
    auto& p=prerender_;
    if(!p.capture)return;
    p.capture=false;
    char path[192];
    std::snprintf(path,sizeof(path),"%s/s%lu",cfg.prerender_root,(unsigned long)map_.crow_transfer.scene());
    makeDirs(path);
    std::snprintf(path,sizeof(path),"%s/s%lu/c%lu-%04lu.ppm",cfg.prerender_root,(unsigned long)map_.crow_transfer.scene(),
                  (unsigned long)p.cut,(unsigned long)p.index);
    const u8* top=nullptr;u16 w=0,h=0;
    top=gfxGetFramebuffer(GFX_TOP,GFX_LEFT,&w,&h);
    const bool ok=top && writeSnapshotPpm(path,top,w,h,gfxGetScreenFormat(GFX_TOP));
    ok ? ++p.captured : ++p.failed;
    logf("prerender: frame cut=%lu index=%lu ok=%u draws=%lu geometry=%lu visible=%lu linear_free=%lu",
         (unsigned long)p.cut,(unsigned long)p.index,unsigned(ok),(unsigned long)map_.dl.count,
         (unsigned long)map_.scene.geometryBytes(),(unsigned long)map_.sstats.visible_cells,(unsigned long)linearSpaceFree());
}

// The look of a white phantom is the port's own: the original's phantom shader and effect are not recovered.
static constexpr float kPhantomScene=.45f,kPhantomGlow[3]={.52f,.55f,.60f},kPhantomOpacity=.66f;
static constexpr float kUnseenOpacity=.4f;  // native 0x32E220: half camouflage draws .2 to .4 of the character
static bool phantomModel(const Actors& A,int model) {
    for(int i=0;i<A.helpers.count;++i)if(A.actors[A.helpers.actor[i]].model==model)return true;
    return false;
}
// Drops the treasure glows no pixel can show, before their vertices are built.
static void dropUnseen(visuals::TreasureFrame* frame,const Mat4& view,const VisParams& vis,float fog_end) {
    const auto& ahead=view.m[2];                         // the camera looks along -z, and a glow is flat to it
    unsigned kept=0;
    for(unsigned i=0;i<frame->count;++i) {
        const auto& point=frame->points[i];const Vec3& p=point.position;
        const float depth=-(ahead[0]*p.x+ahead[1]*p.y+ahead[2]*p.z+ahead[3]);
        if(!(depth>0 && depth<fog_end))continue;
        const auto& core=visuals::treasure_source::kCores[point.recovery ? 1 : 0];
        const float reach=(core.width+core.height)*.5f;
        const float lo[3]={p.x-reach,p.y-reach,p.z-reach},hi[3]={p.x+reach,p.y+reach,p.z+reach};
        if(vis.frustum.intersectsAabb(lo,hi))frame->points[kept++]=point;
    }
    frame->count=kept;
}
void GameRuntime::renderEye(Frame& frame_state,bool draw_local_player,bool primary) {
    if(cinematicVideoFrame()) {
        drawCinematicVideo();
        renderer.finishWorld(&rstats);
        return;
    }
    // The second eye redraws the first eye's effect vertices: the GPU may still be reading them.
    map_.surfaces.setReplay(!primary);
    // What the map's module shows: its effects, treasures, signs and fog walls. Before the first of them is drawn.
    if(primary && map_.surfaces_ready && game_mode){frame_state.fog_gates={};map_module_.get().prepareVisuals(*this,frame_state);}
    // Per character: the zone's source lighting + torches + key light, or the scene SH as before.
    lighting::CharacterLight char_light;
    auto charSh = [&](const Vec3& feet, bool boss) -> const float(*)[4] {
        if (map_.lighting_on && map_.lighting.characterLight(feet + Vec3(0, boss ? 2.5f : 0.9f, 0), map_.scene.data().envs[frame_state.env].sh,
                                                   &char_light)) {
            renderer.setCharacterKeyLight(char_light.key_dir, char_light.key_color);
            return char_light.sh;
        }
        renderer.clearCharacterKeyLight();
        return map_.scene.data().envs[frame_state.env].sh;
    };
    const Mat4 render_view=frame_state.active_camera ? frame_state.camera_view : viewMatrix(frame_state.eye,frame_state.view_yaw,frame_state.view_pitch);
    const FogOverride* surface_fog=renderer.worldFogOverride();
    // A cinematic island cut films only its map cells: world dressing elsewhere would float in the fog.
    const bool island=island_.count!=0;
    renderer.drawScene(map_.scene,map_.dl,render_view,map_.scene.data().envs[frame_state.env].sh,&rstats,SceneDrawPass::Opaque);
    if(map_.surfaces_ready && cfg.contact_shadows && game_mode && !map_.crow_transfer.active()) {
        ds::visuals::ShadowCaster casters[ds::visuals::SurfaceEffects::kMaxShadows];
        float distance[ds::visuals::SurfaceEffects::kMaxShadows]{};uint32_t count=0;
        if(player.health()>0)casters[count++]={player.position(),ds::visuals::SurfaceEffects::kHumanoidShadowRadius};
        const uint32_t player_count=count;
        auto addCaster=[&](const Vec3& feet,float radius) {
            const float d=length(feet-frame_state.eye);if(d>18)return;
            uint32_t at=count;
            while(at>player_count && d<distance[at-1])--at;
            if(at>=ds::visuals::SurfaceEffects::kMaxShadows)return;
            if(count<ds::visuals::SurfaceEffects::kMaxShadows)++count;
            for(uint32_t j=count-1;j>at;--j){casters[j]=casters[j-1];distance[j]=distance[j-1];}
            casters[at]={feet,radius};distance[at]=d;
        };
        for(int i=0;i<map_.actors.actor_count;++i) {
            const auto& actor=map_.actors.actors[i];
            if(!actor.aliveForGameplay() || !map_.actors.world.onScreen(actor.ch))continue;
            const char* name=map_.actors.models[actor.model].name;
            if(strncmp(name,"c",1) || actor.progression_key==0)continue;
            addCaster(actorFeet(&map_.actors,i),!strcmp(name,"c2232") ? 1.5f : ds::visuals::SurfaceEffects::kHumanoidShadowRadius);
        }
        if(map_.actors.asylum_boss_spawned && map_.actors.asylum_boss_controller.hp()>0 &&
           map_.actors.world.onScreen(map_.actors.asylum_boss.handle()))addCaster(map_.actors.asylum_boss.feet(),1.5f);
        map_.surfaces.drawShadows(casters,count,map_.col_query,map_.coll,render_view,frame_state.vp,renderer.settings(),surface_fog,
                             map_.scene.data().info->fog_color,renderer.textures().dummy(),&rstats);
    }
    {
        CharDrawItem items[kMaxWorldInstances];
        // Map props remain drawable even in camera-only playback or if REMO actor loading fails.
        uint32_t n = map_.actors.world.buildDrawList(items, kMaxWorldInstances);
        const AnimHandle lift = map_.actors.world.animation(map_.actors.lift);  // invalid without a Firelink lift
        constexpr float kLiftClip[4] = {0, -1, 0, gameplay::firelink_lift::kShaftCeiling};
        for (uint32_t k = 0; k < n; k++) {
            for (int mi = 0; mi < map_.actors.model_count; mi++)
                if (map_.actors.models[mi].world_model == items[k].model) {
                    if(map_.crow_transfer.active() && map_.crow_transfer.scene()==100225 && !strcmp(map_.actors.models[mi].name,"n6270"))continue;
                    // A scene from data has its own people; the map's stand where the game left them.
                    if(map_.crow_transfer.telling() && (map_.actors.models[mi].name[0]=='c' || map_.actors.models[mi].name[0]=='n'))continue;
                    const Mat34& w = items[k].world;
                    if(island && !islandHolds(Vec3(w.m[0][3],w.m[1][3],w.m[2][3])))continue;
                    // Its clip fades it: Priscilla unseen, a body going up in souls.
                    const float shown=ds::gameplay::sourceOpacity(map_.actors.models[mi].data,unsigned(map_.actors.anim.clip(items[k].anim)),
                                                                  map_.actors.anim.time(items[k].anim));
                    if(shown<.02f)continue;
                    // Knight attachment bits are an offline packing convention, independent
                    // of NPC source display masks. Other c0000 instances retain their outfit.
                    CharacterDisplayMask display_mask=!strcmp(map_.actors.models[mi].name,"c0000")
                        ? knightNpcDisplayMask(items[k].disp_mask) : items[k].disp_mask;
                    if (!strcmp(map_.actors.models[mi].name, "c0000")) {
                        // REMO player/corpse parts follow the player form. Oscar and other
                        // source c0000 NPCs keep their human face independently of the player.
                        bool player_instance = false;
                        for (const auto& slot : map_.extra_remo_actors)
                            if (slot.player_appearance && slot.skin && slot.skin == items[k].skin)
                                player_instance = true;
                        if(player_instance)display_mask=equipmentDisplayMask(persistent_.progression);
                        // A REMO player slot draws no armor pack: keep its body whole instead.
                        display_mask = playerAppearanceMask(display_mask, !player_instance || persistent_.progression.human());
                    }
                    const float(*sh)[4] = charSh(Vec3(w.m[0][3], w.m[1][3], w.m[2][3]), mi == map_.actors.asylum_boss_model);
                    // A white phantom: pale, half transparent, with a light of its own.
                    float ghost_sh[3][4];
                    const bool ghost = phantomModel(map_.actors, mi);
                    if (ghost) {
                        for (int c = 0; c < 3; ++c)
                            for (int j = 0; j < 4; ++j) ghost_sh[c][j] = sh[c][j] * kPhantomScene + (j == 3 ? kPhantomGlow[c] : 0);
                        sh = ghost_sh;
                    }
                    renderer.setCharacterOpacity(ghost ? kPhantomOpacity * shown : shown);
                    renderer.setCharacterClip(lift && items[k].anim == lift ? kLiftClip : nullptr);
                    if (frame_state.active_camera)
                        renderer.drawCharacter(map_.actors.models[mi].gpu, items[k].skin, items[k].world, frame_state.eye,
                                               frame_state.camera_view, sh, display_mask, &rstats);
                    else
                        renderer.drawCharacter(map_.actors.models[mi].gpu, items[k].skin, items[k].world, frame_state.eye,
                                               frame_state.view_yaw, frame_state.view_pitch, sh, display_mask, &rstats);
                }
        }
        renderer.setCharacterOpacity(1);
        renderer.setCharacterClip(nullptr);
    }
    if(game_mode && !island)drawBreakables(frame_state);
    if(map_.crow_transfer.active())drawCrowTransfer(frame_state);
    // Chameleon: an object of the map stands where the player is.
    const auto& disguise = map_.actors.disguise;
    const bool in_disguise = disguise.armor && disguise.gpu.data;
    if (game_mode && !map_.crow_transfer.active() && draw_local_player && in_disguise) {
        const float(*sh)[4] = charSh(player.position(), false);
        if (frame_state.active_camera)
            renderer.drawCharacter(disguise.gpu, map_.actors.disguise_skin, player.drawnFeet(), player.yaw() + float(M_PI), frame_state.eye,
                                   frame_state.camera_view, sh, kCharacterMaskEnabled, &rstats);
        else
            renderer.drawCharacter(disguise.gpu, map_.actors.disguise_skin, player.drawnFeet(), player.yaw() + float(M_PI), frame_state.eye,
                                   frame_state.view_yaw, frame_state.view_pitch, sh, kCharacterMaskEnabled, &rstats);
    }
    if (game_mode && !map_.crow_transfer.active() && draw_local_player && !in_disguise) {
        const Model& m = map_.actors.models[map_.actors.player_model];
        // Hidden Body and the Ring of Fog (SpEffectVfxParam 8, halfCamouflage).
        float seen=player.combatSettings().sight < 1 ? kUnseenOpacity : 1.f;
        // A warp fades the player out (TAE 193 of its clip).
        if(player.actionClipId()==warp_source::kClip) {
            const CharacterData& view=playerView(&map_.actors);
            if(const int clip=animationIndex(view,warp_source::kClip);clip>=0)seen*=sourceOpacity(view,unsigned(clip),player.stateTime());
        }
        renderer.setCharacterOpacity(seen);
        // Hidden Weapon: nothing in the right hand.
        const auto* coat = coating_source::item(persistent_.player_.effects().coating().goods);
        const bool bare_hand = coat && coat->hidden;
        const bool hide_left=heldBow(persistent_.progression.weapon()) || persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand;
        CharacterDisplayMask equipment_mask=equipmentDisplayMask(persistent_.progression,hide_left);
        // The Short Bow is also baked into c0000 without its moving limbs: its own model replaces that mesh.
        const auto& rigs=map_.actors.weapon_rigs;
        const auto* right_item=supportedEquipment(persistent_.progression.weapon());
        if(right_item && right_item->display_bit<64 && (rigs[0].posed || bare_hand))equipment_mask&=~(CharacterDisplayMask(1)<<right_item->display_bit);
        const WornArmor worn = equippedArmor(persistent_.progression);
        if (!strcmp(m.name, "c0000")) {
            equipment_mask = playerAppearanceMask(equipment_mask, persistent_.progression.human(),
                                                  worn);
            if (!player_appearance_logged || rendered_player_human != persistent_.progression.human()) {
                rendered_player_human = persistent_.progression.human();
                player_appearance_logged = true;
                logf("player appearance: %s, mask=%016llx frame=%lu",
                     rendered_player_human ? "Human" : "Hollow", (unsigned long long)equipment_mask,
                     (unsigned long)frame);
            }
        }
        const float(*sh)[4] = charSh(player.position(), false);
        // c2500 and c0000 forward locomotion is game -Z (runtime +Z); gameplay headings use runtime -Z.
        if (frame_state.active_camera)
            renderer.drawCharacter(m.gpu, map_.actors.player_skin, player.drawnFeet(), player.yaw() + float(M_PI), frame_state.eye,
                                   frame_state.camera_view, sh, equipment_mask, &rstats);
        else
            renderer.drawCharacter(m.gpu, map_.actors.player_skin, player.drawnFeet(), player.yaw() + float(M_PI), frame_state.eye,
                                   frame_state.view_yaw, frame_state.view_pitch, sh, equipment_mask, &rstats);
        // Weapons whose mesh lives in a class pack: one draw per resident pack holding an equipped item,
        // with the player's skin, pose and transform and the pack's own mask (none for baked items).
        // A right-hand weapon held in the left hand (task 9) draws on player_left_skin: R_Weapon placed
        // on L_Weapon. Baked: a second c0000 draw with only its bit; pack: a left_hand pack draw.
        const uint32_t left_item=hide_left?0:persistent_.progression.shield();
        const CharacterDisplayMask left_baked=playerLeftWeaponMask(&map_.actors,left_item);
        const bool left_skin=(left_baked || leftWeaponPackMask(weaponPackGroup(left_item),left_item)) &&
                             updatePlayerLeftSkin(&map_.actors);
        if (left_skin && left_baked) {
            if (frame_state.active_camera)
                renderer.drawCharacter(m.gpu, map_.actors.player_left_skin, player.drawnFeet(), player.yaw() + float(M_PI), frame_state.eye,
                                       frame_state.camera_view, sh, left_baked, &rstats);
            else
                renderer.drawCharacter(m.gpu, map_.actors.player_left_skin, player.drawnFeet(), player.yaw() + float(M_PI), frame_state.eye,
                                       frame_state.view_yaw, frame_state.view_pitch, sh, left_baked, &rstats);
        }
        // Worn pack armor (ar_<id>.dsa): its own mesh on the player's skin; the body groups above
        // already hide what it covers.
        const CharacterDisplayMask armor_mask = armorPackMask(worn);
        for (const auto& armor : map_.actors.armor_packs) {
            if (!armor.armor || !armor.gpu.data) continue;
            if (frame_state.active_camera)
                renderer.drawCharacter(armor.gpu, map_.actors.player_skin, player.drawnFeet(), player.yaw() + float(M_PI), frame_state.eye,
                                       frame_state.camera_view, sh, armor_mask, &rstats);
            else
                renderer.drawCharacter(armor.gpu, map_.actors.player_skin, player.drawnFeet(), player.yaw() + float(M_PI), frame_state.eye,
                                       frame_state.view_yaw, frame_state.view_pitch, sh, armor_mask, &rstats);
        }
        // Bows, crossbows and whips: their own model, already posed on the hand bone.
        for (unsigned hand = 0; hand < (hide_left ? 1u : 2u); ++hand) {
            if (!rigs[hand].posed || !rigs[hand].gpu.data || (!hand && bare_hand)) continue;
            if (frame_state.active_camera)
                renderer.drawCharacter(rigs[hand].gpu, rigs[hand].skin, player.drawnFeet(), player.yaw() + float(M_PI), frame_state.eye,
                                       frame_state.camera_view, sh, kCharacterMaskEnabled, &rstats);
            else
                renderer.drawCharacter(rigs[hand].gpu, rigs[hand].skin, player.drawnFeet(), player.yaw() + float(M_PI), frame_state.eye,
                                       frame_state.view_yaw, frame_state.view_pitch, sh, kCharacterMaskEnabled, &rstats);
        }
        PlayerPackDraw pack_draws[WeaponPackResidency::kMaxPacks+1];
        const uint32_t pack_count=playerWeaponPackDraws(&map_.actors,bare_hand?0:persistent_.progression.weapon(),
            left_item,pack_draws,WeaponPackResidency::kMaxPacks+1);
        for (uint32_t i = 0; i < pack_count; ++i) {
            if (pack_draws[i].left_hand && !left_skin) continue;
            const Mat34* skin = pack_draws[i].left_hand ? map_.actors.player_left_skin : map_.actors.player_skin;
            if (frame_state.active_camera)
                renderer.drawCharacter(*pack_draws[i].gpu, skin, player.drawnFeet(), player.yaw() + float(M_PI),
                                       frame_state.eye, frame_state.camera_view, sh, pack_draws[i].mask, &rstats);
            else
                renderer.drawCharacter(*pack_draws[i].gpu, skin, player.drawnFeet(), player.yaw() + float(M_PI),
                                       frame_state.eye, frame_state.view_yaw, frame_state.view_pitch, sh, pack_draws[i].mask, &rstats);
        }
        renderer.setCharacterOpacity(1);
    }
    if(map_.surfaces_ready && cfg.water && !island)
        map_.surfaces.drawWater(render_view,frame_state.vp,renderer.settings(),surface_fog,map_.scene.data().info->fog_color,
                           map_.scene.data().envs[frame_state.env].sh,renderer.textures().dummy(),&rstats);
    // The map's see-through surfaces before everything that glows: most of them are dirt, moss and roots on a solid wall
    // or floor. None of the two writes depth, so whatever comes later covers what is in front of it.
    renderer.drawScene(map_.scene,map_.dl,render_view,map_.scene.data().envs[frame_state.env].sh,&rstats,SceneDrawPass::Transparent);
    if(map_.surfaces_ready && map_.lighting_on && !island) {
        uint32_t lit=0;
        for(uint32_t i=0;i<map_.light_data.flame_count;++i)
            if(const uint32_t flag=map_.light_data.flames[i].lit_flag;persistent_.progression.flag(flag) &&
               (flag!=gameplay::BonfireController::flagFor(1021960) || gameplay::BonfireController::revealed(1021960,persistent_.progression)))lit|=1u<<i;
        // Compose map and encounter emitters into the existing single bounded
        // pass. One GPU-buffer upload avoids reusing its storage twice in a frame.
        dsl::FlameRecord flames[dsl::kMaxFlames];
        const unsigned count=composeFlames(map_.actors,map_.light_data.flames,map_.light_data.flame_count,flames,&lit);
        map_.surfaces.drawBonfires(flames,count,lit,render_view,frame_state.vp,
                                  renderer.settings(),surface_fog,map_.scene.data().info->fog_color,renderer.textures().dummy(),&rstats);
    }
    if(map_.surfaces_ready && !island)
        map_.surfaces.drawEffects(&map_.strikes.cards(),render_view,frame_state.vp,renderer.settings(),surface_fog,map_.scene.data().info->fog_color,
                                  renderer.textures().dummy(),&rstats);
    if(primary && map_.surfaces_ready && game_mode && frame%300u==0) {
        const auto& sf=map_.surfaces.frameInfo();const Vec3 feet=player.position();
        logf("visual submit frame=%lu player=(%.3f %.3f %.3f) shadow_candidates=%lu supported=%lu ground_misses=%lu rejected_sectors=%lu shadow_vertices=%lu first_ground=(%.3f %.3f %.3f) alpha=%.3f water_patches=%lu shadow_queries=%lu clipped_rays=%lu receiver_overflows=%lu",
             (unsigned long)frame,feet.x,feet.y,feet.z,(unsigned long)sf.shadow_candidates,
             (unsigned long)sf.shadow_casters,(unsigned long)sf.shadow_ground_misses,
             (unsigned long)sf.shadow_rejected_sectors,(unsigned long)sf.shadow_vertices,
             sf.first_shadow_ground.x,sf.first_shadow_ground.y,sf.first_shadow_ground.z,
             sf.first_shadow_alpha,(unsigned long)sf.water_patches,
             (unsigned long)sf.shadow_queries,(unsigned long)sf.shadow_clipped_rays,(unsigned long)sf.shadow_receiver_overflows);
    }
    if(map_.surfaces_ready && game_mode)
        map_.surfaces.drawProjectiles(map_.actors.projectiles,map_.actors.soul_masses,render_view,renderer.settings(),surface_fog,
                                      map_.scene.data().info->fog_color,renderer.textures().dummy(),&rstats);
    if(map_.surfaces_ready && game_mode) {
        Mat34 hand{};const Mat34* held=nullptr;auto& a=map_.actors;
        if(bomb_use.active() && bomb_use.style()==0 && bomb_use.goods()!=296 && a.player_model>=0 && a.scratch_model) { // Lob items only: no skull model, and the talisman is no bomb
            const auto& cd=playerView(&a);
            CharTransform t;t.position=player.drawnFeet();quatFromYaw(player.yaw()+float(M_PI),t.rotation);
            const Mat34 world=transformMatrix(t);const PoseSource pose{nullptr,{},a.scratch_model};
            for(unsigned i=0;i<cd.dummy_count;++i)if(cd.dummies[i].ref_id==17) {
                Vec3 point;Mat34 bone;
                if(pose.bone(cd.dummies[i].bone,&bone) && dummyWorldPosition(cd,i,pose,world,&point)) {
                    hand=mul34(world,bone);hand.m[0][3]=point.x;hand.m[1][3]=point.y;hand.m[2][3]=point.z;held=&hand;
                }
                break;
            }
        }
        map_.surfaces.drawBombs(a.projectiles,render_view,renderer.settings(),surface_fog,
            map_.scene.data().info->fog_color,renderer.textures().dummy(),held,bomb_use.goods()==297?1:0,bomb_use.elapsed(),&rstats);
    }
    if(map_.surfaces_ready && game_mode && map_.surfaces.treasuresReady() && !island) {
        auto& a=map_.actors;
        auto treasures=visuals::treasurePresentation(persistent_.progression,
            a.starting_cell_corpse && a.world.visible(a.starting_cell_corpse),frame_state.treasures);
        for(unsigned j=0;j<treasures.count;++j) {
            auto& point=treasures.points[j];if(!point.entity)continue;
            for(int i=0;i<a.actor_count;++i) {
                const auto& actor=a.actors[i];
                if(actor.progression_key!=point.entity || !actor.dead || !a.world.visible(actor.ch) || actor.model<0)continue;
                const auto& model=a.models[actor.model];Mat34 bone;
                if(model.treasure_bone>=0 && a.world.boneWorldTransform(actor.ch,model.treasure_bone,&bone)) {
                    const auto& p=model.treasure_local;
                    point.position={bone.m[0][0]*p.x+bone.m[0][1]*p.y+bone.m[0][2]*p.z+bone.m[0][3],
                        bone.m[1][0]*p.x+bone.m[1][1]*p.y+bone.m[1][2]*p.z+bone.m[1][3],
                        bone.m[2][0]*p.x+bone.m[2][1]*p.y+bone.m[2][2]*p.z+bone.m[2][3]};
                }
                break;
            }
        }
        for(unsigned i=0;i<map_.path_stones.count() && treasures.count<visuals::TreasureFrame::kCapacity;++i) {
            visuals::TreasurePoint point;point.position=map_.path_stones.at(i);point.stone=true;
            treasures.points[treasures.count++]=point;
        }
        // Corpse treasures inside breakable props shine once the prop is broken (EMEVD 11010400).
        for(unsigned i=0;i<breakable_treasure::kHiddenCount;++i) {
            const auto& h=breakable_treasure::kHidden[i];
            if(!hiddenTreasureEnabled(i) || persistent_.progression.flag(breakable_treasure::kItems[h.first_item].flag))continue;
            if(treasures.count<visuals::TreasureFrame::kCapacity)
                treasures.points[treasures.count++]={vec3(h.anchor),0,breakable_treasure::kItems[h.first_item].lot,false};
            else ++treasures.overflow;
        }
        const auto coating=playerCoatingFrame();
        const auto& effect=persistent_.player_.effects().coating();
        if(primary && cfg.combat_log && coating.count && frame%120u==0)
            logf("coating visual goods=%lu weapon=%lu dummy206=%u age=%.6f first=(%.6f %.6f %.6f) frame=%lu",
                (unsigned long)effect.goods,(unsigned long)effect.weapon,coating.count,coating.age,
                coating.points[0].x,coating.points[0].y,coating.points[0].z,(unsigned long)frame);
        if(primary && cfg.combat_log && frame%120u==0 && treasure_witnesses<16) {
            ++treasure_witnesses;
            logf("treasure witness frame=%lu map=%lu count=%u unsupported=%u overflow=%u recovery=%u saved_drops=%u",
                (unsigned long)frame,(unsigned long)persistent_.progression.currentMap(),treasures.count,treasures.unsupported,
                treasures.overflow,unsigned(persistent_.progression.recoveryOnCurrentMap()),unsigned(persistent_.progression.enemyLootCount()));
            logf("treasure camera eye=(%.4f %.4f %.4f) feet=(%.4f %.4f %.4f) yaw=%.4f pitch=%.4f fov=%.4f",
                 frame_state.eye.x,frame_state.eye.y,frame_state.eye.z,player.position().x,player.position().y,player.position().z,
                 frame_state.view_yaw,frame_state.view_pitch,frame_state.view_fov);
            for(unsigned j=0;j<treasures.count && j<3;++j){const auto& t=treasures.points[j];
                logf("treasure anchor entity=%lu lot=%lu recovery=%u xyz=(%.5f %.5f %.5f)",
                     (unsigned long)t.entity,(unsigned long)t.lot,unsigned(t.recovery),t.position.x,t.position.y,t.position.z);}

        }
        dropUnseen(&treasures,render_view,frame_state.vp,visuals::fogEnd(renderer.settings()));
        map_.surfaces.drawTreasures(treasures,render_view,renderer.settings(),surface_fog,
            map_.scene.data().info->fog_color,renderer.textures().dummy(),&rstats,coating);
    }
    if(map_.surfaces_ready && game_mode) {
        const auto& gates=frame_state.fog_gates;
        if(!island)map_.surfaces.drawGates(gates,render_view,renderer.settings(),surface_fog,
            map_.scene.data().info->fog_color,renderer.textures().dummy(),&rstats);
        if(primary && cfg.combat_log && gates.count && fog_witnesses<64 && frame%30u==0) {
            ++fog_witnesses;const auto feet=player.position();
            logf("fog witness frame=%lu eye=%.6f,%.6f,%.6f yaw=%.6f pitch=%.6f fov=%.3f feet=%.6f,%.6f,%.6f player_yaw=%.6f age=%.6f,%.6f enabled=%u,%u keys=%lu,%lu count=%u grounded=%u clip=%lu time=%.6f",
                (unsigned long)frame,frame_state.eye.x,frame_state.eye.y,frame_state.eye.z,frame_state.view_yaw,frame_state.view_pitch,frame_state.view_fov,
                feet.x,feet.y,feet.z,player.yaw(),map_.surfaces.gateAge(gates.instances[0].entity),map_.surfaces.gateAge(gates.instances[1].entity),
                unsigned(gates.instances[0].enabled),unsigned(gates.instances[1].enabled),(unsigned long)gates.instances[0].entity,(unsigned long)gates.instances[1].entity,gates.count,
                unsigned(player.grounded()),(unsigned long)player.actionClipId(),player.actionClipTime());
        }
    }
    if(rstats.invalid_draws && (last_invalid_draw_report==~0u || frame-last_invalid_draw_report>=60u)) {
        logf("renderer rejected invalid draw ranges: frame=%lu count=%lu",
             (unsigned long)frame,(unsigned long)rstats.invalid_draws);
        last_invalid_draw_report=frame;
    }
    if(game_mode && !map_.crow_transfer.active()) {
        // Fade covers water, shadows, characters and transparency; HUD remains on top.
        float fade = fade_in / kFadeIn;
        if (dead_time >= 0)
            fade = (dead_time - player.combatSettings().death_time - kDeathHold) / kDeathFade;
        renderer.drawFade(fade);
    } else if(map_.crow_transfer.telling())
        renderer.drawFade(map_.crow_transfer.story().darkness(map_.crow_transfer.cutIndex(),map_.crow_transfer.time()));
    renderer.clearCharacterKeyLight();
    renderer.finishWorld(&rstats);
    // Black after a scene that may be the last one: nothing of the game shows.
    if (ui_active && !map_.crow_transfer.active() && fade_in<=kFadeIn) {
        uint64_t ui_t0 = ticks();
        ui_renderer.renderUpperHud(ui);
        frame_state.ui_upper_ms += msSince(ui_t0);
    } else if(ui_active && map_.crow_transfer.telling())drawStoryLine();
}
}
