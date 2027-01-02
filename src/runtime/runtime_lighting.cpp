#include "game_runtime.h"
#include "map_paths.h"
namespace ds::runtime {
using namespace ds::app;
// The light of the map from the first or the second set of its area (lighting.dsl, lighting_1.dsl).
bool GameRuntime::loadMapLight() {
    char light_path[192];
    map_.light_loaded=map_.light_slot;
    mapFile(light_path, sizeof(light_path), cfg.data_root, cfg.map, map_.light_slot ? "lighting_1.dsl" : "lighting.dsl");
    const LoadError lerr = loadLighting(light_path, &map_.light_data);
    LightingConfig lcfg;
    lcfg.znear = map_.rset.znear;
    lcfg.zfar = map_.rset.zfar;
    lcfg.fog_near = map_.rset.fog_near;
    lcfg.fog_far = map_.rset.fog_far;
    lcfg.fog_depth = map_.rset.fog_depth;
    lcfg.distance_fog = map_.rset.distance_fog;
    lcfg.fog_wall = map_.rset.fog_wall;
    memcpy(lcfg.scene_fog_color, map_.scene.data().info->fog_color, sizeof(lcfg.scene_fog_color));
    map_.lighting_on = lerr == LoadError::None &&
                  map_.lighting.init(&map_.light_data, collisionPartName, &map_.coll, map_.coll.part_count, lcfg);
    // A cinematic view range applied before lighting existed (GameRuntime::applyViewRange).
    const RenderSettings& live = renderer.settings();
    if (map_.lighting_on && (live.zfar != lcfg.zfar || live.fog_far != lcfg.fog_far || live.fog_wall_clear != 0))
        map_.lighting.setViewRange(live.zfar, live.fog_far, live.fog_wall_clear);
    logf("lighting: %s (%s: %s, %lu zones, %lu point lights)", map_.lighting_on ? "source" : "original",
         map_.light_slot ? "lighting_1.dsl" : "lighting.dsl", loadErrorString(lerr), (unsigned long)map_.light_data.zone_count,
         (unsigned long)map_.light_data.point_count);
    return renderer.setWorldLighting(map_.lighting_on ? &map_.lighting : nullptr);
}
void GameRuntime::switchMapLight() {
    if(map_.light_slot==map_.light_loaded || !cfg.source_lighting || !map_.world.valid())return;
    map_.releaseLighting();
    if(!loadMapLight() || !map_.lighting_on) { // no second set on this card: the first one goes on
        map_.releaseLighting();map_.light_slot=0;loadMapLight();map_.light_slot=map_.light_loaded=1;
    }
}
bool GameRuntime::initializeLighting() {
    // Source lighting (docs/LIGHTING_INTEGRATION.md): optional. Without lighting.dsl, with lighting=0 or if
    // the file fails validation, characters and fog are drawn exactly as before.

    // Every supported map exports FGX2, including an explicit empty set.
    const bool require_gates=true;
    const bool surface_requested=cfg.water || cfg.contact_shadows || cfg.source_lighting;
    map_.surfaces_ready=surface_requested && map_.surfaces.init(map_.map_dir,cfg.water,true,require_gates);
    if(surface_requested && !map_.surfaces_ready) {
        logf("source presentation unavailable: bombs/gates required; reject map activation");return false;
    }
    map_.strikes.bind(map_.surfaces_ready ? map_.surfaces.strikes() : nullptr);
    map_.actors.strikes=map_.strikes.ready() ? &map_.strikes : nullptr;
    logf("visual surfaces: renderer=%u water=%u source_patches=%lu water_asset=%s contact_shadows=%u GPU_bytes=%lu",
         unsigned(map_.surfaces_ready),unsigned(map_.surfaces.waterReady()),(unsigned long)map_.surfaces.waterPatches(),
         cfg.water ? loadErrorString(map_.surfaces.waterError()) : "disabled",unsigned(map_.surfaces_ready && cfg.contact_shadows),
         (unsigned long)map_.surfaces.gpuBytes());

    map_.lighting_on= false;bool world_ready=true;
    if (cfg.source_lighting && map_.world.valid()) {
        world_ready=loadMapLight();
    } else {
        logf("lighting: original (%s)", cfg.source_lighting ? "no collision world" : "lighting=0");
    }
    if(!map_.lighting_on)world_ready=renderer.setWorldLighting(nullptr);
    logf("world source lighting: bound=%u source_parts=%lu fog_records=%lu",unsigned(world_ready),
         (unsigned long)map_.light_data.world_zone_count,(unsigned long)map_.light_data.fog_count);
    if(map_.scene.data().context_count && (!map_.lighting_on || !world_ready)) {
        logf("adjacent visuals: source lighting unavailable; reject activation");
        return false;
    }
    unsigned unsupported_tones=0,deferred_contrast=0;
    for(uint32_t i=0;i<map_.light_data.tone_count;++i) {
        const SourceTone tone=map_.light_data.tones[i].tone;
        if(!tone.supported())++unsupported_tones;
        else if(tone.deferredContrast())++deferred_contrast;
    }
    logf("source tone: enabled=%u bindings=%lu unsupported=%u contrast_deferred=%u policy=LDR-brightness-saturation-after-fog",
         unsigned(cfg.source_tone),(unsigned long)map_.light_data.tone_count,unsupported_tones,deferred_contrast);
    logf("bonfire visuals: source_emitters=%lu texture=%s GPU_bytes=%lu",
         (unsigned long)map_.light_data.flame_count,map_.surfaces.flameReady() ? "ready" : "unavailable",
         (unsigned long)map_.surfaces.gpuBytes());
    applyAsylumEffects(); // the constructor's door states for this session (doors now exist)

    // Oscar's rewards are granted during dialogue; defer their notices so the dialogue panel
    // cannot obscure the only visual confirmation of item acquisition.

    oscar_notice_count= 0;
    oscar_notice_next= 0;
    return true;

}
}
