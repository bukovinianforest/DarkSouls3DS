// Source-lighting preview for the Old 3DS: a standalone app (LightingPreview.3dsx, CMake option
// DS_LIGHTING_PREVIEW) that shows fixed Undead Asylum viewpoints (lighting_views.cpp) with characters,
// first with the renderer's original lighting (OFF), then with lighting.dsl (ON). Nothing of the game
// (src/main.cpp) runs. It reads its own copy of one converted map directory,
//   sdmc:/3ds/LightingPreview/m18_01_00_00/   scene.dsm, textures/, collision.dsc, lighting.dsl,
//                                             chars/c0000/, chars/c2500/, chars/c2232/ (each optional)
// and writes preview.log there at start and at exit only (no SD writes while measuring).
//
// The render setup is the game's: RenderSettings (fov 55, zfar = draw distance + 20, fog 0.3..1 x draw
// distance), the collision part under the player + 1.6 m picks the draw groups and the scene's ENVL SH,
// streaming radius = draw distance. OFF draws exactly as the game does today. ON adds LightingSystem:
// per character SH + key light, and the fog override.
//
// Controls (bottom screen): A next state (view OFF -> view ON -> next view), B previous view, X toggle
// OFF/ON, START exit. sdmc:/3ds/LightingPreview/config.ini (one key=value a line) may set map_dir,
// log_dir, tour=1 (unattended: every state runs settle + measure + hold frames, buttons are ignored,
// the app exits after the last state), settle=<frames>, measure=<frames>, hold=<frames> (tour: still
// frames after measuring, for screenshots), autoexit=<seconds>, draw_distance=<m>.
#include <3ds.h>
#include <citro3d.h>
#include <malloc.h>
#include <sys/stat.h>

#include <cmath>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "engine/anim/animation.h"
#include "engine/anim/character.h"
#include "engine/assets/scene_file.h"
#include "engine/collision/collision_world.h"
#include "engine/renderer/renderer.h"
#include "engine/scene/character_world.h"
#include "engine/scene/scene.h"
#include "gameplay/character/player_appearance.h"
#include "lighting/lighting_system.h"
#include "lighting/preview/lighting_views.h"
#include "lighting/preview/preview_capture.h"
#include "visuals/surface_effects.h"
#include "visuals/asylum_visibility.h"
#include "engine/platform/async_writer_3ds.h"

using namespace ds;

namespace {

constexpr const char* kRoot = "sdmc:/3ds/LightingPreview";
constexpr const char* kMap = "m18_01_00_00";
constexpr const char* kModels[] = {"c0000", "c2500", "c2232"};
constexpr int kModelCount = 3;
constexpr int kMaxInstances = preview::kMaxViewCharacters;
constexpr float kFovDeg = 55.0f;
constexpr int kHistBins = 400;  // 0.25 ms bins

constexpr double kTicksPerMs = SYSCLOCK_ARM11 / 1000.0;
uint64_t ticks() { return svcGetSystemTick(); }
float msSince(uint64_t t0) { return float(double(svcGetSystemTick() - t0) / kTicksPerMs); }

struct PreviewConfig {
    char map_dir[256];
    char log_dir[256];
    uint64_t return_title = 0;
    bool tour = false;
    int settle = 45;    // frames after a state change before measuring (streaming, first fog/light frame)
    int measure = 150;  // frames measured per state
    int hold = 0;       // tour: frames after measuring before the next state (screenshots)
    float autoexit = 0.0f;
    float draw_distance = 80.0f;  // the game's default (Config::draw_distance)
    int first_view=0,last_view=-1;
    bool screenshots=false,no_groups=false,surfaces=false,source_visibility=false;
    bool source_zones=false,compare_zones=false;
    bool linear_depth=false,distance_fog=false; // matched legacy / gentle / off fog captures
    float lod1_distance=-1;
    int render_audit=0; // A/B: same source lighting; B isolates one renderer feature (8: no contact shadows)
    Vec3 warmup_eyes[16]; // optional recorded cache history, diagnostics only
    int warmup_count=0;
    bool invalid_warmup=false;
    RenderStyleConfig render_style;
    bool animate=false;
    int hollow_clip=0;
    RenderDebugSettings debug;
    const char* source = "defaults";
};

void loadConfig(PreviewConfig* cfg) {
    snprintf(cfg->map_dir, sizeof(cfg->map_dir), "%s/%s", kRoot, kMap);
    snprintf(cfg->log_dir, sizeof(cfg->log_dir), "%s", kRoot);
    char path[96];
    snprintf(path, sizeof(path), "%s/config.ini", kRoot);
    FILE* f = fopen("romfs:/config.ini", "r");
    cfg->source = "romfs:/config.ini";
    if (!f) { f = fopen(path, "r"); cfg->source = "SD config.ini"; }
    if (!f) { cfg->source = "defaults"; return; }
    char data_root[192] = {}, map[32] = "m18_01_00_00";
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        char* end = line + strlen(line);
        while (end > line && (end[-1] == '\n' || end[-1] == '\r' || end[-1] == ' ')) *--end = 0;
        char* eq = strchr(line, '=');
        if (line[0] == '#' || !eq) continue;
        *eq = 0;
        const char* key = line;
        const char* val = eq + 1;
        if(cfg->render_style.option(key,val))continue;
        if(!strcmp(key,"animate")){cfg->animate=atoi(val)!=0;continue;}
        if(!strcmp(key,"hollow_clip")){cfg->hollow_clip=atoi(val);continue;}
        if (!strcmp(key,"data_root")) snprintf(data_root,sizeof(data_root),"%s",val);
        else if (!strcmp(key,"map")) snprintf(map,sizeof(map),"%s",val);
        else if (!strcmp(key,"return_title")) cfg->return_title=strtoull(val,nullptr,16);
        else if (!strcmp(key, "map_dir")) snprintf(cfg->map_dir, sizeof(cfg->map_dir), "%s", val);
        else if (!strcmp(key, "log_dir")) snprintf(cfg->log_dir, sizeof(cfg->log_dir), "%s", val);
        else if (!strcmp(key, "tour")) cfg->tour = atoi(val) != 0;
        else if (!strcmp(key, "settle")) cfg->settle = atoi(val) < 0 ? 0 : atoi(val);
        else if (!strcmp(key, "measure")) cfg->measure = atoi(val) < 1 ? 1 : atoi(val);
        else if (!strcmp(key, "hold")) cfg->hold = atoi(val) < 0 ? 0 : atoi(val);
        else if (!strcmp(key, "autoexit")) cfg->autoexit = float(atof(val));
        else if (!strcmp(key, "draw_distance")) cfg->draw_distance = float(atof(val));
        else if (!strcmp(key,"first_view"))cfg->first_view=atoi(val);
        else if (!strcmp(key,"last_view"))cfg->last_view=atoi(val);
        else if (!strcmp(key,"screenshots"))cfg->screenshots=atoi(val)!=0;
        else if (!strcmp(key,"source_zones"))cfg->source_zones=atoi(val)!=0;
        else if (!strcmp(key,"compare_zones"))cfg->compare_zones=atoi(val)!=0;
        else if (!strcmp(key,"source_visibility"))cfg->source_visibility=atoi(val)!=0;
        else if (!strcmp(key,"surfaces"))cfg->surfaces=atoi(val)!=0;
        else if (!strcmp(key,"no_groups"))cfg->no_groups=atoi(val)!=0;
        else if (!strcmp(key,"lod1_distance"))cfg->lod1_distance=float(atof(val));
        else if (!strcmp(key,"render_debug"))cfg->debug.mode=RenderDebugMode(atoi(val));
        else if (!strcmp(key,"render_audit"))cfg->render_audit=atoi(val);
        else if (!strcmp(key,"linear_depth"))cfg->linear_depth=atoi(val)!=0;
        else if (!strcmp(key,"distance_fog"))cfg->distance_fog=atoi(val)!=0;
        else if (!strcmp(key,"warmup_eye")) {
            Vec3 p;char extra;
            if(cfg->warmup_count>=16 || sscanf(val,"%f,%f,%f %c",&p.x,&p.y,&p.z,&extra)!=3 ||
               !std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))cfg->invalid_warmup=true;
            else cfg->warmup_eyes[cfg->warmup_count++]=p;
        }
        else if (!strcmp(key,"no_cull"))cfg->debug.no_cull=atoi(val)!=0;
        else if (!strcmp(key,"no_fog"))cfg->debug.no_fog=atoi(val)!=0;
        else if (!strcmp(key,"no_lightmap"))cfg->debug.no_lightmap=atoi(val)!=0;
    }
    fclose(f);
    if(data_root[0])snprintf(cfg->map_dir,sizeof(cfg->map_dir),"%s/maps/%s",data_root,map);
}

