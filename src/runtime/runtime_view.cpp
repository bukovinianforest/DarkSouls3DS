#include "game_runtime.h"
#include "gameplay/progression/parish_bell_source.h"
namespace ds::runtime {
void GameRuntime::traceCamera() {
    const auto& c=map_.adjacent_camera.contacts();
    if(!map_.adjacent_camera.loaded() || !c.adjacent_hits || camera_reports_>=24 ||
       (camera_reports_ && frame-camera_last_report_<30))return;
    camera_last_report_=frame;++camera_reports_;
    const Vec3 eye=follow.position(),focus=follow.focus();
    ds::app::logf("merchant camera contact: map=%s frame=%lu eye=%.5f,%.5f,%.5f focus=%.5f,%.5f,%.5f dist=%.5f rays=%lu adjacent_hits=%lu part=%s hit=%.5f normal_bytes=%lu linear_free=%lu",
        cfg.map,(unsigned long)frame,eye.x,eye.y,eye.z,focus.x,focus.y,focus.z,follow.collisionDistance(),
        (unsigned long)c.queries,(unsigned long)c.adjacent_hits,map_.adjacent_camera.data().parts[c.part].name,c.nearest,
        (unsigned long)map_.adjacent_camera.residentBytes(),(unsigned long)linearSpaceFree());
}

using namespace ds::app;
namespace {
constexpr float kShotSubjectRadius=6.0f;  // the farthest root stands for a body or the bell, not a point
constexpr float kShotIslandRadius=20.0f;   // map pieces with a chunk this close to the subject are filmed,
constexpr float kShotIslandSpan=50.0f;     // when no side of the whole piece is longer than this
constexpr float kStoryFarthest=90.0f;      // a scene from data: no island, and the wall of fog no farther than this
constexpr float kShotMaxDraw=480.0f;       // draw-list depth keys stay exact to 512 m
// Scenes whose far cuts film past the wall. The crow scenes keep the gameplay range: their far cuts
// follow the crow out over the map (73-734 m) under the tighter REMO geometry budget, unchecked.
bool filmsPastFogWall(uint32_t scene) { return scene==gameplay::parish_bell_source::kCutscene; }
}
GameRuntime::ViewRange GameRuntime::viewRange(unsigned cut_index) const {
    ViewRange gameplay;
    gameplay.draw=cfg.draw_distance;gameplay.zfar=map_.rset.zfar;gameplay.fog_far=map_.rset.fog_far;
    if(!map_.rset.fog_wall || !map_.crow_transfer.active() || !(filmsPastFogWall(map_.crow_transfer.scene()) || map_.crow_transfer.telling()) ||
       cut_index>=map_.crow_transfer.cutCount() || cinematicVideoCovers(cut_index))return gameplay;
    const auto& shot=map_.crow_transfer.shot(cut_index);
    const float gameplay_clear=fogWallClearDistance(gameplay.fog_far);
    // A cut of a scene without people shows the place itself: as far as a scene may look.
    const float clear=map_.crow_transfer.telling() && !(shot.reach>0) ? kStoryFarthest : shot.reach+kShotSubjectRadius;
    if(!(clear>gameplay_clear))return gameplay;
    // The same ramp as the gameplay wall, behind the island; the draw distance reaches the depth
    // where it is opaque in a screen corner of the widest frame of the cut.
    ViewRange r;
    // A scene from data plays on the ground its people stand on, which an island leaves out when the piece is wide:
    // it is filmed like gameplay, the wall of fog just behind the farthest of them.
    const float wall=gameplay.fog_far-gameplay_clear;
    if(map_.crow_transfer.telling())r.clear=std::min(clear,kStoryFarthest-wall);
    else {r.island=kShotIslandRadius;r.focus=shot.subject;r.clear=shot.reach+kShotIslandRadius;}
    r.fog_far=r.clear+wall;
    r.draw=std::min(kShotMaxDraw,r.fog_far/fogEdgeDepthFactor(shot.fov*180.0f/float(M_PI),400.0f/240.0f));
    if(!(r.draw>gameplay.draw) || !(r.fog_far<r.draw))return gameplay;
    r.zfar=r.draw+(gameplay.zfar-gameplay.draw);
    return r;
}
void GameRuntime::updateIsland(const ViewRange& range, const VisParams& view) {
    if(!(range.island>0)) {island_=CinematicIsland{};return;}
    if(island_.count && island_.radius==range.island && island_.focus.x==range.focus.x &&
       island_.focus.y==range.focus.y && island_.focus.z==range.focus.z)return;
    island_=CinematicIsland{};island_.focus=range.focus;island_.radius=range.island;
    const SceneData& d=map_.scene.data();
    auto drawable=[&](const dsf::Chunk& ch,uint32_t i) {
        return ch.category!=dsf::kCatBackground && (view.category_mask&(1u<<ch.category)) &&
               map_.scene.chunkContext(i,view.draw_groups,view.use_draw_groups)!=-2;
    };
    // Pieces touching the focus, then each one's extent over all of its chunks.
    struct Piece { uint16_t part; float mn[3], mx[3]; };
    Piece pieces[16];unsigned piece_count=0;bool capped=false;
    auto find=[&](uint16_t part) {unsigned k=0;while(k<piece_count && pieces[k].part!=part)++k;return k;};
    for(uint32_t i=0;i<d.chunk_count;++i) {
        const auto& ch=d.chunks[i];
        if(!drawable(ch,i) || distanceToAabbSq(range.focus,ch.aabb_min,ch.aabb_max)>range.island*range.island)continue;
        if(find(ch.part)<piece_count)continue;
        if(piece_count==16) {capped=true;continue;}
        Piece& p=pieces[piece_count++];p.part=ch.part;
        for(int a=0;a<3;++a) {p.mn[a]=ch.aabb_min[a];p.mx[a]=ch.aabb_max[a];}
    }
    for(uint32_t i=0;i<d.chunk_count;++i) {
        const auto& ch=d.chunks[i];const unsigned k=find(ch.part);
        if(k==piece_count || !drawable(ch,i))continue;
        for(int a=0;a<3;++a) {pieces[k].mn[a]=std::fmin(pieces[k].mn[a],ch.aabb_min[a]);pieces[k].mx[a]=std::fmax(pieces[k].mx[a],ch.aabb_max[a]);}
    }
    auto whole=[&](const Piece& p) {
        for(int a=0;a<3;++a)if(p.mx[a]-p.mn[a]>kShotIslandSpan)return false;
        return true;
    };
    uint64_t coarse=0;
    for(uint32_t i=0;i<d.chunk_count;++i) {
        const auto& ch=d.chunks[i];const unsigned k=find(ch.part);
        if(k==piece_count || !whole(pieces[k]) || !drawable(ch,i))continue;
        if(island_.chunk_count==32) {capped=true;continue;}
        unsigned c=0;while(c<island_.count && island_.cells[c]!=ch.cell)++c;
        if(c==island_.count) {
            if(island_.count==8) {capped=true;continue;}
            island_.cells[island_.count++]=ch.cell;
            coarse+=d.cells[ch.cell].blob_size[1] ? d.cells[ch.cell].blob_size[1] : d.cells[ch.cell].blob_size[0];
        }
        island_.chunks[island_.chunk_count++]=i;
    }
    logf("cinematic island: focus=(%.2f %.2f %.2f) radius=%.0f m pieces=%u chunks=%u cells=%u%s coarse=%lu KiB (scene %lu cut %lu)",
         range.focus.x,range.focus.y,range.focus.z,range.island,piece_count,island_.chunk_count,island_.count,capped ? " (capped)" : "",
         (unsigned long)(coarse/1024),(unsigned long)map_.crow_transfer.scene(),(unsigned long)map_.crow_transfer.cut());
    for(unsigned k=0;k<piece_count;++k)
        logf("cinematic island piece: %s %.1fx%.1fx%.1f m %s",d.parts[pieces[k].part].name,pieces[k].mx[0]-pieces[k].mn[0],
             pieces[k].mx[1]-pieces[k].mn[1],pieces[k].mx[2]-pieces[k].mn[2],whole(pieces[k]) ? "filmed" : "left to the fog");
}
void GameRuntime::islandView(const VisParams& view, const Vec3& focus, float radius, VisParams* out) const {
    // A lookahead view centred on the island: its cells are admitted at any distance from the camera
    // and stay while the cut lasts, also when the subject leaves the frame for a moment.
    *out=view;
    out->eye=focus;out->draw_distance=radius;out->lod1_distance=0;
    for(auto& plane:out->frustum.p) {plane[0]=plane[1]=plane[2]=0;plane[3]=1;}
}
void GameRuntime::filterIsland(DrawList* list) const {
    if(!island_.count || !list || !list->items)return;
    const SceneData& d=map_.scene.data();uint32_t out=0;
    for(uint32_t i=0;i<list->count;++i) {
        const auto item=list->items[i];
        if(item.chunk>=d.chunk_count)continue;
        unsigned k=0;while(k<island_.chunk_count && island_.chunks[k]!=item.chunk)++k;
        if(k<island_.chunk_count)list->items[out++]=item;
    }
    list->count=out;
}
bool GameRuntime::islandHolds(const Vec3& point) const {
    if(!island_.count)return true;
    const Vec3 d=point-island_.focus;
    return dot(d,d)<=island_.radius*island_.radius;
}
float GameRuntime::viewFar(const ViewRange& range) const {
    // Behind a fog wall the backdrop is the fog colour, so the view ends where fog is complete.
    return map_.rset.fog_wall ? std::min(range.draw,fogCompleteDepth(range.fog_far,map_.rset.znear,range.zfar)) : range.draw;
}
void GameRuntime::applyViewRange(const ViewRange& range) {
    const RenderSettings& s=renderer.settings();
    if(s.zfar==range.zfar && s.fog_far==range.fog_far && s.fog_wall_clear==range.clear)return;
    // Lighting first: the renderer rebuilds its world fog records from it.
    if(map_.lighting_on)map_.lighting.setViewRange(range.zfar,range.fog_far,range.clear);
    renderer.setViewRange(range.zfar,range.fog_far,range.clear);
    logf("view range: %s draw %.1f m, fog clear %.1f m, opaque %.1f m, far plane %.1f m (scene %lu cut %lu)",
         range.clear>0 ? "cinematic" : "gameplay",range.draw,range.clear>0 ? range.clear : fogWallClearDistance(range.fog_far),
         range.fog_far,range.zfar,(unsigned long)(map_.crow_transfer.active() ? map_.crow_transfer.scene() : 0),
         (unsigned long)(map_.crow_transfer.active() ? map_.crow_transfer.cut() : 0));
}
void GameRuntime::prepareView(Frame& frame_state) {
    if (map_.actors.starting_cell_corpse && !diagnostic_mode)
        map_.actors.world.setVisible(map_.actors.starting_cell_corpse,
                                !persistent_.progression.flag(kAsylumCompletionFlag));
    if (opening_handoff && game_mode && !paused) {
        constexpr float kHandoffDuration = 0.75f;
        opening_handoff_elapsed = std::fmin(kHandoffDuration, opening_handoff_elapsed + frame_state.dt);
        const float t = opening_handoff_elapsed / kHandoffDuration;
        map_.cameras.setPosition(map_.handoff_target_camera, follow.position());
        map_.cameras.setYawPitch(map_.handoff_target_camera, follow.yaw(), follow.pitch());
        map_.cameras.setFov(map_.handoff_target_camera, cfg.fov * float(M_PI) / 180.0f);
        float target_rotation[4];
        map_.cameras.rotation(map_.handoff_target_camera, target_rotation);
        float rotation[4];
        remo::slerp(opening_handoff_from_rotation, target_rotation, t, rotation);
        const Vec3 target = follow.position();
        map_.cameras.setPosition(map_.diagnostic_camera,
                            Vec3(opening_handoff_from_position.x + (target.x - opening_handoff_from_position.x) * t,
                                 opening_handoff_from_position.y + (target.y - opening_handoff_from_position.y) * t,
                                 opening_handoff_from_position.z + (target.z - opening_handoff_from_position.z) * t));
        map_.cameras.setRotation(map_.diagnostic_camera, rotation);
        map_.cameras.setFov(map_.diagnostic_camera, opening_handoff_from_fov +
            (cfg.fov * float(M_PI) / 180.0f - opening_handoff_from_fov) * t);
        if (opening_handoff_elapsed >= kHandoffDuration) {
            map_.cameras.destroy(map_.diagnostic_camera);
            map_.cameras.destroy(map_.handoff_target_camera);
            map_.diagnostic_camera = CameraHandle();
            map_.handoff_target_camera = CameraHandle();
            opening_handoff = false;
            logf("REMO camera handoff: ThirdPersonCamera active");
        }
    }
    // No renderer or ThirdPersonCamera changes: precision aim uses one public camera.
    if(bow_aim.active() && game_mode && !diagnostic_mode && !opening_handoff && !paused &&
       (!map_.cameras.active() || map_.cameras.active()==map_.bow_camera)) {
        map_.cameras.setPosition(map_.bow_camera,bow_aim.eye());
        map_.cameras.setYawPitch(map_.bow_camera,bow_aim.yaw(),bow_aim.pitch());
        map_.cameras.setFov(map_.bow_camera,bow_aim.settings.fov*float(M_PI)/180.0f);
        map_.cameras.setActive(map_.bow_camera);
    } else if(map_.cameras.active()==map_.bow_camera) {bow_aim.reset();map_.cameras.setActive({});}
    frame_state.eye= game_mode ? follow.position() : cam.position();
    frame_state.view_yaw= game_mode ? follow.yaw() : cam.yaw();
    frame_state.view_pitch= game_mode ? follow.pitch() : cam.pitch();
    frame_state.view_fov= cfg.fov;
    frame_state.active_camera= map_.cameras.active();
    frame_state.camera_view= viewMatrix(frame_state.eye, frame_state.view_yaw, frame_state.view_pitch);

    if (frame_state.active_camera) {
        map_.cameras.position(frame_state.active_camera, &frame_state.eye);
        map_.cameras.viewMatrix(frame_state.active_camera, &frame_state.camera_view);
        map_.cameras.basis(frame_state.active_camera, &frame_state.camera_basis);
        map_.cameras.yawPitch(frame_state.active_camera, &frame_state.view_yaw, &frame_state.view_pitch);  // telemetry/audio only
        frame_state.view_fov = map_.cameras.fov(frame_state.active_camera) * 180.0f / float(M_PI);
    }
    renderer.setFov(frame_state.view_fov);
    const bool stereo_before=renderer.eyeCount()==2;
    // A pre-rendered frame has no depth: both eyes would show the same image.
    renderer.setStereoSlider(cinematicVideoFrame()?0:osGet3DSliderState());
    if(stereo_before!=(renderer.eyeCount()==2)) {
        const auto& eyes=renderer.stereoSubmitStats();
        logf("stereo: eyes=%u half_separation=%.5f convergence=%.2f shared_target=1 overlap=%u "
             "right_eyes_since_toggle overlapped=%lu waited=%lu cmdbuf_full=%lu",
             renderer.eyeCount(),renderer.stereoHalf(),kStereoConvergence,unsigned(renderer.stereoOverlap()),
             (unsigned long)eyes.overlapped,(unsigned long)eyes.waited,(unsigned long)eyes.full);
        renderer.resetStereoSubmitStats();
    }
    // Like the game, keep the last collision the camera was over (flying or inside walls keeps it).
    const Vec3 above = game_mode ? player.position() + Vec3(0, 1.6f, 0) : frame_state.eye;
    const int probe = map_encounter::active() && map_.col_query.valid() ? ds::visuals::visualPartBelow(map_.col_query, map_.coll, above)
                                                                       : currentPart(map_.world, above, world_maps::is(cfg.map,world_maps::Asylum));
    if (probe >= 0) last_part = probe;
    frame_state.part= last_part;
    frame_state.env= int(map_.scene.data().info->default_env);

    const ViewRange range=viewRange(map_.crow_transfer.active() ? map_.crow_transfer.cutIndex() : ~0u);
    applyViewRange(range);
    frame_state.vp.eye = frame_state.eye;
    frame_state.vp.draw_distance = range.draw;
    frame_state.vp.lod1_distance = cfg.lod1_distance;
    frame_state.vp.use_draw_groups = use_groups;
    std::memset(frame_state.vp.draw_groups,0,sizeof(frame_state.vp.draw_groups));
    if (frame_state.part >= 0) {
        memcpy(frame_state.vp.draw_groups, map_.coll.parts[frame_state.part].display_groups, sizeof(frame_state.vp.draw_groups));
        if (map_.coll.parts[frame_state.part].env_index >= 0 && uint32_t(map_.coll.parts[frame_state.part].env_index) < map_.scene.data().env_count)
            frame_state.env = map_.coll.parts[frame_state.part].env_index;
    }
    if(map_.crow_transfer.active())
        if(const uint32_t* groups=map_.crow_transfer.displayGroups()) {
            frame_state.vp.use_draw_groups=use_groups;
            memcpy(frame_state.vp.draw_groups,groups,sizeof(frame_state.vp.draw_groups));
        }
    frame_state.vp.category_mask = markers ? 0xF : (0xF & ~(1u << dsf::kCatMarker));
    frame_state.vp.chunk_major = cfg.chunk_major;
    frame_state.vp.front_to_back = cfg.front_to_back;
    updateIsland(range, frame_state.vp);
    frame_state.update_ms= msSince(frame_state.t0);
    lock_log.flush();
    combat_log.flush();
    if (cfg.log_bench > 0 && frame % uint32_t(cfg.log_bench) == 0) {
        const uint64_t t_log = ticks();
        const int lines = frame % (uint32_t(cfg.log_bench) * 10) == 0 ? 4 : 1;
        for (int k = 0; k < lines; k++)
            logf("log bench: frame %lu line %d/%d eye %.2f %.2f %.2f, %lu chars visible, update %.2f ms",
                 (unsigned long)frame, k + 1, lines, frame_state.eye.x, frame_state.eye.y, frame_state.eye.z, (unsigned long)map_.actors.visible, frame_state.update_ms);
        const float ms = msSince(t_log);
        log_bench.lines += uint32_t(lines);
        log_bench.calls++;
        log_bench.total_ms += ms;
        log_bench.max_ms = std::fmax(log_bench.max_ms, ms);
    }

    // Build once for streaming priority and drawing. Keep its cost in cull_ms
    // so moving it before streaming does not change the CSV column meaning.
    const uint64_t visibility_start = ticks();
    // Fog changes surface colour, not visibility. Even a fully fogged object
    // occludes the unfogged background; removing it changes the visible scene.
    const float view_far = viewFar(range);
    if (frame_state.active_camera)
        frame_state.vp.frustum.buildBasis(frame_state.eye, frame_state.camera_basis.forward, frame_state.camera_basis.right, frame_state.camera_basis.up,
                              frame_state.view_fov * float(M_PI) / 180.0f, 400.0f / 240.0f, map_.rset.znear, view_far);
    else
        frame_state.vp.frustum.build(frame_state.eye, frame_state.view_yaw, frame_state.view_pitch, frame_state.view_fov * float(M_PI) / 180.0f, 400.0f / 240.0f,
                         map_.rset.znear, view_far);
    expandStereoFrustum(frame_state.vp.frustum,renderer.stereoHalf(),map_.rset.znear,view_far);
    if (diagnostic_mode && map_.stream_preview_camera) {
        // Reuse the source camera sampler at 10 Hz. This never advances the
        // actual sequence, actors, events, or active camera. Only nearby
        // future-view geometry is admitted, below every current-view request.
        const float clock = map_.cutscene_diagnostic.sequenceTime();
        const uint32_t cut = map_.cutscene_diagnostic.trackId();
        if (cut != stream_preview_cut || clock >= stream_preview_refresh) {
            CutsceneCameraPose ahead; float rotation[4]; CameraBasis basis{};
            stream_preview_ready = map_.cutscene_diagnostic.sampleAhead(.8f, &ahead, rotation) &&
                map_.cameras.setPosition(map_.stream_preview_camera, ahead.position) &&
                map_.cameras.setRotation(map_.stream_preview_camera, rotation) && map_.cameras.basis(map_.stream_preview_camera, &basis);
            if (stream_preview_ready) {
                stream_preview = frame_state.vp;
                stream_preview.eye = ahead.position;
                stream_preview.draw_distance = std::min(cfg.draw_distance, cfg.lod1_distance);
                stream_preview.frustum.buildBasis(ahead.position, basis.forward, basis.right, basis.up,
                    ahead.fov, 400.0f/240.0f, map_.rset.znear, stream_preview.draw_distance);
                const int future_part = currentPart(map_.world, ahead.position, world_maps::is(cfg.map,world_maps::Asylum));
                if (future_part >= 0) {
                    stream_preview.use_draw_groups = use_groups;
                    memcpy(stream_preview.draw_groups, map_.coll.parts[future_part].display_groups,
                           sizeof(stream_preview.draw_groups));
                }
            }
            stream_preview_cut = cut;
            stream_preview_refresh = clock + .1f;
        }
    } else if (!diagnostic_mode && map_.crow_transfer.active()) {
        // The cut's island, or the next cut's while this one has none: resident at the cut boundary.
        const ViewRange next=range.island>0 ? range : viewRange(map_.crow_transfer.cutIndex()+1);
        stream_preview_ready = next.island>0;
        if(stream_preview_ready)islandView(frame_state.vp, next.focus, next.island, &stream_preview);
    } else stream_preview_ready = false;
    const float visibility_ms = msSince(visibility_start);
    // --- streaming ------------------------------------------------------------------------
    map_.scfg.visibility = &frame_state.vp;
    map_.scfg.prefetch_visibility = stream_preview_ready ? &stream_preview : nullptr;
    // A pre-rendered cut draws no world: the SD card is the video's, and the resident geometry
    // stays as the last cut left it for the cuts and gameplay after it.
    if (!cinematicVideoFrame())
        map_.scene.updateStreaming(frame_state.eye, map_.scfg, &map_.sstats, ticks, kTicksPerMs);
    map_.scfg.visibility = nullptr;
    map_.scfg.prefetch_visibility = nullptr;

    // --- scene preparation ----------------------------------------------------------------
    frame_state.t0 = ticks();
    if (cinematicVideoFrame()) map_.dl.count = 0;
    else map_.scene.buildDrawList(frame_state.vp, &map_.dl);
    if(cfg.combat_log && streaming_witnesses<16 && frame%120u==0) {
        ++streaming_witnesses;
        logf("stream coverage frame=%lu needed=%lu resident=%lu required_bytes=%llu budget_bytes=%lu budget_blocks=%lu pending_visible_read=%u draws=%lu geometry_bytes=%lu",
            (unsigned long)frame,(unsigned long)map_.sstats.visible_cells,(unsigned long)map_.sstats.resident_visible_cells,
            (unsigned long long)map_.sstats.visible_coverage_bytes,(unsigned long)map_.scfg.geometry_budget,
            (unsigned long)map_.sstats.visible_budget_blocks,unsigned(map_.sstats.visible_read_pending),
            (unsigned long)map_.dl.count,(unsigned long)map_.scene.geometryBytes());
    }
    if(map_.dl.detail_fallback_chunks) {
        ++detail_fallback_frames;
        detail_fallback_peak=std::max(detail_fallback_peak,map_.dl.detail_fallback_chunks);
        if(frame%120u==0u)
            logf("renderer detail fallback: frame=%lu chunks=%lu nearest=%.2f loaded=%lu/%lu bytes=%lu loading=%u",
                 (unsigned long)frame,(unsigned long)map_.dl.detail_fallback_chunks,map_.dl.nearest_detail_fallback,
                 (unsigned long)map_.sstats.loaded_blobs[0],(unsigned long)map_.sstats.loaded_blobs[1],
                 (unsigned long)map_.sstats.geometry_bytes,unsigned(map_.sstats.loading));
    }
    if (world_maps::is(cfg.map,world_maps::Asylum)) filterAsylumSceneObjects(map_.scene.data(), persistent_.progression, &map_.dl);
    map_.crow_transfer.filterWorldDraws(map_.scene.data(),&map_.dl);
    filterIsland(&map_.dl);
    if(map_.actors.world.valid(map_.actors.source_shortcut_ladder)) {
        const auto& scene=map_.scene.data();uint32_t out=0;
        for(uint32_t i=0;i<map_.dl.count;++i){const auto item=map_.dl.items[i];
            if(item.chunk<scene.chunk_count){const auto part=scene.chunks[item.chunk].part;
                if(part<scene.part_count && scene.parts[part].kind==dsf::kPartObject && scene.parts[part].entity_id==1011149 && !std::strcmp(scene.parts[part].name,"o1208"))continue;}
            map_.dl.items[out++]=item;
        }
        map_.dl.count=out;
    }
    if (diagnostic_mode) {
        CharView char_view;
        char_view.eye = frame_state.vp.eye;
        char_view.frustum = frame_state.vp.frustum;
        char_view.draw_distance = frame_state.vp.draw_distance;
        char_view.px_per_unit = cfg.anim_lod ? 120.0f / std::tan(cfg.fov * float(M_PI) / 360.0f) : 1e9f;
        char_view.use_draw_groups = frame_state.vp.use_draw_groups;
        memcpy(char_view.draw_groups, frame_state.vp.draw_groups, sizeof(char_view.draw_groups));
        map_.actors.world.updateVisibility(char_view);
        // Normal actor updates are suspended during REMO. Evaluate retained map props at
        // their existing animation time so their closed poses have valid skin palettes.
        map_.actors.anim.evaluate();
    }
    frame_state.cull_ms= msSince(frame_state.t0) + visibility_ms;
    frame_state.t0 = ticks();
}
}
