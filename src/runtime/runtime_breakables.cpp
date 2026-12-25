// Breakable props of the current map (MapSession::Breakables): load-time binding of
// maps/<map>/breakables.dbk to the loaded scene and collision, the player's break sources of this
// frame (roll and contact here; melee is sampled with the blade in updatePlayerAttack), the effects
// of a break (mesh hidden at the frame boundary, collision removed, save marked, sound, debris pile,
// hidden treasure) and the debris draw. Allocation happens in loadBreakables only.
#include "game_runtime.h"
#include "map_paths.h"
#include "gameplay/props/breakable_source_tables.h"
#include "gameplay/props/breakable_treasures.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace ds::runtime {
using namespace ds::app;
namespace {

const char* sourceName(BreakSource source) {
    switch (source) {
        case BreakSource::PlayerMelee: return "melee";
        case BreakSource::PlayerRoll: return "roll";
        case BreakSource::PlayerProjectile: return "projectile";
        case BreakSource::PlayerContact: return "contact";
        case BreakSource::NpcAttack: return "npc";
        case BreakSource::NpcProjectile: return "npc_projectile";
        case BreakSource::NpcContact: return "npc_contact";
        case BreakSource::Hazard: return "hazard";
    }
    return "unknown";
}

// The largest bone count of the pack's debris models (DebrisPool::skin writes bone_count matrices).
// A block starts with u32 dsa_bytes and u32 texture_bytes[texture_count], padded to 16; the DSA follows
// (FileHeader, section table, INFO). A block whose INFO does not read back is skipped here (the cache
// validates every block again before its upload; drawBreakables skips a model above the result).
// 0: the pack is missing or no block reads back.
uint32_t debrisMaxBones(const char* path, const BreakableTable& table) {
    FILE* f = std::fopen(path, "rb");
    if (!f) return 0;
    uint32_t most = 0;
    for (uint32_t m = 0; m < table.model_count; ++m) {
        const dsf::DebrisModel& model = table.models[m];
        bool found = false;
        dsf::FileHeader header;
        dsf::SectionEntry sections[32];
        const uint32_t dsa = (4u + 4u * model.texture_count + 15u) & ~15u;
        if (model.texture_count && model.texture_count <= DebrisBlock::kMaxTextures &&
            uint64_t(dsa) + sizeof(header) <= model.pack_bytes &&
            !std::fseek(f, long(model.pack_offset + dsa), SEEK_SET) && std::fread(&header, sizeof(header), 1, f) == 1 &&
            header.magic == dsf::kCharMagic && header.section_count && header.section_count <= 32 &&
            uint64_t(dsa) + header.section_table_offset + header.section_count * sizeof(dsf::SectionEntry) <= model.pack_bytes &&
            !std::fseek(f, long(model.pack_offset + dsa + header.section_table_offset), SEEK_SET) &&
            std::fread(sections, sizeof(dsf::SectionEntry), header.section_count, f) == header.section_count) {
            for (uint32_t s = 0; s < header.section_count && !found; ++s) {
                if (sections[s].type != dsf::kSecCharInfo) continue;
                dsf::CharInfo info;
                if (sections[s].size < sizeof(info) || uint64_t(dsa) + sections[s].offset + sizeof(info) > model.pack_bytes ||
                    std::fseek(f, long(model.pack_offset + dsa + sections[s].offset), SEEK_SET) ||
                    std::fread(&info, sizeof(info), 1, f) != 1)
                    break;
                if (info.bone_count > most) most = info.bone_count;
                found = true;
            }
        }
    }
    std::fclose(f);
    return most;
}
}  // namespace

