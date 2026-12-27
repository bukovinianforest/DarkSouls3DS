#include "app_config.h"
#include <3ds.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "ui/title_startup.h"
#include "ui/ui_types.h"
namespace ds::app {
bool loadConfigFile(const char* path, Config* cfg) {
    FILE* f = fopen(path, "r");
    if (!f) return false;
    char line[160];
    while (fgets(line, sizeof(line), f)) {
        char key[32], val[150];
        if (line[0] == '#' || sscanf(line, " %31[^= ] = %149s", key, val) != 2) continue;
        if (ds::picascale::applyConfigKey(&cfg->upscale,key,val)) continue;
        if (!strcmp(key,"prerender_root")) {if(strlen(val)<sizeof(cfg->prerender_root))snprintf(cfg->prerender_root,sizeof(cfg->prerender_root),"%s",val);continue;}
        if (!strcmp(key, "map")) snprintf(cfg->map, sizeof(cfg->map), "%.15s", val);
        else if (!strcmp(key, "player")) snprintf(cfg->player, sizeof(cfg->player), "%.15s", val);
        else if (!strcmp(key, "data_root")) snprintf(cfg->data_root, sizeof(cfg->data_root), "%.95s", val);
        else if (!strcmp(key, "save_dir")) snprintf(cfg->save_dir, sizeof(cfg->save_dir), "%.159s", val);
        else if (!strcmp(key, "log_dir")) snprintf(cfg->log_dir, sizeof(cfg->log_dir), "%.95s", val);
        else if (!strcmp(key, "dev_free_camera")) cfg->dev_free_camera = atoi(val) != 0;
        else if (!strcmp(key, "lod1_distance")) cfg->lod1_distance = float(atof(val));
        else if (!strcmp(key, "draw_distance")) cfg->draw_distance = float(atof(val));
        else if (!strcmp(key, "fov")) cfg->fov = float(atof(val));
        else if (!strcmp(key, "fps")) cfg->fps = float(atof(val));
        else if (!strcmp(key, "catch_up")) cfg->catch_up = atoi(val) != 0;
        else if (!strcmp(key, "budget_mb")) cfg->budget_mb = atoi(val);
        else if (!strcmp(key, "stream_kb")) cfg->stream_kb = atoi(val);
        else if (!strcmp(key, "crc")) cfg->crc = atoi(val) != 0;
        else if (!strcmp(key, "color565")) cfg->color565 = atoi(val) != 0;
        else if (!strcmp(key, "async")) cfg->async = atoi(val) != 0;
        else if (!strcmp(key, "chars")) cfg->chars = atoi(val) != 0;
        else if (!strcmp(key, "title_screen")) cfg->title_screen = atoi(val) != 0;
        else if (!strcmp(key, "sound")) cfg->sound = atoi(val) != 0;
        else if (!strcmp(key, "ambience_gain")) cfg->ambience_gain = float(atof(val));
        else if (!strcmp(key, "camera_sensitivity")) cfg->camera_sensitivity = ds::ui::cameraSpeedScale(ds::ui::cameraSpeedStep(float(atof(val))));
        else if (!strcmp(key, "controls")) cfg->controls = !strcmp(val, "classic") ? 1 : !strcmp(val, "remastered") ? 2 : 0;
        else if (!strcmp(key, "ambience_log")) cfg->ambience_log = atoi(val) != 0;
        else if (!strcmp(key, "combat_pressure")) cfg->combat_pressure = atoi(val) != 0;
        else if (!strcmp(key, "dev_pressure_npcs")) cfg->dev_pressure_npcs = atoi(val);
        else if (!strcmp(key, "dev_burg_npc_models")) cfg->dev_burg_npc_models = atoi(val)&3;
        else if (!strcmp(key, "dev_burg_encounter")) cfg->dev_burg_encounter = atoi(val);
        else if (!strcmp(key, "dev_burg_input")) cfg->dev_burg_input = atoi(val);
        else if (!strcmp(key, "dev_burg_no_npcs")) cfg->dev_burg_no_npcs = atoi(val)!=0;
        else if (!strcmp(key, "combat_log")) cfg->combat_log = atoi(val) != 0;
        else if (!strcmp(key, "camera_debug")) cfg->camera_debug = atoi(val) != 0;
        else if (!strcmp(key, "ui")) cfg->ui = atoi(val) != 0;
        else if (!strcmp(key, "ui_style")) snprintf(cfg->ui_style, sizeof(cfg->ui_style), "%.11s", val);
        else if (!strcmp(key, "ui_skin")) snprintf(cfg->ui_skin, sizeof(cfg->ui_skin), "%.95s", val);
        else if (!strcmp(key, "enemy_ai_entity")) { // legacy single-entity override
            cfg->enemy_ai_count = atoi(val) > 0 ? 1 : 0;
            if (cfg->enemy_ai_count) cfg->enemy_ai_entities[0] = atoi(val);
        }
        else if (!strcmp(key, "enemy_ai_entities")) {
            cfg->enemy_ai_count = 0;
            const char* p = val;
            while (*p && cfg->enemy_ai_count < 12) {
                char* end = nullptr;
                const long id = strtol(p, &end, 10);
                if (end == p) break;
                if (id > 0 && id <= INT32_MAX) cfg->enemy_ai_entities[cfg->enemy_ai_count++] = int(id);
                p = *end == ',' ? end + 1 : end;
                if (*end != ',') break;
            }
        }
        else if (!strcmp(key, "enemy_ai_all")) cfg->enemy_ai_all = atoi(val);
        else if (!strcmp(key, "original_ai")) cfg->original_ai = atoi(val)!=0;
        else if (!strcmp(key, "start"))
            cfg->has_start = sscanf(val, "%f,%f,%f,%f", &cfg->start[0], &cfg->start[1], &cfg->start[2], &cfg->start[3]) == 4;
        else if (!strcmp(key, "game")) cfg->game = atoi(val) != 0;
        else if (!strcmp(key, "dev_start_cell")) cfg->dev_start_cell = atoi(val) != 0;
        else if (!strcmp(key, "dev_cutscene")) cfg->dev_cutscene = atoi(val);
        else if (!strcmp(key, "dev_cutscene_actor")) cfg->dev_cutscene_actor = atoi(val) != 0;
        else if (!strcmp(key, "dev_opening")) cfg->dev_opening = atoi(val) != 0;
        else if (!strcmp(key, "dev_ai_autoplay")) cfg->dev_ai_autoplay = atoi(val) != 0;
        else if (!strcmp(key, "dev_recovery_autoplay")) cfg->dev_recovery_autoplay = atoi(val);
        else if (!strcmp(key, "dev_oscar_autoplay")) cfg->dev_oscar_autoplay = atoi(val) != 0;
        else if (!strcmp(key, "dev_ball_oscar_autoplay")) cfg->dev_ball_oscar_autoplay = atoi(val) != 0;
        else if (!strcmp(key, "dev_bonfire_ball_autoplay")) cfg->dev_bonfire_ball_autoplay = atoi(val) != 0;
        else if (!strcmp(key, "dev_boss_combat_autoplay")) cfg->dev_boss_combat_autoplay = atoi(val) != 0;
        else if (!strcmp(key, "dev_oscar_f2_autoplay")) cfg->dev_oscar_f2_autoplay = atoi(val) != 0;
        else if (!strcmp(key, "dev_oscar_fog_autoplay")) cfg->dev_oscar_fog_autoplay = atoi(val) != 0;
        else if (!strcmp(key, "dev_route_resume")) cfg->dev_route_resume = atoi(val);
        else if (!strcmp(key, "dev_firelink_input")) cfg->dev_firelink_input = atoi(val);
        else if (!strcmp(key, "dev_crow_input")) cfg->dev_crow_input = atoi(val);
        else if (!strcmp(key, "dev_scene")) cfg->dev_scene = atoi(val);
        else if (!strcmp(key, "dev_prerender")) cfg->dev_prerender = atoi(val);
        else if (!strcmp(key, "dev_route_autoplay")) cfg->dev_route_autoplay = atoi(val) != 0;
        else if (!strcmp(key, "dev_boss_arena")) cfg->dev_boss_arena = atoi(val) != 0;
        else if (!strcmp(key, "boss_damage_scale")) cfg->boss_damage_scale = float(atof(val));
        else if (!strcmp(key, "dev_cutscene_transform")) cfg->dev_cutscene_transform = atoi(val);
        else if (!strcmp(key, "dev_cutscene_orientation")) cfg->dev_cutscene_orientation = atoi(val);
        else if (!strcmp(key, "char_limit")) cfg->char_limit = atoi(val);
        else if (!strcmp(key, "anim_lod")) cfg->anim_lod = atoi(val) != 0;
        else if (!strcmp(key, "demo_char")) cfg->demo_char = atoi(val) != 0;
        else if (!strcmp(key, "demo_nav")) cfg->demo_nav = atoi(val) != 0;
        else if (!strcmp(key, "demo_api")) cfg->demo_api = atoi(val) != 0;
        else if (!strcmp(key, "bench_spatial")) cfg->bench_spatial = atoi(val) != 0;
        else if (!strcmp(key, "doors")) cfg->doors_open = !strcmp(val, "open");
        else if (!strcmp(key, "player_collision")) cfg->legacy_player_collision = !strcmp(val, "legacy");
        else if (!strcmp(key, "collision_broad")) {
            static const char* const names[] = {"file", "grid2", "grid1", "bvh", "auto"};
            for (int i = 0; i < 5; i++)
                if (!strcmp(val, names[i])) cfg->collision_broad = i;
        }
        else if (!strcmp(key, "sort")) {
            cfg->chunk_major = strcmp(val, "material") != 0;
            cfg->front_to_back = !strcmp(val, "depth");
        }
        else if (!strcmp(key, "submit_split")) cfg->submit_split = atoi(val) > 0 ? atoi(val) : 0;
        else if (!strcmp(key, "fast_submit")) cfg->fast_submit = atoi(val) < 0 ? 0 : (atoi(val) > 2 ? 2 : atoi(val));
        else if (!strcmp(key, "stereo_overlap")) cfg->stereo_overlap = atoi(val) != 0;
        else if (!strcmp(key, "texture_trilinear")) cfg->texture_trilinear = atoi(val) != 0;
        else if (!strcmp(key, "character_vram")) cfg->character_vram = atoi(val) != 0;
        else if (!strcmp(key, "background_textures")) cfg->background_textures = atoi(val) != 0;
        else if (!strcmp(key, "ai_garbage_kb")) {
            const int kb = atoi(val);
            cfg->ai_garbage_kb = kb <= 0 ? 0 : kb > 65536 ? 65536 : kb;
        }
        else if (!strcmp(key, "bench")) cfg->bench = float(atof(val));
        else if (!strcmp(key, "dev_tour")) cfg->dev_tour = float(atof(val));
        else if (!strcmp(key, "autoexit")) cfg->autoexit = float(atof(val));
        else if (!strcmp(key, "screenshot_after")) cfg->screenshot_after = float(atof(val));
        else if (!strcmp(key, "log_bench")) cfg->log_bench = atoi(val);
        else if (!strcmp(key, "csv")) cfg->csv = atoi(val) != 0;
        else if (!strcmp(key, "csv_capture_lock")) cfg->csv_capture_lock = atoi(val) != 0;
        else if (!strcmp(key, "shutdown_run_id")) {
            cfg->shutdown_run_id[0]=0;
            if(strlen(val)==32)memcpy(cfg->shutdown_run_id,val,33);
        }
        else if (!strcmp(key, "return_title")) cfg->return_title = strtoull(val, nullptr, 16);
        else if (!strcmp(key, "lighting")) cfg->source_lighting = atoi(val) != 0;
        else if (!strcmp(key, "source_tone")) cfg->source_tone = atoi(val) != 0;
        else if (!strcmp(key, "atmospheric_fog")) cfg->atmospheric_fog = atoi(val) != 0;
        else if (!strcmp(key, "fog_wall")) cfg->fog_wall = atoi(val) != 0;
        else if (!strcmp(key, "full_roster")) cfg->full_roster = atoi(val) != 0;
        else if (!strcmp(key, "ai_backread_m")) {
            const float m = float(atof(val));
            cfg->ai_backread_m = m > 0.0f ? (m < 1000.0f ? m : 1000.0f) : 0.0f;
        }
        else if (!strcmp(key, "water")) cfg->water = atoi(val) != 0;
        else if (!strcmp(key, "contact_shadows")) cfg->contact_shadows = atoi(val) != 0;
        else if (!strcmp(key,"render_debug"))cfg->render_debug.mode=RenderDebugMode(atoi(val));
        else if (!strcmp(key,"render_no_cull"))cfg->render_debug.no_cull=atoi(val)!=0;
        else if (!strcmp(key,"render_no_fog"))cfg->render_debug.no_fog=atoi(val)!=0;
        else if (!strcmp(key,"render_no_lightmap"))cfg->render_debug.no_lightmap=atoi(val)!=0;
    }
    fclose(f);
    snprintf(cfg->source, sizeof(cfg->source), "%.63s", path);
    return true;
}

// Standalone titles use their own override and bundled configuration. The hardware
// runner's shared SD override remains unchanged for luna/opus/production and ordinary 3DSX use.
// A title that carries the game's data keeps to its bundled configuration (bundledDataRoot).
void loadConfig(Config* cfg) {
    Config own=*cfg;
    if(loadConfigFile("romfs:/config.ini",&own) && ds::ui::bundledDataRoot(own.data_root)) {*cfg=own;return;}
    u64 title=0;
    const bool identified=R_SUCCEEDED(APT_GetProgramID(&title));
    const auto paths=ds::ui::titleConfigurationPaths(title,identified);
    if (!loadConfigFile(paths.first,cfg)) loadConfigFile(paths.second,cfg);
}


} // namespace ds::app
