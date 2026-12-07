#include "game_runtime.h"
namespace ds::runtime {
using namespace ds::app;
void GameRuntime::initializeCinematic() {
    size_t source_bytes=0,resident_bytes=0;
    uint32_t kept_raw=0;
    double packing_ms=0;
    auto compact=[&](RemoActorPlayback& playback) {
        const size_t before=playback.residentBytes();
        if(!before)return;
        const uint64_t start=ticks();
        const bool packed=playback.compactLossless();
        packing_ms+=msSince(start);
        source_bytes+=before;resident_bytes+=playback.residentBytes();
        if(!packed)++kept_raw;
        logf("REMO pose RAM root=%s: %lu -> %lu B (%s; before next load)",playback.rootName(),
             (unsigned long)before,(unsigned long)playback.residentBytes(),
             packed?"lossless packed":"source layout retained");
    };
    map_.remo_actor_skin= nullptr;
    map_.remo_actor_skin_count= 0;
    map_.remo_actor_model= nullptr;
    map_.remo_actor_last_cut= 0;
    map_.diagnostic_actor_ready= false;

    map_.remo_boss_was_visible= map_.actors.asylum_boss_spawned &&
                                       map_.actors.world.visible(map_.actors.asylum_boss.handle());
    if (diagnostic_mode) {
        // Replace gameplay characters with the independently sampled REMO cast. Doors and
        // grates are map objects in this same CharacterWorld; hiding the entire world also
        // removed the source o8540 cell grates from the opening.
        for (int i = 0; i < map_.actors.actor_count; ++i) {
            map_.remo_map_actor_visible[i] = map_.actors.world.visible(map_.actors.actors[i].ch);
            map_.actors.world.setVisible(map_.actors.actors[i].ch, false);
        }
        if (map_.actors.asylum_boss_spawned) map_.actors.world.setVisible(map_.actors.asylum_boss.handle(), false);
        if (map_.actors.starting_cell_corpse) map_.actors.world.setVisible(map_.actors.starting_cell_corpse,false);
        logf("REMO visibility: hid %d gameplay characters; retained map objects and door poses",
             map_.actors.actor_count + (map_.actors.asylum_boss_spawned ? 1 : 0));
    }

    if(diagnostic_mode && cfg.dev_cutscene_actor) {
        const char* roots[]={"o0500_0000","o8540_0001","o8540_0002","o8540_0003","o8549_0000"};
        const uint32_t entities[]={1811600,1811101,1811102,1811103,UINT32_MAX};
        for(unsigned i=0;i<5;++i) {
            auto& slot=map_.remo_objects[i];
            for(uint32_t j=0;j<map_.actors.world.capacity();++j) {
                const auto h=map_.actors.world.handleAt(j);
                if(h && !strcmp(map_.actors.world.name(h),roots[i])) {slot.handle=h;break;}
            }
            if(!slot.handle) {logf("REMO object %s: model instance missing",roots[i]);continue;}
            slot.entity=entities[i];slot.model=map_.actors.world.modelData(map_.actors.world.model(slot.handle));
            slot.source_only=i==0 || i==4;
            slot.original_visible=i==0 ? !persistent_.progression.flag(kAsylumCompletionFlag) : map_.actors.world.visible(slot.handle);
            map_.actors.world.getTransform(slot.handle,&slot.original_transform);
            char path[256];snprintf(path,sizeof(path),"%s/cutscene_180101_%s.dca",map_.map_dir,roots[i]);
            if(!slot.model || !slot.playback.load(path,10,slot.entity,slot.model) ||
               strcmp(slot.playback.rootName(),roots[i])) {
                logf("REMO object %s: DCA unavailable or exact skeleton/root binding failed",roots[i]);
                slot.playback.shutdown();slot.handle=CharHandle();continue;
            }
            compact(slot.playback);
            slot.bones=slot.model->bone_count;
            slot.skin=static_cast<Mat34*>(malloc(sizeof(Mat34)*slot.bones));
            if(!slot.skin) {slot.playback.shutdown();slot.handle=CharHandle();logf("REMO object %s: pose allocation failed",roots[i]);continue;}
            logf("REMO object %s entity=%lu loaded=%lu bytes bones=%lu; exact source cut-local clock",
                 roots[i],(unsigned long)slot.entity,(unsigned long)slot.playback.residentBytes(),(unsigned long)slot.bones);
        }
    }
    if (cfg.dev_cutscene_actor && diagnostic_mode) {
        const int model = map_.actors.world.findModel("c2500");
        const CharacterData* data = map_.actors.world.modelData(model);
        char dca_path[224];
        snprintf(dca_path, sizeof(dca_path), "%s/cutscene_180101.dca", map_.map_dir);
        if (model < 0 || !data) {
            logf("REMO actor playback: c2500 model was not loaded (chars=%d)", cfg.chars ? 1 : 0);
        } else if (!map_.remo_actor_playback.load(dca_path, 30, 1810105, data)) {
            logf("REMO actor playback: DCA load or skeleton binding failed (%s)", dca_path);
        } else {
            // Compact each validated owner before admitting the next raw DCA.
            // Waiting until all eleven loads made the active player's 6.1 MB
            // allocation fail although the final packed cast fits. This uses
            // the existing exact float32 representation, with no asset changes.
            compact(map_.remo_actor_playback);
            map_.remo_actor_model = data;
            // Create the MSB-bound cutscene instance using its independent HKX world-root track.
            // Ordinary characters were hidden above; source map objects retain their visibility.
            const uint32_t bones = data->bone_count;
            map_.remo_actor_skin = static_cast<Mat34*>(malloc(sizeof(Mat34) * bones));
            CharTransform start{};
            if (map_.remo_actor_skin && map_.remo_actor_playback.sample(0.0f, &start, map_.remo_actor_skin, bones)) {
                map_.remo_actor_handle = map_.actors.world.create(model, start);
                map_.diagnostic_actor_ready = map_.remo_actor_handle &&
                    map_.actors.world.setName(map_.remo_actor_handle, "REMO_c2500_0004") &&
                    map_.actors.world.setExternalSkinMatrices(map_.remo_actor_handle, map_.remo_actor_skin, bones) &&
                    map_.actors.world.setVisible(map_.remo_actor_handle, false);
                if (map_.diagnostic_actor_ready) map_.remo_actor_skin_count = bones;
            }
            if (!map_.diagnostic_actor_ready) {
                if (map_.remo_actor_handle) map_.actors.world.destroy(map_.remo_actor_handle);
                free(map_.remo_actor_skin);
                map_.remo_actor_skin = nullptr;
                map_.remo_actor_handle = CharHandle();
                logf("REMO actor playback: instance or skin buffer setup failed");
            } else {
                logf("REMO actor playback: cut %04lu root %s entity %lu, %lu source samples, %lu bones",
                     (unsigned long)map_.remo_actor_playback.cutId(), map_.remo_actor_playback.rootName(),
                     (unsigned long)map_.remo_actor_playback.entityId(),
                     (unsigned long)map_.remo_actor_playback.sampleCount(), (unsigned long)map_.remo_actor_playback.boneCount());
                constexpr uint32_t entities[3] = {1810101, 1810107, 1810108};
                constexpr const char* roots[3] = {"c2500_0000", "c2500_0006", "c2500_0007"};
                for (uint32_t i = 0; i < 3; ++i) {
                    char actor_path[256];
                    snprintf(actor_path, sizeof(actor_path), "%s/cutscene_180101_0010_%s.dca", map_.map_dir, roots[i]);
                    ExtraRemoActor& slot = map_.extra_remo_actors[i];
                    logf("REMO startup: begin root %s entity %lu DCA load", roots[i],
                         (unsigned long)entities[i]);
                    const bool loaded = slot.playback.load(actor_path, 10, entities[i], data);
                    struct mallinfo after_load = mallinfo();
                    logf("REMO startup: %s root %s DCA load; heap %lu/%lu KiB, linear free %lu KiB",
                         loaded ? "finished" : "rejected", roots[i],
                         (unsigned long)(after_load.uordblks / 1024), (unsigned long)(after_load.arena / 1024),
                         (unsigned long)(linearSpaceFree() / 1024));
                    if (!loaded) {
                        logf("REMO actor playback: skipped %s (sidecar unavailable or invalid)", roots[i]);
                        continue;
                    }
                    compact(slot.playback);
                    slot.skin_count = data->bone_count;
                    slot.model = data;
                    slot.selected_cut = 10;
                    slot.skin = static_cast<Mat34*>(malloc(sizeof(Mat34) * slot.skin_count));
                    CharTransform actor_start{};
                    if (!slot.skin || !slot.playback.sample(0.0f, &actor_start, slot.skin, slot.skin_count)) {
                        free(slot.skin);
                        slot.skin = nullptr;
                        slot.skin_count = 0;
                        logf("REMO actor playback: pose buffer unavailable for %s", roots[i]);
                        continue;
                    }
                    logf("REMO startup: root %s pose sampled; creating CharacterWorld instance", roots[i]);
                    slot.handle = map_.actors.world.create(model, actor_start);
                    slot.entity_id = entities[i];
                    char instance_name[24];
                    snprintf(instance_name, sizeof(instance_name), "REMO_%s", roots[i]);
                    if (!slot.handle || !map_.actors.world.setName(slot.handle, instance_name) ||
                        !map_.actors.world.setExternalSkinMatrices(slot.handle, slot.skin, slot.skin_count) ||
                        !map_.actors.world.setVisible(slot.handle, false)) {
                        if (slot.handle) map_.actors.world.destroy(slot.handle);
                        slot.handle = CharHandle();
                        free(slot.skin);
                        slot.skin = nullptr;
                        slot.skin_count = 0;
                        logf("REMO actor playback: instance setup failed for %s", roots[i]);
                        continue;
                    }
                    struct mallinfo after_create = mallinfo();
                    logf("REMO startup: root %s instance ready; heap %lu/%lu KiB, linear free %lu KiB",
                         roots[i], (unsigned long)(after_create.uordblks / 1024),
                         (unsigned long)(after_create.arena / 1024), (unsigned long)(linearSpaceFree() / 1024));
                    logf("REMO actor playback: cut 0010 root %s entity %lu, %lu source samples, %lu bones",
                         roots[i], (unsigned long)entities[i], (unsigned long)slot.playback.sampleCount(),
                         (unsigned long)slot.playback.boneCount());
                    // Reuse the exact MSB/NpcParam appearance already converted in c2500.dsa.
                    // Default mask 0 would draw every optional weapon on these unarmed Hollows.
                    bool appearance_bound=false;
                    for(uint32_t j=0;j<data->instance_count;++j) {
                        const auto& in=data->instances[j];
                        if(in.entity_id==int32_t(entities[i]) && !strcmp(in.name,roots[i])) {
                            map_.actors.world.setDisplayMask(slot.handle,in.reserved);appearance_bound=true;break;
                        }
                    }
                    if(!appearance_bound)logf("REMO actor %s: source instance appearance unavailable",roots[i]);
                }

                const int player_model_index = map_.actors.world.findModel("c0000");
                const CharacterData* player_data = map_.actors.world.modelData(player_model_index);
                if (!player_data) {
                    logf("REMO player playback: Knight model c0000 is unavailable");
                } else {
                    struct Binding { const char* file; const char* name; uint32_t cut; uint32_t entity; bool multi; };
                    const Binding bindings[2] = {
                        {"cutscene_180101_player.dca", "REMO_active_Knight", 10, 0, true},
                        {"cutscene_180101_c0000_0003.dca", "REMO_c0000_0003", 30, 6024, true},
                    };
                    for (uint32_t i = 0; i < 2; ++i) {
                        const Binding& binding = bindings[i];
                        ExtraRemoActor& slot = map_.extra_remo_actors[3 + i];
                        slot.player_appearance = true;
                        char actor_path[256];
                        snprintf(actor_path, sizeof(actor_path), "%s/%s", map_.map_dir, binding.file);
                        if (!slot.playback.load(actor_path, binding.cut, binding.entity, player_data)) {
                            logf("REMO player playback: skipped %s (sidecar or c0000 skeleton mismatch)",
                                 binding.name);
                            continue;
                        }
                        compact(slot.playback);
                        slot.entity_id = binding.entity;
                        slot.selected_cut = binding.cut;
                        slot.multi_cut = binding.multi;
                        slot.model = player_data;
                        slot.skin_count = player_data->bone_count;
                        slot.skin = static_cast<Mat34*>(malloc(sizeof(Mat34) * slot.skin_count));
                        CharTransform actor_start{};
                        if (!slot.skin || !slot.playback.sample(0.0f, &actor_start, slot.skin, slot.skin_count)) {
                            free(slot.skin);
                            slot.skin = nullptr;
                            slot.skin_count = 0;
                            logf("REMO player playback: pose buffer unavailable for %s", binding.name);
                            continue;
                        }
                        slot.handle = map_.actors.world.create(player_model_index, actor_start);
                        if (!slot.handle || !map_.actors.world.setName(slot.handle, binding.name) ||
                            !map_.actors.world.setExternalSkinMatrices(slot.handle, slot.skin, slot.skin_count) ||
                            !map_.actors.world.setVisible(slot.handle, false)) {
                            if (slot.handle) map_.actors.world.destroy(slot.handle);
                            slot.handle = CharHandle();
                            free(slot.skin);
                            slot.skin = nullptr;
                            slot.skin_count = 0;
                            logf("REMO player playback: actor instance setup failed for %s", binding.name);
                            continue;
                        }
                        logf("REMO actor playback: cut %04lu root %s entity %lu, %lu source samples, %lu bones",
                             (unsigned long)slot.playback.cutId(), slot.playback.rootName(),
                             (unsigned long)slot.playback.entityId(),
                             (unsigned long)slot.playback.sampleCount(), (unsigned long)slot.playback.boneCount());
                    }
                }
            }
        }
    } else if (cfg.dev_cutscene_actor) {
        logf("REMO actor playback ignored: requires dev_cutscene=180101");
    }
    if (diagnostic_mode && cfg.dev_cutscene_actor) {
        logf("REMO lossless poses: %lu -> %lu B, saved %lu B; %lu raw, %.1f ms; linear free %lu KiB",
             (unsigned long)source_bytes, (unsigned long)resident_bytes,
             (unsigned long)(source_bytes - resident_bytes), (unsigned long)kept_raw,
             packing_ms, (unsigned long)(linearSpaceFree() / 1024));
    }
}
}