void GameRuntime::loadBreakables() {
    auto& b = map_.breakables;
    if (b.table.buffer || b.on) map_.releaseBreakables();
    breakable_table_loaded_ = false;
    const uint32_t map_id = world_maps::id(cfg.map);
    char path[224];
    std::snprintf(path, sizeof(path), "%s/breakables.dbk", map_.map_dir);
    if (cerr != LoadError::None || !map_.coll.data || !map_.scene.data().meta) {
        logf("breakables: off map=%s reason=no-collision", cfg.map);
        return;
    }
    const LoadError e = ds::loadBreakables(path, &b.table);
    if (e != LoadError::None) {
        logf("breakables: off map=%s file=%s reason=%s", cfg.map, path, loadErrorString(e));
        return;
    }
    const auto* scene_header = reinterpret_cast<const dsf::FileHeader*>(map_.scene.data().meta);
    const auto* coll_header = reinterpret_cast<const dsf::FileHeader*>(map_.coll.data);
    const char* reason = nullptr;
    if (b.table.map != map_id) reason = "map-id";
    else if (b.table.scene_meta_crc32 != scene_header->meta_crc32) reason = "scene-crc";
    else if (b.table.collision_crc32 != coll_header->meta_crc32) reason = "collision-crc";
    if (reason) {
        logf("breakables: off map=%s reason=%s table=%u scene=%08lx/%08lx collision=%08lx/%08lx", cfg.map, reason,
             unsigned(b.table.map), (unsigned long)b.table.scene_meta_crc32, (unsigned long)scene_header->meta_crc32,
             (unsigned long)b.table.collision_crc32, (unsigned long)coll_header->meta_crc32);
        map_.releaseBreakables();
        return;
    }
    auto off = [&](const char* why) {
        logf("breakables: off map=%s reason=%s records=%lu", cfg.map, why, (unsigned long)b.table.record_count);
        map_.releaseBreakables();
    };
    const uint32_t cells = map_.scene.data().cell_count;
    b.cell_first = static_cast<uint32_t*>(std::malloc(sizeof(uint32_t) * (size_t(cells) + 1)));
    b.run_order = static_cast<uint32_t*>(std::malloc(sizeof(uint32_t) * (size_t(b.table.run_count) + 1)));
    b.hide = static_cast<uint8_t*>(std::calloc((size_t(b.table.record_count) + 7) / 8, 1));
    if (!b.cell_first || !b.run_order || !b.hide) return off("out-of-memory");
    if (!buildCellRunIndex(b.table, cells, b.cell_first, b.run_order)) return off("run-cell");
    uint32_t bytes = 0;
    b.bits = persistent_.progression.brokenBits(map_id, b.table.table_hash, &bytes);
    if (!b.bits || uint64_t(bytes) * 8 < b.table.record_count) return off("save-bitset");
    // Every collision part must be removable before anything is switched: a prop that breaks later
    // must not leave its collision behind.
    for (uint32_t i = 0; i < b.table.record_count; ++i) {
        const uint32_t part = b.table.records[i].coll_part;
        if (part != dsf::kNoCollPart && (part >= map_.coll.part_count || !map_.world.preparePartRemoval(part)))
            return off("collision-part");
    }
    if (!b.system.init(&b.table, b.bits)) return off("system");
    if (!map_.scene.setBreakableMask(b.table.runs, b.table.run_count, b.cell_first, b.run_order, b.bits))
        return off("scene-mask");
    // Saved breaks: collision gone now, mesh masked on every blob arrival (and here for any blob
    // already resident; no frame has drawn this scene yet).
    for (uint32_t i = 0; i < b.table.record_count; ++i) {
        if (!b.system.broken(i)) continue;
        const auto& rec = b.table.records[i];
        ++b.broken;
        if (rec.coll_part != dsf::kNoCollPart && !map_.world.removePart(rec.coll_part))
            logf("breakables: saved break index=%lu part=%lu not removed", (unsigned long)i, (unsigned long)rec.coll_part);
        map_.scene.hideBreakable(i, rec.first_run, rec.run_count);
    }
    for (unsigned t = 0; t < breakable_treasure::kHiddenCount; ++t) {
        b.treasure_record[t] = -1;
        if (breakable_treasure::kHidden[t].map != map_id) continue;
        for (uint32_t i = 0; i < b.table.record_count; ++i)
            if (b.table.records[i].entity_id == breakable_treasure::kHidden[t].breakable) { b.treasure_record[t] = int32_t(i); break; }
    }
    map_.actors.breakables = &b.system;
    b.on = true;
    // Debris: optional. Without the pack (or memory) props still break, nothing flies.
    char pack[224];
    mapFile(pack, sizeof(pack), cfg.data_root, cfg.map, "breakables/debris.dpk");
    b.skin_bones = b.table.model_count ? debrisMaxBones(pack, b.table) : 0;
    if (b.skin_bones) {
        b.skin = static_cast<Mat34*>(std::malloc(sizeof(Mat34) * DebrisPool::kPiles * b.skin_bones));
        b.debris = b.skin && b.piles.init() && b.cache.start(pack, &b.table);
        if (!b.debris) {
            b.cache.stop(&renderer);
            b.piles.shutdown();
            std::free(b.skin);
            b.skin = nullptr;
            b.skin_bones = 0;
        }
    }
    breakable_table_loaded_ = b.debris;  // preloadMap reserves DebrisCache::kBudget for the models
    logf("breakables: map=%s records=%lu runs=%lu models=%lu broken=%lu debris=%s max_bones=%lu hidden_treasures=%d/%d/%d",
         cfg.map, (unsigned long)b.table.record_count, (unsigned long)b.table.run_count, (unsigned long)b.table.model_count,
         (unsigned long)b.broken, b.debris ? "on" : "off", (unsigned long)b.skin_bones, int(b.treasure_record[0]),
         int(b.treasure_record[1]), int(b.treasure_record[2]));
}