struct Model {
    CharacterData data;
    CharacterGpu gpu;
    int world_model = -1;
    bool loaded = false;
};

// Means over the measured frames of one (view, mode) state.
struct StateStats {
    uint32_t frames = 0, over_34 = 0, invalid_draws = 0;
    double frame = 0, wait = 0, light = 0, scene = 0, chars = 0, gpu = 0;
    double draws = 0, tris = 0, char_draws = 0, char_tris = 0, drawn_chars = 0, lights = 0;
    double shadow_ms=0,shadow_vertices=0,shadow_queries=0,shadow_clipped=0;
    uint32_t shadow_queries_max=0;
    uint32_t shadow_receiver_overflows=0;
    float frame_max = 0, light_max = 0, gpu_max = 0;
    uint32_t heap_max_kib = 0, linear_min_kib = ~0u;
    uint32_t hist[kHistBins] = {};
    float percentile(float p) const {
        const uint32_t want = uint32_t(std::ceil(p * float(frames)));
        uint32_t seen = 0;
        for (int b = 0; b < kHistBins; b++)
            if ((seen += hist[b]) >= want && want) return float(b + 1) * 0.25f;
        return 0.0f;
    }
};
constexpr int kMaxStates = 48;
StateStats g_stats[kMaxStates];

struct Scenario {
    int view = 0;
    bool on = false;
    int state() const { return view * 2 + (on ? 1 : 0); }
};

const char* collName(const void* ctx, uint32_t i) { return static_cast<const CollisionData*>(ctx)->parts[i].name; }

void waitForStart(const char* what) {
    printf("\n%s\n\npress START to exit\n", what);
    const uint64_t start=ticks();
    while (aptMainLoop() && msSince(start)<5000.0f) {
        hidScanInput();
        if (hidKeysDown() & KEY_START) break;
        gspWaitForVBlank();
    }
}

}  // namespace

