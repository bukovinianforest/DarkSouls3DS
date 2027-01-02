#pragma once
#include "engine/renderer/render_debug.h"
#include "engine/renderer/picascale/picascale_types.h"
#include "gameplay/combat/equipment_combat.h"
namespace ds::app {
using namespace ds;
struct Config {
    char map[16] = "m18_01_00_00";
    char data_root[96] = "sdmc:/3ds/DarkSouls3DS";   // contains maps/<map>/
    char save_dir[160] = ""; // optional isolated save namespace; default is outside versioned assets
    char log_dir[96] = "sdmc:/3ds/DarkSouls3DS";     // ds3ds.log, profile CSV, benchmark summary
    float draw_distance = 32.0f;      // owner choice 2026-12-15 (was 45): denser fog, opaque from ~22.5 m (Full)
    float lod1_distance = -1.0f;      // <0: use the value chosen by the converter profile
    float fov = 55.0f;
    float fps = 30.0f;
    bool catch_up = true;             // a late frame starts at once and the next ones catch up (frame_pacing.h); false: citro3d's limiter
    int budget_mb = 20;
    int stream_kb = 128;              // SD read budget per frame
    bool crc = true;
    bool color565 = false;            // 16-bit colour buffer
    bool async = true;                // background blob reader thread (false: sliced reads on the main thread)
    bool chars = true;                // animated characters from maps/<map>/chars/
    bool dev_burg_no_npcs = false;    // M7.1 source placements retained; unsupported encounters are explicit
    int dev_burg_npc_models = 3;      // bounded diagnostic mask: 1 c2540, 2 c2500
    int dev_burg_encounter = 0;       // 0 whole supported slice, 1 source solo, 2 source group, 3 source firebomb
    int dev_burg_input = 0;           // isolated input: 1-14 route/combat, 15/16/18 Black Knight, 17 ring, 20..26 Taurus, 27..32 Oscar, 34 first-Oscar UI fixture, 35 Black Knight recovery input, 36 alley sprint/drop route, 37 rest, 38 ambush/rest, 40 M7.5 ordinary bonfire->Taurus HID
    bool title_screen = true;         // ordinary startup; diagnostic/test configurations skip the menu
    bool sound = true;                // sounds.dsb on the DSP (needs sdmc:/3ds/dspfirm.cdc)
    float camera_sensitivity = 1.0f;  // right stick orbit rate, 0.5 .. 10 (System > Camera speed)
    uint8_t controls = 0;             // app::ControlLayout: auto (Remastered on a New 3DS), classic, remastered
    float ambience_gain = 1.0f;       // multiplies the ambience's levels (AmbienceConfig::master, 6.4)
    bool ambience_log = false;        // every 2 s: each playing ambience stream's gains and DSP position
    bool combat_pressure = false; // bounded counters, emitted at shutdown through async logf
    int dev_pressure_npcs = 0; // initial isolated 1/2/3 melee fixture; no runtime state injection
    bool combat_log = false;          // attack starts and every blade sweep with the nearest target
    bool camera_debug = true;         // camera lines on the bottom screen (mode, target, distances, timing)
    bool ui = true;                   // integrated dual-screen gameplay UI; ui=0 disables gameplay HUD for comparison
    // Original Dark Souls presentation (docs/ORIGINAL_UI_INTEGRATION.md): classic | adapted | generic.
    // Adapted is the gameplay default; generic remains an explicit fallback/config choice.
    char ui_style[12] = "adapted";
    // Empty means <data_root>/ui/ui_original.dsu, so isolated asset bundles work without a hard-coded SD path.
    char ui_skin[96] = {};
    int enemy_ai_entities[12] = {1810101, 1810102, 1810103, 1810104, 1810106, 1810107,
                                 1810108, 1810110, 1810111, 1810112, 1810113}; // supported original first-visit actors
    int enemy_ai_count = 11;
    int enemy_ai_all = 0; // first N source-bound armed c2500 instances (development group test)
    bool original_ai = true; // original Lua5.0 decisions when the optional ai/original.dai is present
    bool has_start = false;           // start=x,y,z,yaw: the player's feet and facing instead of the MSB start (tests)
    float start[4] = {};
    bool game = true;                 // follow camera and controlled player
    bool dev_free_camera = false;     // explicit opt-in: SELECT toggles the non-colliding diagnostic camera
    bool dev_start_cell = false;      // explicit dev bypass to verified post-cutscene region; never sets intro flag
    int dev_cutscene = 0;             // 180101: isolated camera-track viewer; no events or flags
    bool dev_cutscene_actor = false;  // draw source-driven cut0030 REMO actor c2500_0004
    bool dev_opening = false;         // diagnostic sequential REMO playback, then hand off to starting cell
    bool dev_ai_autoplay = false;     // test-only closed-loop player input for enemy AI diagnostics
    int dev_recovery_autoplay = 0; // isolated input: 1 full cycle, 2 save active bloodstain, 3 recover after reload
    bool dev_oscar_autoplay = false;  // isolated direct-start UI/input test for Oscar; requires start=
    bool dev_ball_oscar_autoplay = false; // begin at source ball trigger, then walk to Oscar after wall contact
    bool dev_bonfire_ball_autoplay = false; // after first boss escape/rest, walk to the source boulder trigger
    bool dev_boss_combat_autoplay = false; // diagnostic input-only fight after the tested fog route
    bool dev_oscar_f2_autoplay = false; // after Oscar UI test, walk to the F2 East door via normal input
    bool dev_oscar_fog_autoplay = false; // after F2, walk to source fog 1811990 and use normal A input
    int dev_route_resume = 0; // isolated ordinary save: 1 route/fight/exit, 2 planned boss death/retry first
    int dev_firelink_input = 0; // isolated input: 1 exit/bonfire/Crestfallen, 2 NPC route, 3 death recovery, 4 approach/rest then hand off to HID
    int dev_crow_input = 0; // isolated HID:1/2 films,3 cancel,4/5 partial route,6 ordinary bonfire->nest
    // 1: pre-render a crow or bell cutscene (Azahar only, docs/ASSET_RECIPE.md): the cutscene
    // advances in fixed 1/30 s steps, each held until the view's streaming has settled, and every
    // frame's top screen is written to prerender_root as a PPM. Not for the console.
    int dev_scene = 0;                // one story scene (cutscene_<id>.dst) right after the map load
    int dev_prerender = 0;
    bool dev_route_autoplay = false;  // test-only input for the boss-arena segment (gate, entrance, escape); requires start=
    bool dev_boss_arena = false;      // explicit direct-arena boss integration test; never used by normal progression
    float boss_damage_scale = ds::gameplay::kNpcPhysicalScale; // native Knight HP to accepted100HP interface
    int dev_cutscene_transform = 0;   // 0=(x,y+200,-z), 1=raw, 2=(x,y+200,z), 3=(x,y,-z)
    int dev_cutscene_orientation = 0; // 0=Soulstruct SIBCAM camera-to-world transform; alternatives 1..4 diagnostic only
    char player[16] = "c0000";        // c0000 carries the converter's default Knight outfit; c2500 if absent
    int char_limit = 0;               // max animated character instances (0 = all MSB instances)
    bool anim_lod = true;             // pose update rate by projected size (false: every visible actor every frame)
    bool demo_char = false;           // integration example: API-driven c2500 walking a circle at the start
    bool demo_nav = false;            // integration example: c2500 walking navmesh paths (collision + navigation API)
    bool demo_api = false;            // integration example: all public APIs incl. an active API camera
    bool bench_spatial = false;       // spatial query benchmark at startup (after preload, before rendering)
    int collision_broad = 4;          // collision broad phase: 0 file (4 m grid in collision.dsc), 1 grid2, 2 grid1,
                                      // 3 bvh (collision.bvh), 4 auto (bvh if it loads, else file; Old 3DS
                                      // run 14: per-frame query set 0.91 ms vs 3.27 ms with the file grid)
    bool doors_open = false;          // object collision (converter --object-collision): doors/gates passable
    bool legacy_player_collision = false;  // player/camera collision: own grid loop instead of CollisionQuery
    bool chunk_major = true;          // sort draws by chunk (console: -14% CPU submit vs material order)
    bool front_to_back = false;        // opt-in until the Full graphics A/B is measured on hardware
    int submit_split = 0;             // >0: start the GPU after every N opaque world draws (Renderer::setSubmitSplit); opt-in until measured on hardware
    int fast_submit = 1;              // world and character draws write citro3d's command words directly; 2: also compare every pass with citro3d (Renderer::setFastSubmit), 0: citro3d alone
    bool stereo_overlap = true;       // 3D slider: submit the right eye while the GPU draws the left one (Renderer::setStereoOverlap); 0 waits as before
    bool texture_trilinear = false;   // blend two mip levels on world and character textures; opt-in until measured on hardware
    bool character_vram = true;       // character textures in free VRAM, map textures keep priority; frees linear memory for world geometry
    bool background_textures = true;  // read streamed map textures on the reader thread; a new cell appears once they are ready
    int ai_garbage_kb = 1024;          // Lua AI garbage kept between full collections (~40 ms each); 0 collects after every decision
    float bench = 0.0f;               // >0: automatic tour, seconds measured per waypoint
    float dev_tour = 0.0f;            // >0: in-game tour of maps/<map>/tour.txt, seconds measured per point (map_tour.h)
    float autoexit = 0.0f;            // >0: quit after this many seconds
    float screenshot_after = 0.0f;     // >0: capture both display buffers once after this many active seconds
    int log_bench = 0;                // >0: logging benchmark, a log line every N frames and four every 10 N
    bool csv = false;                 // start the profile and gameplay CSVs at startup (as X does)
    bool csv_capture_lock = false;    // test profile: prevent X from pausing/resuming CSV capture
    char shutdown_run_id[33] = {};    // optional fresh host nonce; empty keeps legacy unbound report
    uint64_t return_title = 0;        // >0: title to chain-load on exit (hardware test agent)
    bool source_lighting = true;      // lighting.dsl; lighting=0 keeps the original SH-only path
    bool atmospheric_fog = true;       // source FogBank curves, independent of fog-gate interactions
    bool full_roster = true;           // owner 2026-12-06: Burg keeps every enemy awake like the original;
                                       // 0 wakes residency units and groups by distance
    // Enemy AI runs only within this many metres of the player (resumes inside it, parks quiet
    // enemies 15 m beyond it); 0 runs every enemy every frame. Keep it above draw_distance and the
    // map's longest NpcThinkParam eye_dist (Burg 40 m).
    float ai_backread_m = 55.0f;
    bool fog_wall = true;              // owner 2026-12-06: dense PS1-style fog, opaque where the corners reach
                                       // draw_distance; sky and far background neither drawn nor loaded
    bool source_tone = true;           // source ToneCorrectBank final scene pass; HUD is excluded
    // PicaScale reduced-resolution world + GPU reconstruction (picascale_types.h: applyConfigKey).
    // Default: disabled / native, the renderer is unchanged.
    ds::picascale::UpscaleConfig upscale;
    bool water=true,contact_shadows=true; // optional visual pass, independent of gameplay/save state
    char prerender_root[128]="sdmc:/3ds/af02/prerender";  // dev_prerender output
    RenderDebugSettings render_debug; // honored only with DS_RENDER_DIAGNOSTICS=ON
    char source[64] = "defaults";
};

void loadConfig(Config* cfg);
inline bool allowFreeCameraToggle(const Config& cfg) { return cfg.dev_free_camera && cfg.game; }

} // namespace ds::app