void GameRuntime::updateBreakables(float dt) {
    auto& b = map_.breakables;
    auto& A = map_.actors;
    // The shots' map impacts of this frame, drained every frame even with breakables off (the ring holds
    // 16 and drops its oldest): a shot of the player goes through AtkParam_Pc, any other through
    // AtkParam_Npc. A bomb (blast_radius > 0) breaks by its blast sphere alone: the carrier bullet has no
    // attack of its own (Bullet 110 / 25400 atkId 0), the child's row (1052 / 25400) is the blast's.
    WorldImpact impacts[ProjectilePool::kImpactCapacity];
    const uint32_t impact_count = A.projectiles.takeWorldImpacts(impacts, ProjectilePool::kImpactCapacity);
    if (!b.on) return;
    for (uint32_t k = 0; k < impact_count; ++k) {
        const WorldImpact& hit = impacts[k];
        const bool mine = hit.attacker == A.player_combat;
        const uint8_t atk_obj = mine ? breakable_source::atkObjPc(hit.atk_param) : breakable_source::atkObjNpc(hit.atk_param);
        const BreakSource source = mine ? BreakSource::PlayerProjectile : BreakSource::NpcProjectile;
        if (hit.blast_radius > 0.0f) b.system.overlapSphere(hit.point, hit.blast_radius, atk_obj, source);
        else if (hit.part != WorldImpact::kNoPart) b.system.hitPart(hit.part, hit.point, hit.direction, atk_obj, source);
    }
    if (player.health() > 0) {
        // Roll: TAE type 307 BehaviorJudgeID 504 (BehaviorParam_PC 504 -> AtkParam_Pc 304, atkObj 1), a
        // 0.7 m sphere on c0000 dummy 8 while the roll clip is inside its window.
        if (A.player_model >= 0 && A.player_anim >= 0 && A.player_skin) {
            const CharacterData& c = playerView(&A);
            if (uint32_t(A.player_anim) < c.anim_count && breakable_source::kRollDummyBone < c.bone_count) {
                const uint32_t clip = c.anims[A.player_anim].id;
                for (const auto& w : breakable_source::kRollWindows) {
                    if (w.anim != clip) continue;
                    if (A.player_time >= w.startS && A.player_time < w.endS) {
                        const auto& m = A.player_skin[breakable_source::kRollDummyBone].m;
                        const float* p = breakable_source::kRollDummyPosition;
                        const Vec3 q(m[0][0] * p[0] + m[0][1] * p[1] + m[0][2] * p[2] + m[0][3],
                                     m[1][0] * p[0] + m[1][1] * p[1] + m[1][2] * p[2] + m[1][3],
                                     m[2][0] * p[0] + m[2][1] * p[1] + m[2][2] * p[2] + m[2][3]);
                        // The player's skin is model space; the model faces runtime +Z (drawn at yaw + pi).
                        const float yaw = player.yaw() + 3.14159265f, cy = std::cos(yaw), sy = std::sin(yaw);
                        const Vec3 centre = player.position() + Vec3(cy * q.x + sy * q.z, q.y, -sy * q.x + cy * q.z);
                        b.system.overlapSphere(centre, breakable_source::kRollRadius, breakable_source::atkObjPc(304),
                                               BreakSource::PlayerRoll);
                    }
                    break;
                }
            }
        }
        // Contact (props with ObjectParam isBreakByPlayerCollide): one query per frame. Every frame the
        // capsule touches a prop costs it one point of its runtime hp counter (BreakableSystem).
        b.system.playerContact(player.position(), player.settings().radius, player.settings().height);
    }
    BreakEvent events[BreakableSystem::kEventCapacity];
    const uint32_t n = b.system.takeEvents(events, BreakableSystem::kEventCapacity);
    for (uint32_t k = 0; k < n; ++k) {
        const BreakEvent& e = events[k];
        if (e.index >= b.table.record_count) continue;
        // What the blade strikes wears it, an object like anybody (durability.h).
        if (e.source == BreakSource::PlayerMelee && !map_.actors.attack.kick)
            map_.actors.wear_changed |= uint8_t(persistent_.progression.wearWeapon(map_.actors.attack.weapon, false));
        const auto& rec = b.table.records[e.index];
        const bool scripted = e.index >= b.scripted_first;
        // The mesh goes at the next frame boundary (flushBreakableHides): the GPU may still read the
        // blob for the frame in flight. Collision goes now.
        if (!(b.hide[e.index >> 3] & (1u << (e.index & 7)))) {
            b.hide[e.index >> 3] = uint8_t(b.hide[e.index >> 3] | (1u << (e.index & 7)));
            ++b.hide_count;
        }
        if (rec.coll_part != dsf::kNoCollPart && !scripted && !map_.world.removePart(rec.coll_part))
            logf("breakable index=%lu part=%lu collision not removed", (unsigned long)e.index, (unsigned long)rec.coll_part);
        ++b.broken;
        if (!scripted) persistent_.progression.markPlayerStateChanged();  // the system set the bit in the save's bitset
        const Vec3 position = vec3(rec.position);
        // TAE sound type 3 (object), from the map's sounds.dsb. A sound that does not start is noted once
        // per map, with the reason: no backend (sound off or no DSP), not in the bank, out of range, no voice.
        if (rec.sound_event && !map_.audio.play(3, rec.sound_event, dsf::kSoundAnyMaterial, position) && !b.sound_logged) {
            b.sound_logged = true;
            static const char* const kWhy[] = {"no backend", "not in sounds.dsb", "out of range", "no voice", "backend failed", "started", "waiting"};
            const unsigned why = unsigned(map_.audio.lastPlay().result);
            logf("breakable sound event=%lu not played (%s); further misses not logged", (unsigned long)rec.sound_event,
                 why < sizeof(kWhy) / sizeof(kWhy[0]) ? kWhy[why] : "unknown");
        }
        int pile = -1;
        bool resident = false;
        if (b.debris && rec.debris_model != dsf::kNoDebrisModel && rec.debris_model < b.table.model_count) {
            resident = b.cache.canSpawn(rec.debris_model);
            if (resident) {
                const auto& model = b.table.models[rec.debris_model];
                pile = b.piles.spawn(e.index, rec.debris_model, b.table.pieces + model.first_piece, model.piece_count,
                                     position, rec.rotation, e.direction);
                if (pile >= 0) b.pile_record[pile] = e.index;
            }
        }
        for (unsigned t = 0; t < breakable_treasure::kHiddenCount; ++t)
            if (b.treasure_record[t] == int32_t(e.index))
                logf("hidden treasure enabled corpse=%ld lot=%lu breakable=%ld",
                     (long)breakable_treasure::kHidden[t].corpse,
                     (unsigned long)breakable_treasure::kItems[breakable_treasure::kHidden[t].first_item].lot,
                     (long)rec.entity_id);
        logf("breakable map=%s index=%u entity=%d model=o%04u source=%s atk_obj=%u pile=%d debris_resident=%u", cfg.map,
             unsigned(e.index), int(rec.entity_id), unsigned(rec.model), sourceName(e.source), unsigned(e.atk_obj), pile,
             unsigned(resident));
    }
    if (b.debris) {
        b.piles.update(map_.col_query, dt);
        // A pile that has come to rest and is farther from the player than the cache's load radius is
        // retired: its slot frees up and its model is no longer pinned, so the cache may evict it for the
        // debris of props near the player (two m10_01 models alone pin 234 of the 256 KiB).
        const Vec3 at = player.position();
        for (uint32_t p = 0; p < DebrisPool::kPiles; ++p) {
            if (!b.piles.sleeping(int(p))) continue;
            const Vec3 d = vec3(b.table.records[b.pile_record[p]].position) - at;
            if (dot(d, d) <= DebrisCache::kRadius * DebrisCache::kRadius) continue;
            logf("debris pile released pile=%lu model=%u breakable=%lu", (unsigned long)p, unsigned(b.piles.model(int(p))),
                 (unsigned long)b.pile_record[p]);
            b.piles.release(int(p));
        }
        b.cache.update(at, b.system, b.piles, &renderer, dt);
    }
}