int main() {
    gfxInitDefault();
    const bool romfs_ready=R_SUCCEEDED(romfsInit());
    PrintConsole bottom;
    consoleInit(GFX_BOTTOM, &bottom);
    printf("Lighting preview\n\nloading...\n");

    PreviewConfig cfg;
    loadConfig(&cfg);
    const bool firelink = strstr(cfg.map_dir,"m10_02_00_00") != nullptr;
    const int view_count = firelink ? preview::firelinkViewCount() : preview::viewCount();
    auto viewAt = [&](int i) -> const preview::LightingView& {
        return firelink ? preview::firelinkView(i) : preview::view(i);
    };
    if (cfg.last_view < 0) cfg.last_view = view_count-1;
    if(cfg.return_title)aptSetChainloader(cfg.return_title,MEDIATYPE_SD);
    if(cfg.screenshots && cfg.hold<2)cfg.hold=2;
    if(cfg.invalid_warmup || cfg.render_audit<0 || cfg.render_audit>8 || cfg.first_view<0 || cfg.last_view>=view_count || cfg.last_view<cfg.first_view ||
       cfg.last_view*2+1>=kMaxStates) {
        printf("Invalid preview view range\n");if(romfs_ready)romfsExit();gfxExit();return 1;
    }
    const char* dir = cfg.map_dir;
    char path[384], log_path[320];
    snprintf(log_path, sizeof(log_path), "%s/preview.log", cfg.log_dir);
    mkdir(cfg.log_dir, 0777);
    const uint64_t t_start = ticks();
    FILE* log = fopen(log_path, "w");
    bool is_new3ds = false;
    APT_CheckNew3DS(&is_new3ds);
    if (log) {
        fprintf(log, "LightingPreview build %s %s on %s; app memory %lu KiB, linear free %lu KiB\n", __DATE__, __TIME__,
                is_new3ds ? "New 3DS" : "Old 3DS", (unsigned long)(osGetMemRegionSize(MEMREGION_APPLICATION) / 1024),
                (unsigned long)(linearSpaceFree() / 1024));
        fprintf(log, "config: %s; map_dir %s, tour %d, settle %d, measure %d, hold %d, draw distance %.0f\n",
                cfg.source, cfg.map_dir, int(cfg.tour), cfg.settle, cfg.measure, cfg.hold, cfg.draw_distance);
        fprintf(log,"render style=%u snap=%.2f nearest=%u variant=%s config_errors=%u animate=%u\n",unsigned(cfg.render_style.resolve().style),cfg.render_style.resolve().snap_pixels,unsigned(cfg.render_style.resolve().nearest),cfg.render_style.resolve().textureVariant(),cfg.render_style.errors,unsigned(cfg.animate));
        fprintf(log,"render audit %d: A=source rendering; B=0 lighting comparison, 1 no cull, 2 no groups, 3 unlit, 4 no fog, 5 no lightmap, 6 material IDs, 7 opaque front-to-back, 8 no contact shadows\n",cfg.render_audit);
    }

    Renderer renderer;
    if (!renderer.init(false,cfg.render_style.resolve())) {
        if (log) fprintf(log, "error: GPU initialisation failed\npreview: end\n");
        if (log) fclose(log);
        waitForStart("GPU initialisation failed");
        if(romfs_ready)romfsExit();
        gfxExit();
        return 1;
    }
    C3D_FrameRate(30.0f);

    // the map (required): scene + collision, as the game binds them
    Scene scene;
    snprintf(path, sizeof(path), "%s/scene.dsm", dir);
    const LoadError serr = scene.open(path, &renderer, nullptr);
    char tex_dir[320];
    snprintf(tex_dir, sizeof(tex_dir), "%s/textures", dir);
    RenderSettings rset;
    rset.fovy_deg = kFovDeg;
    rset.zfar = cfg.draw_distance + 20.0f;
    rset.fog_far = cfg.draw_distance;
    rset.fog_near = cfg.draw_distance * 0.3f;
    rset.fog_depth = cfg.linear_depth ? FogDepthMode::Linear : FogDepthMode::Perspective;
    rset.distance_fog = cfg.distance_fog;
    if(log)fprintf(log,"fog profile: distance=%u linear_depth=%u\n",unsigned(cfg.distance_fog),unsigned(cfg.linear_depth));
    const bool have_scene = serr == LoadError::None && renderer.bindScene(&scene.data(), tex_dir, rset);
    CollisionData coll;
    CollisionWorld cworld;
    snprintf(path, sizeof(path), "%s/collision.dsc", dir);
    const LoadError cerr = loadCollision(path, &coll);
    const bool have_coll = cerr == LoadError::None && cworld.init(&coll);
    if (log) fprintf(log, "scene %s, collision %s\n", loadErrorString(serr), loadErrorString(cerr));
    if (!have_scene || !have_coll) {
        if (log) fprintf(log, "error: map not usable\npreview: end\n");
        if (log) fclose(log);
        waitForStart("map not usable (scene.dsm / collision.dsc)");
        if (cerr == LoadError::None) freeCollision(&coll);
        scene.close();
        renderer.shutdown();
        if(romfs_ready)romfsExit();
        gfxExit();
        return 1;
    }

    CollisionBvh bvh;
    snprintf(path,sizeof(path),"%s/collision.bvh",dir);
    const LoadError bvh_error=loadCollisionBvh(path,coll,&bvh);
    CollisionQueryConfig query_config;
    query_config.bvh=bvh_error==LoadError::None ? &bvh : nullptr;
    query_config.broad_phase=CollisionBroadPhase::Auto;
    CollisionQuery query;
    query.init(&cworld,query_config);
    if(log)fprintf(log,"preview collision BVH: %s\n",loadErrorString(bvh_error));
    visuals::SurfaceEffects surfaces;
    const bool have_surfaces=cfg.surfaces && surfaces.init(dir,true);
    if(log)fprintf(log,"surface passes: enabled=%u ready=%u water=%s patches=%lu cpu_workspace=%lu\n",unsigned(cfg.surfaces),unsigned(have_surfaces),loadErrorString(surfaces.waterError()),(unsigned long)surfaces.waterPatches(),
                   (unsigned long)sizeof(visuals::ContactShadowScratch));

    // source lighting (optional: without it ON draws as OFF)
    LightingData ldata;
    snprintf(path, sizeof(path), "%s/lighting.dsl", dir);
    uint64_t t0 = ticks();
    const LoadError lerr = loadLighting(path, &ldata);
    const float lload_ms = msSince(t0);
    LightingConfig lcfg;
    lcfg.znear = rset.znear;
    lcfg.zfar = rset.zfar;
    lcfg.fog_near = rset.fog_near;
    lcfg.fog_far = rset.fog_far;
    lcfg.fog_depth = rset.fog_depth;
    lcfg.distance_fog = rset.distance_fog;
    memcpy(lcfg.scene_fog_color, scene.data().info->fog_color, sizeof(lcfg.scene_fog_color));
    LightingSystem lsys;
    const bool have_light = lerr == LoadError::None && lsys.init(&ldata, collName, &coll, coll.part_count, lcfg);
    const bool world_lighting_ready=renderer.setWorldLighting(have_light ? &lsys : nullptr);
    if(log)fprintf(log,"world lighting: bound=%u parts=%lu\n",unsigned(world_lighting_ready),(unsigned long)ldata.world_zone_count);
    if (log)
        fprintf(log, "%s: %s in %.1f ms (%lu bytes); %lu zones, %lu character lights, %lu fogs, %lu point lights, "
                     "max %lu per character\n",
                path, loadErrorString(lerr), lload_ms, (unsigned long)ldata.size, (unsigned long)ldata.zone_count,
                (unsigned long)ldata.char_light_count, (unsigned long)ldata.fog_count, (unsigned long)ldata.point_count,
                (unsigned long)lsys.maxPointLights());

    // characters
    AnimSystemConfig acfg;
    acfg.max_instances = kMaxInstances + 2;
    acfg.max_models = kModelCount;
    AnimationSystem anim;
    CharacterWorld world;
    const bool have_world = anim.init(acfg) && world.init(&anim, kMaxInstances + 2, kModelCount);
    Model models[kModelCount];
    for (int m = 0; m < kModelCount && have_world; m++) {
        char mdir[320];
        snprintf(mdir, sizeof(mdir), "%s/chars/%s", dir, kModels[m]);
        snprintf(path, sizeof(path), "%s/%s.dsa", mdir, kModels[m]);
        t0 = ticks();
        const LoadError e = loadCharacter(path, &models[m].data);
        if (e == LoadError::None && renderer.loadCharacter(models[m].data, mdir, &models[m].gpu)) {
            models[m].world_model = world.addModel(&models[m].data, kModels[m]);
            models[m].loaded = models[m].world_model >= 0;
        } else if (e == LoadError::None) {
            freeCharacter(&models[m].data);
        }
        if (log)
            fprintf(log, "%s: %s in %.0f ms, %lu bones, %lu batches, GPU %.1f KiB%s\n", path, loadErrorString(e),
                    msSince(t0), (unsigned long)models[m].data.bone_count, (unsigned long)models[m].data.batch_count,
                    models[m].gpu.gpu_bytes / 1024.0f, models[m].loaded ? "" : " (not used)");
    }

    StreamConfig scfg;
    scfg.load_radius = cfg.draw_distance;
    scfg.lod0_radius = scene.data().info->lod1_distance + 16.0f;
    StreamStats sstats;
    DrawList dl;
    const bool have_dl = Scene::allocDrawList(&dl, 4096);

    struct Placed {
        CharHandle h;
        int model;
    } placed[kMaxInstances];
    int placed_count = 0;
    Scenario sc;
    sc.view=cfg.first_view;
    int part = -1, env = int(scene.data().info->default_env);
    Vec3 eye, look;
    float yaw = 0, pitch = 0;

    AsyncWriterThread checkpoint_writer;
    const bool checkpoint_ready=checkpoint_writer.start(65536,1024,100,0);
    int checkpoint_stream=-1;
    if(checkpoint_ready) {
        snprintf(path,sizeof(path),"%s/preview-steps.log",cfg.log_dir);
        checkpoint_stream=checkpoint_writer.writer().open(path,100,StreamClass::Critical);
        checkpoint_writer.writer().setNoticeStream(checkpoint_stream);
    }
    if(log)fflush(log); // startup only; render-loop diagnostics use the accepted async writer

    // Reproduce cache pressure before the first capture, without running gameplay or changing
    // source geometry. A warmup uses the same budget; deferred frees are drained only while idle.
    for(int i=0;i<cfg.warmup_count && aptMainLoop();++i) {
        if(i==0) {
            auto initial=scfg;
            initial.lod0_radius=std::min(initial.lod0_radius,16.0f); // same initial policy as the game
            scene.preload(cfg.warmup_eyes[i],initial,&sstats);
        }
        scene.preload(cfg.warmup_eyes[i],scfg,&sstats);
        renderer.waitIdle();
        if(checkpoint_stream>=0)checkpoint_writer.writer().printLine(checkpoint_stream,
            "cache warmup %d eye=(%.3f %.3f %.3f) bytes=%lu",i,cfg.warmup_eyes[i].x,
            cfg.warmup_eyes[i].y,cfg.warmup_eyes[i].z,(unsigned long)scene.geometryBytes());
    }

    // Sets up view `v`: camera, the collision part (draw groups, ENVL), the characters (frozen idle pose),
    // streaming preload, and a fresh LightingSystem state (the zone snaps instead of blending in).
    auto setupView = [&](int v) {
        const preview::LightingView& pv = viewAt(v);
        if(checkpoint_stream>=0)checkpoint_writer.writer().printLine(checkpoint_stream,"view begin %d %s",v,pv.id);
        for (int i = 0; i < placed_count; i++) world.destroy(placed[i].h);
        placed_count = 0;
        eye = Vec3(pv.eye[0], pv.eye[1], pv.eye[2]);
        look = Vec3(pv.look[0], pv.look[1], pv.look[2]);
        preview::lookAngles(eye, look, &yaw, &pitch);
        const Vec3 anchor(pv.anchor[0], pv.anchor[1], pv.anchor[2]);
        part = preview::mapPartBelow(cworld, anchor + Vec3(0, 1.6f, 0));
        env = int(scene.data().info->default_env);
        if (part >= 0 && coll.parts[part].env_index >= 0 && uint32_t(coll.parts[part].env_index) < scene.data().env_count)
            env = coll.parts[part].env_index;
        for (int c = 0; c < pv.char_count; c++) {
            const preview::ViewCharacter& vc = pv.chars[c];
            int m = 0;
            while (m < kModelCount && strcmp(kModels[m], vc.model)) m++;
            if (m == kModelCount || !models[m].loaded) continue;
            Vec3 feet(vc.pos[0], vc.pos[1], vc.pos[2]);
            feet.y = preview::floorBelow(cworld, feet, 2.0f, feet.y);
            CharTransform t;
            t.position = feet;
            quatFromYaw(vc.face_camera ? preview::faceYaw(feet, eye, 0.61f) : vc.yaw, t.rotation);
            const CharHandle h = world.create(models[m].world_model, t);
            if (!h) continue;
            uint32_t mask = m == 0 ? 0x80000000u : 0;  // the player: no optional parts (as the game draws it)
            for (uint32_t i = 0; i < models[m].data.instance_count; i++)
                if (vc.entity_id && models[m].data.instances[i].entity_id == vc.entity_id)
                    mask = models[m].data.instances[i].reserved;  // the game's NpcParam display mask
            world.setDisplayMask(h, mask);
            const AnimHandle ah = world.animation(h);
            int clip = anim.findClip(world.animationModel(models[m].world_model), m==1 ? cfg.hollow_clip : int(vc.animation));
            if (clip < 0 && anim.clipCount(world.animationModel(models[m].world_model))) clip = 0;
            if (clip >= 0) {
                AnimPlayParams p;
                p.loop = AnimLoop::Loop;
                anim.play(ah, clip, p);
                anim.seek(ah, vc.animation_time);
                if(!cfg.animate)anim.pause(ah);  // the same pose in both modes
            }
            placed[placed_count++] = {h, m};
        }
        scene.preload(eye, scfg, &sstats);
        if (have_light) lsys.init(&ldata, collName, &coll, coll.part_count, lcfg);
        if(checkpoint_stream>=0)checkpoint_writer.writer().printLine(checkpoint_stream,
            "view ready %d %s heap=%lu linear_free=%lu allocation_failures=%lu",v,pv.id,
            (unsigned long)mallinfo().uordblks,(unsigned long)linearSpaceFree(),(unsigned long)renderer.geometryAllocFailures());
    };
    setupView(sc.view);
    const bool diagnostics_ready=renderer.setDiagnostics(cfg.debug);
    const int capture_count=(cfg.last_view-cfg.first_view+1)*2;
    auto* captures=cfg.screenshots ? static_cast<uint8_t*>(malloc(size_t(capture_count)*preview::kTopCaptureBytes)) : nullptr;
    bool captured[kMaxStates]{};

    if (log) {
        fprintf(log,"source zones=%u compare_zones=%u; source MSB water hit-filter exclusions\n",unsigned(cfg.source_zones),unsigned(cfg.compare_zones));
        fprintf(log,"source initial object visibility=%u; destruction fragment poses unsupported\n",unsigned(cfg.source_visibility));
        struct mallinfo mi = mallinfo();
        fprintf(log, "ready after %.0f ms: linear free %lu KiB, heap used %lu KiB\n", msSince(t_start),
                (unsigned long)(linearSpaceFree() / 1024), (unsigned long)(mi.uordblks / 1024));
        fprintf(log,"diagnostics compiled=%u mode=%u no_cull=%u no_groups=%u no_fog=%u no_lightmap=%u captures=%u views=%d..%d\n",
                unsigned(diagnostics_ready),unsigned(cfg.debug.mode),unsigned(cfg.debug.no_cull),unsigned(cfg.no_groups),
                unsigned(cfg.debug.no_fog),unsigned(cfg.debug.no_lightmap),unsigned(captures!=nullptr),cfg.first_view,cfg.last_view);
        for (int v = 0; v < view_count; v++) {
            const preview::LightingView& pv = viewAt(v);
            const Vec3 anchor(pv.anchor[0], pv.anchor[1], pv.anchor[2]);
            const int p = preview::mapPartBelow(cworld, anchor + Vec3(0, 1.6f, 0));
            const int z = have_light ? lsys.zoneOfPart(p) : -1;
            const dsl::LightZone* zr = have_light ? lsys.zone(z) : nullptr;
            fprintf(log, "view %d %s: part %s (want %s), env %d, LightBank %d, FogBank %d, %d characters; %s\n", v, pv.id,
                    p >= 0 ? coll.parts[p].name : "-", pv.part, p >= 0 ? int(coll.parts[p].env_index) : -1,
                    zr ? zr->src_light : -1, zr ? zr->src_fog : -1, pv.char_count, pv.title);
        }
        fclose(log);  // reopened at exit
        log = nullptr;
    }

    const char* exit_reason = "system";
    int in_state = 0;  // frames since the state started
    uint64_t last = ticks();
    const uint64_t t_loop = last;
    float print_ms = 0;
    uint32_t frame = 0;
    float shown_frame = 0, shown_light = 0, shown_gpu = 0, shown_scene = 0, shown_chars = 0;
    double acc_frame = 0, acc_light = 0, acc_gpu = 0, acc_scene = 0, acc_chars = 0;
    int acc_n = 0;
    const int states = (cfg.last_view+1) * 2;
    while (aptMainLoop()) {
        const uint64_t t_frame = ticks();
        float dt = float(double(t_frame - last) / kTicksPerMs) / 1000.0f;
        last = t_frame;
        if (dt > 0.1f) dt = 0.1f;

        hidScanInput();
        if((hidKeysHeld() & (KEY_SELECT|KEY_START))==(KEY_SELECT|KEY_START)) { exit_reason="SELECT+START"; break; }
        const u32 down = cfg.tour ? 0 : hidKeysDown();  // a tour runs unattended: stray input changes nothing
        if (down & KEY_START) {
            exit_reason = "START";
            break;
        }
        if (cfg.autoexit > 0.0f && msSince(t_loop) >= cfg.autoexit * 1000.0f) {
            exit_reason = "autoexit";
            break;
        }
        bool advance = (down & KEY_A) || (cfg.tour && in_state >= cfg.settle + cfg.measure + cfg.hold);
        if (advance) {
            if (sc.state() + 1 >= states) {
                if (cfg.tour) {
                    exit_reason = "tour done";
                    break;
                }
                sc = Scenario();
                sc.view=cfg.first_view;setupView(sc.view);
            } else if (sc.on) {
                sc.view++;
                sc.on = false;
                setupView(sc.view);
            } else {
                sc.on = true;
            }
            in_state = 0;
        } else if (down & KEY_B) {
            sc.view = sc.view > cfg.first_view ? sc.view - 1 : cfg.last_view;
            sc.on = false;
            setupView(sc.view);
            in_state = 0;
        } else if (down & KEY_X) {
            sc.on = !sc.on;
            in_state = 0;
        }

        if(cfg.source_zones || cfg.compare_zones) {
            const auto& pv=viewAt(sc.view);
            part=preview::mapPartBelow(cworld,Vec3(pv.anchor[0],pv.anchor[1]+1.6f,pv.anchor[2]),cfg.source_zones || sc.on);
            env=int(scene.data().info->default_env);
            if(part>=0 && coll.parts[part].env_index>=0 && uint32_t(coll.parts[part].env_index)<scene.data().env_count)env=coll.parts[part].env_index;
        }

        // the game's per-frame view setup
        Frustum fr;
        fr.build(eye, yaw, pitch, kFovDeg * float(M_PI) / 180.0f, 400.0f / 240.0f, rset.znear, cfg.draw_distance);
        VisParams vp;
        vp.frustum = fr;
        vp.eye = eye;
        vp.draw_distance = cfg.draw_distance;
        vp.lod1_distance = cfg.lod1_distance>=0 ? cfg.lod1_distance : scene.data().info->lod1_distance;
        vp.use_draw_groups = part >= 0 && !cfg.no_groups && !(cfg.render_audit==2 && sc.on);
        if (part >= 0) memcpy(vp.draw_groups, coll.parts[part].display_groups, sizeof(vp.draw_groups));
        vp.category_mask = 0xF & ~(1u << dsf::kCatMarker);
        vp.chunk_major = true; // Full game's normal ordering is the A-side baseline.
        vp.front_to_back = cfg.render_audit==7 && sc.on;
        scfg.visibility = &vp;
        scene.updateStreaming(eye, scfg, &sstats, ticks, kTicksPerMs);
        scfg.visibility = nullptr;
        if (have_dl) scene.buildDrawList(vp, &dl);
        if(cfg.source_visibility && have_dl) {
            uint32_t visible=0;
            for(uint32_t i=0;i<dl.count;++i) {
                const auto& item=dl.items[i];const auto& chunk=scene.data().chunks[item.chunk];
                if(chunk.part<scene.data().part_count && visuals::asylumStaticObjectHidden(
                    scene.data().parts[chunk.part].entity_id,{}))continue;
                dl.items[visible++]=item;
            }
            dl.count=visible;
        }
        CharView cv;
        cv.eye = eye;
        cv.frustum = fr;
        cv.draw_distance = cfg.draw_distance;
        cv.px_per_unit = 120.0f / std::tan(kFovDeg * float(M_PI) / 360.0f);
        cv.use_draw_groups = vp.use_draw_groups;
        memcpy(cv.draw_groups, vp.draw_groups, sizeof(cv.draw_groups));
        world.updateVisibility(cv);
        anim.update(dt);
        anim.evaluate();
        CharDrawItem items[kMaxInstances];
        const uint32_t n = world.buildDrawList(items, kMaxInstances);

        // source lighting: zone, fog override (ON only; OFF is the original path)
        const bool on = (sc.on || cfg.render_audit>0 || renderer.style().enabled()) && have_light;
        renderer.enableWorldLighting(on);
        auto debug=cfg.debug;
        if(cfg.render_audit && sc.on) {
            if(cfg.render_audit==1)debug.no_cull=true;
            if(cfg.render_audit==3)debug.mode=RenderDebugMode::Unlit;
            if(cfg.render_audit==4)debug.no_fog=true;
            if(cfg.render_audit==5)debug.no_lightmap=true;
            if(cfg.render_audit==6)debug.mode=RenderDebugMode::MaterialIds;
        }
        renderer.setDiagnostics(debug);
        // SurfaceEffects owns its fog state independently of Renderer.
        auto surface_settings=renderer.settings();
        surface_settings.fog=surface_settings.fog && !debug.no_fog;
        const uint64_t t_light = ticks();
        if (on) {
            lsys.update(part, dt);
            renderer.setFogOverride(lsys.worldFog(), lsys.characterFog());
        } else {
            renderer.setFogOverride(nullptr, nullptr);
        }
        float light_ms = msSince(t_light);

        const float wait_ms = renderer.beginFrame();
        const int capture_index=sc.state()-cfg.first_view*2;
        if(captures && in_state==cfg.settle+cfg.measure && !captured[capture_index])
            captured[capture_index]=preview::captureTop(captures+size_t(capture_index)*preview::kTopCaptureBytes);
        RenderStats rs;
        const float(*sh)[4] = scene.data().envs[env].sh;
        const uint64_t t_scene = ticks();
        const Mat4 render_view=viewMatrix(eye,yaw,pitch);
        if (have_dl) renderer.drawScene(scene, dl, render_view, sh, &rs, SceneDrawPass::Opaque);
        float shadow_ms=0;
        if(have_surfaces) {
            surfaces.advance(0); // identical source water phase in every matching capture
            visuals::ShadowCaster casters[kMaxInstances];uint32_t count=0;
            for(uint32_t k=0;k<n && count<visuals::SurfaceEffects::kMaxShadows;++k) {
                const auto& w=items[k].world;
                const bool boss=models[2].loaded && models[2].world_model==items[k].model;
                casters[count++]={Vec3(w.m[0][3],w.m[1][3],w.m[2][3]),
                                  boss ? 1.5f : visuals::SurfaceEffects::kHumanoidShadowRadius};
            }
            if(!(cfg.render_audit==8 && sc.on)) {
                const uint64_t t_shadow=ticks();
                surfaces.drawShadows(casters,count,query,coll,render_view,vp,surface_settings,renderer.worldFogOverride(),
                                     scene.data().info->fog_color,renderer.textures().dummy(),&rs);
                shadow_ms=msSince(t_shadow);
            }
        }
        const float scene_ms = msSince(t_scene);
        float chars_ms = 0;
        uint32_t lights = 0;
        for (uint32_t k = 0; k < n; k++) {
            int m = -1;
            for (int i = 0; i < kModelCount; i++)
                if (models[i].loaded && models[i].world_model == items[k].model) m = i;
            if (m < 0) continue;
            lighting::CharacterLight cl;
            bool lit = false;
            if (on) {
                const uint64_t tl = ticks();
                const Vec3 c(items[k].world.m[0][3], items[k].world.m[1][3] + 0.9f, items[k].world.m[2][3]);
                const uint32_t before = lsys.stats().lights_applied;
                lit = lsys.characterLight(m == 2 ? c + Vec3(0, 1.6f, 0) : c, sh, &cl);  // boss: ~5 m tall
                lights += lsys.stats().lights_applied - before;
                if (lit) renderer.setCharacterKeyLight(cl.key_dir, cl.key_color);
                else renderer.clearCharacterKeyLight();
                light_ms += msSince(tl);
            }
            const uint64_t tc = ticks();
            // The standalone material preview has no ProgressionState: retain its human Knight
            // baseline and select one head explicitly when using assets with both forms.
            const CharacterDisplayMask display_mask = m == 0
                ? gameplay::playerAppearanceMask(items[k].disp_mask ? items[k].disp_mask : 0xffffffffu, true)
                : items[k].disp_mask;
            renderer.drawCharacter(models[m].gpu, items[k].skin, items[k].world, eye, yaw, pitch, lit ? cl.sh : sh,
                                   display_mask, &rs);
            chars_ms += msSince(tc);
        }
        renderer.clearCharacterKeyLight();
        if(have_surfaces)surfaces.drawWater(render_view,vp,surface_settings,renderer.worldFogOverride(),
                                         scene.data().info->fog_color,sh,renderer.textures().dummy(),&rs);
        // Graphics-only fixture: all source emitters are lit, without changing
        // any gameplay save or progression flag. Ordinary runtime reads flags.
        if(have_surfaces && have_light)surfaces.drawBonfires(ldata.flames,ldata.flame_count,~0u,render_view,vp,
            surface_settings,renderer.worldFogOverride(),scene.data().info->fog_color,renderer.textures().dummy(),&rs);
        if(have_dl)renderer.drawScene(scene,dl,render_view,sh,&rs,SceneDrawPass::Transparent);
        renderer.finishWorld(&rs);
        const float command_usage=C3D_GetCmdBufUsage();
        if(checkpoint_stream>=0 && in_state%30==0)checkpoint_writer.writer().printLine(checkpoint_stream,
            "frame %lu view=%s lighting=%u local=%d draws=%lu triangles=%lu cmd_usage=%.4f invalid=%lu part=%s env=%d detail_fallback=%lu nearest=%.3f audit=%d",
            (unsigned long)frame,viewAt(sc.view).id,unsigned(sc.on),in_state,(unsigned long)rs.draw_calls,
            (unsigned long)rs.triangles,command_usage,(unsigned long)rs.invalid_draws,part>=0 ? coll.parts[part].name : "-",env,
            (unsigned long)dl.detail_fallback_chunks,dl.nearest_detail_fallback,cfg.render_audit);
        renderer.endFrame();
        const float gpu_ms = C3D_GetDrawingTime();
        const float frame_ms = msSince(t_frame) + print_ms;

        if (in_state >= cfg.settle && in_state < cfg.settle + cfg.measure && sc.state() < kMaxStates) {
            StateStats& s = g_stats[sc.state()];
            s.frames++;
            s.invalid_draws += rs.invalid_draws;
            const auto& sf=surfaces.frameInfo();
            s.shadow_ms+=shadow_ms;s.shadow_vertices+=sf.shadow_vertices;
            s.shadow_queries+=sf.shadow_queries;s.shadow_clipped+=sf.shadow_clipped_rays;
            s.shadow_queries_max=std::max(s.shadow_queries_max,sf.shadow_queries);
            s.shadow_receiver_overflows+=sf.shadow_receiver_overflows;
            s.frame += frame_ms;
            s.wait += wait_ms;
            s.light += light_ms;
            s.scene += scene_ms;
            s.chars += chars_ms;
            s.gpu += gpu_ms;
            s.draws += rs.draw_calls;
            s.tris += rs.triangles;
            s.char_draws += rs.char_draws;
            s.char_tris += rs.char_triangles;
            s.drawn_chars += n;
            s.lights += lights;
            s.frame_max = frame_ms > s.frame_max ? frame_ms : s.frame_max;
            s.light_max = light_ms > s.light_max ? light_ms : s.light_max;
            s.gpu_max = gpu_ms > s.gpu_max ? gpu_ms : s.gpu_max;
            s.over_34 += frame_ms > 34.0f;
            const int bin = int(frame_ms * 4.0f);
            s.hist[bin < 0 ? 0 : bin >= kHistBins ? kHistBins - 1 : bin]++;
            if (s.frames % 30 == 1) {
                const uint32_t heap = uint32_t(mallinfo().uordblks / 1024), lin = uint32_t(linearSpaceFree() / 1024);
                s.heap_max_kib = heap > s.heap_max_kib ? heap : s.heap_max_kib;
                s.linear_min_kib = lin < s.linear_min_kib ? lin : s.linear_min_kib;
            }
        }
        acc_frame += frame_ms;
        acc_light += light_ms;
        acc_gpu += gpu_ms;
        acc_scene += scene_ms;
        acc_chars += chars_ms;
        if (++acc_n == 30) {
            shown_frame = float(acc_frame / 30);
            shown_light = float(acc_light / 30);
            shown_gpu = float(acc_gpu / 30);
            shown_scene = float(acc_scene / 30);
            shown_chars = float(acc_chars / 30);
            acc_frame = acc_light = acc_gpu = acc_scene = acc_chars = 0;
            acc_n = 0;
        }
        in_state++;

        // bottom screen every 10th frame (its CPU cost is in the next frame's time, as print)
        print_ms = 0;
        if (frame % 10 == 0) {
            const uint64_t t_print = ticks();
            const preview::LightingView& pv = viewAt(sc.view);
            const dsl::LightZone* zr = on ? lsys.zone(lsys.currentZone()) : nullptr;
            const int measured = in_state - cfg.settle;
            printf("\x1b[1;1HLighting preview  frame %lu\x1b[K\n", (unsigned long)frame);
            printf("view %d/%d %s  [%s]\x1b[K\n", sc.view + 1, view_count, pv.id,
                   sc.on ? (have_light ? "ON source" : "ON (no file)") : "OFF original");
            printf("part %s env %d\x1b[K\n", part >= 0 ? coll.parts[part].name : "-", env);
            if (zr)
                printf("LightBank %d FogBank %d blend %.2f\x1b[K\n", zr->src_light, zr->src_fog, lsys.blend());
            else
                printf("ENVL SH, RenderSettings fog\x1b[K\n");
            printf("style %s\x1b[K\n",renderer.style().name());
            printf("world fog %s, chars fog %s\x1b[K\n", on && lsys.worldFog() ? "source" : "renderer",
                   on && lsys.characterFog() ? "source" : "renderer");
            printf("characters %lu, torches on them %lu\x1b[K\n", (unsigned long)n, (unsigned long)lights);
            printf("\x1b[K\nframe %.1f ms  gpu* %.1f\x1b[K\n", shown_frame, shown_gpu);
            printf("light %.3f scene %.1f chars %.1f\x1b[K\n", shown_light, shown_scene, shown_chars);
            printf("draws %lu tris %luk chars %luk\x1b[K\n", (unsigned long)rs.draw_calls,
                   (unsigned long)(rs.triangles / 1000), (unsigned long)(rs.char_triangles / 1000));
            printf("linear free %lu K heap %lu K\x1b[K\n", (unsigned long)(linearSpaceFree() / 1024),
                   (unsigned long)(mallinfo().uordblks / 1024));
            if (measured < 0) printf("\x1b[K\nsettling...\x1b[K\n");
            else if (measured < cfg.measure) printf("\x1b[K\nmeasuring %d/%d\x1b[K\n", measured, cfg.measure);
            else printf("\x1b[K\nMEASURED (%d frames)\x1b[K\n", cfg.measure);
            if (cfg.tour)
                printf("\x1b[K\ntour: state %d/%d, buttons ignored\x1b[K\n\x1b[J", sc.state() + 1, states);
            else
                printf("\x1b[K\nA next  B prev view  X on/off\x1b[K\nSTART exit\x1b[K\n\x1b[J");
            print_ms = msSince(t_print);
        }
        frame++;
    }

    if(checkpoint_stream>=0)checkpoint_writer.writer().printLine(checkpoint_stream,"preview loop ended: %s",exit_reason);
    const bool checkpoint_stopped=!checkpoint_ready || checkpoint_writer.stop(2000,500);
    int captures_written=0,capture_failures=0;
    const bool captures_allocated=captures!=nullptr;
    if(captures) {
        for(int i=0;i<capture_count;++i)if(captured[i]) {
            const int state=i+cfg.first_view*2;
            snprintf(path,sizeof(path),"%s/%s-%s.ppm",cfg.log_dir,viewAt(state/2).id,state%2 ? "on" : "off");
            if(preview::writeTopCapture(path,captures+size_t(i)*preview::kTopCaptureBytes))++captures_written;
            else ++capture_failures;
        }
        free(captures);
    }
    log = fopen(log_path, "a");
    if (log) {
        fprintf(log,"preview writer: started=%u stream=%d stopped=%u\n",unsigned(checkpoint_ready),checkpoint_stream,unsigned(checkpoint_stopped));
        fprintf(log,"framebuffer captures: written=%d write_failures=%d allocation_failed=%u\n",captures_written,capture_failures,unsigned(cfg.screenshots && !captures_allocated));
        // per state over the measured frames (ms; p50/p95 to the 0.25 ms bin; cpu = frame - wait; light =
        // LightingSystem update + characterLight + setFogOverride; scene/chars = drawScene/drawCharacter
        // submit; gpu* = C3D_GetDrawingTime of the last finished frame)
        for (int s = 0; s < states && s < kMaxStates; s++) {
            const StateStats& st = g_stats[s];
            if (!st.frames) continue;
            const double k = 1.0 / st.frames;
            fprintf(log, "state %s %s: frames %lu frame %.2f p50 %.2f p95 %.2f p99 %.2f max %.2f over34 %lu wait %.2f cpu %.2f "
                         "light %.4f max %.4f scene %.3f chars %.3f gpu* %.3f max %.3f draws %.1f tris %.0f "
                         "char_draws %.1f char_tris %.0f chars %.1f torches %.2f heap_max %lu KiB linear_min %lu KiB invalid_draws %lu "
                         "shadow_ms %.3f shadow_vertices %.0f shadow_queries %.1f shadow_queries_max %lu shadow_clipped %.1f shadow_receiver_overflows %lu\n",
                    viewAt(s / 2).id, s % 2 ? "ON" : "OFF", (unsigned long)st.frames, st.frame * k,
                    st.percentile(0.5f), st.percentile(0.95f), st.percentile(0.99f), st.frame_max, (unsigned long)st.over_34, st.wait * k,
                    (st.frame - st.wait) * k, st.light * k, st.light_max, st.scene * k, st.chars * k, st.gpu * k,
                    st.gpu_max, st.draws * k, st.tris * k, st.char_draws * k, st.char_tris * k, st.drawn_chars * k,
                    st.lights * k, (unsigned long)st.heap_max_kib,
                    (unsigned long)(st.linear_min_kib == ~0u ? 0 : st.linear_min_kib), (unsigned long)st.invalid_draws,
                    st.shadow_ms*k,st.shadow_vertices*k,st.shadow_queries*k,(unsigned long)st.shadow_queries_max,st.shadow_clipped*k,
                    (unsigned long)st.shadow_receiver_overflows);
        }
        const LightingStats& ls = lsys.stats();
        fprintf(log, "exit (%s) after %lu frames; lighting: %lu zone changes, %lu fog LUT rebuilds, %lu unknown parts\n",
                exit_reason, (unsigned long)frame, (unsigned long)ls.zone_changes, (unsigned long)ls.fog_rebuilds,
                (unsigned long)ls.unknown_parts);
        fprintf(log, "streaming: %lu+%lu blobs loaded, %lu failed; heap now %lu KiB, linear free %lu KiB\n",
                (unsigned long)sstats.loaded_blobs[0], (unsigned long)sstats.loaded_blobs[1],
                (unsigned long)sstats.failed_blobs, (unsigned long)(mallinfo().uordblks / 1024),
                (unsigned long)(linearSpaceFree() / 1024));
        fprintf(log,"renderer resources: geometry_bytes=%lu allocation_failures=%lu textures=%lu texture_bytes=%lu failed_textures=%lu\n",
                (unsigned long)renderer.geometryBytes(),(unsigned long)renderer.geometryAllocFailures(),
                (unsigned long)renderer.textures().residentCount(),(unsigned long)renderer.textures().residentBytes(),
                (unsigned long)renderer.textures().failedCount());
        fprintf(log,"PSX missing variant textures=%lu\n",(unsigned long)renderer.missingStyleTextures());
        fprintf(log, "preview: end\n");
        fclose(log);
    }
    renderer.waitIdle();
    surfaces.shutdown();
    query.shutdown();
    freeCollisionBvh(&bvh);
    renderer.setFogOverride(nullptr, nullptr);
    renderer.setWorldLighting(nullptr);
    lsys.shutdown();
    freeLighting(&ldata);
    for (int i = 0; i < placed_count; i++) world.destroy(placed[i].h);
    world.shutdown();
    anim.shutdown();
    for (int m = 0; m < kModelCount; m++)
        if (models[m].loaded) {
            renderer.freeCharacter(&models[m].gpu);
            freeCharacter(&models[m].data);
        }
    if (have_dl) Scene::freeDrawList(&dl);
    cworld.shutdown();
    freeCollision(&coll);
    scene.close();
    renderer.shutdown();
    if(romfs_ready)romfsExit();
    gfxExit();
    return 0;
}