void GameRuntime::flushBreakableHides() {
    auto& b = map_.breakables;
    if (!b.on || !b.hide_count) return;
    for (uint32_t i = 0; i < b.table.record_count && b.hide_count; ++i) {
        if (!(b.hide[i >> 3] & (1u << (i & 7)))) continue;
        b.hide[i >> 3] = uint8_t(b.hide[i >> 3] & ~(1u << (i & 7)));
        --b.hide_count;
        const auto& rec = b.table.records[i];
        map_.scene.hideBreakable(i, rec.first_run, rec.run_count);
    }
}

void GameRuntime::drawBreakables(const Frame& frame_state) {
    auto& b = map_.breakables;
    if (!b.on || !b.debris) return;
    const float(*env_sh)[4] = map_.scene.data().envs[frame_state.env].sh;
    for (uint32_t p = 0; p < DebrisPool::kPiles; ++p) {
        if (!b.piles.active(int(p))) continue;
        const CharacterGpu* gpu = b.cache.resident(b.piles.model(int(p)));
        if (!gpu || !gpu->data) continue;
        // The characters' distance cull (CharacterWorld::updateVisibility): the model's bounding radius
        // beyond the view's draw distance, which ends at the fog.
        const Vec3 at = vec3(b.table.records[b.pile_record[p]].position);
        if (length(at - frame_state.vp.eye) - gpu->data->info->radius >= frame_state.vp.draw_distance) continue;
        const uint32_t bones = gpu->data->bone_count;
        if (bones > b.skin_bones) {
            if (!b.skin_logged) logf("debris draw skipped: model=%u bones=%lu > %lu", unsigned(b.piles.model(int(p))),
                                     (unsigned long)bones, (unsigned long)b.skin_bones);
            b.skin_logged = true;
            continue;
        }
        Mat34* skin = b.skin + size_t(p) * b.skin_bones;  // a slice per pile: no draw reuses another's matrices
        b.piles.skin(int(p), skin, bones);                // world space: the identity places it
        // Same lighting as the world characters (renderEye's charSh): the zone's light at chest height.
        const float(*sh)[4] = env_sh;
        lighting::CharacterLight light;
        if (map_.lighting_on && map_.lighting.characterLight(at + Vec3(0, 0.9f, 0), env_sh, &light)) {
            renderer.setCharacterKeyLight(light.key_dir, light.key_color);
            sh = light.sh;
        } else {
            renderer.clearCharacterKeyLight();
        }
        Mat34 world{};
        world.m[0][0] = world.m[1][1] = world.m[2][2] = 1;
        if (frame_state.active_camera)
            renderer.drawCharacter(*gpu, skin, world, frame_state.eye, frame_state.camera_view, sh, 0, &rstats);
        else
            renderer.drawCharacter(*gpu, skin, world, frame_state.eye, frame_state.view_yaw, frame_state.view_pitch, sh, 0,
                                   &rstats);
    }
}

bool GameRuntime::hiddenTreasureEnabled(unsigned row) const {
    const auto& b = map_.breakables;
    return b.on && row < breakable_treasure::kHiddenCount && b.treasure_record[row] >= 0 &&
           b.system.broken(uint32_t(b.treasure_record[row]));
}

void GameRuntime::updateHiddenTreasures(Frame& frame_state, bool busy) {
    map_.breakable_treasure_hint = -1;
    if (!map_.breakables.on || busy || player.health() <= 0) return;
    float nearest = 1e9f;
    for (unsigned i = 0; i < breakable_treasure::kHiddenCount; ++i) {
        const auto& h = breakable_treasure::kHidden[i];
        if (!hiddenTreasureEnabled(i) || persistent_.progression.flag(breakable_treasure::kItems[h.first_item].flag)) continue;
        const Vec3 point = vec3(h.point);
        const float distance = length(point - player.position());
        if (distance < nearest && canInteractAt(player, gameplayCollision(), point)) {
            nearest = distance;
            map_.breakable_treasure_hint = int(i);
        }
    }
    if (!(frame_state.down & KEY_A) || map_.breakable_treasure_hint < 0 || map_.actors.door_hint >= 0 ||
        map_.actors.bonfire_hint >= 0 || map_.burg_treasure_hint >= 0)
        return;
    const auto& h = breakable_treasure::kHidden[map_.breakable_treasure_hint];
    const auto result = breakable_treasure::collectHidden(unsigned(map_.breakable_treasure_hint), persistent_.progression);
    for (unsigned k = 0; k < h.item_count; ++k) {
        const auto& item = breakable_treasure::kItems[h.first_item + k];
        if (result == ProgressionState::LotResult::Awarded && ui_ready) {
            const ds::ui::ItemSpace spaces[] = {ds::ui::ItemSpace::Weapon, ds::ui::ItemSpace::Armor, ds::ui::ItemSpace::Ring,
                                                ds::ui::ItemSpace::Goods};
            ui.postItemNotice({spaces[item.category], item.item}, item.count, 3);
        }
        logf("hidden treasure part=%s corpse=%ld lot=%lu flag=%lu item=%lu count=%lu result=%u", h.part, (long)h.corpse,
             (unsigned long)item.lot, (unsigned long)item.flag, (unsigned long)item.item, (unsigned long)item.count,
             unsigned(result));
    }
    frame_state.down &= ~KEY_A;
    saveProgression(false);
}
}  // namespace ds::runtime
