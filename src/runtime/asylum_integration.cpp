#include "actor_integration.h"
#include "app/app_platform.h"
#include "gameplay/props/breakable_source_tables.h"
namespace ds::runtime {
using namespace ds::app;

bool publishOscarDialogue(ds::ui::DualScreenUI& ui, const OscarController& controller,
                          const OscarDialogueBank& bank) {
    if (!ui.initialized()) return false;
    if (!controller.dialogueActive()) {
        ui.clearDialogue();
        return true;
    }
    ds::ui::DialogueSnapshot snapshot{};
    snapshot.active = true;
    snapshot.cancelable = true;
    std::snprintf(snapshot.speaker, sizeof(snapshot.speaker), "%s", "Oscar");
    if (controller.awaitingChoice()) {
        const OscarDialogueLine* prompt = bank.line(20, 0);
        if (!prompt) return false;
        const size_t prompt_len = std::strlen(prompt->text);
        if (prompt_len >= sizeof(snapshot.text)) return false;
        std::memcpy(snapshot.text, prompt->text, prompt_len + 1);
        snapshot.choice_count = 2;
        std::snprintf(snapshot.choices[0], sizeof(snapshot.choices[0]), "%s", "Accept");
        std::snprintf(snapshot.choices[1], sizeof(snapshot.choices[1]), "%s", "Refuse");
    } else {
        const OscarDialogueLine* line = bank.line(controller.talkState(), controller.lineIndex());
        if (!line) return false;
        const size_t line_len = std::strlen(line->text);
        if (line_len >= sizeof(snapshot.text)) return false;
        std::memcpy(snapshot.text, line->text, line_len + 1);
        snapshot.choice_count = 0;
    }
    ui.setDialogue(snapshot);
    return true;
}

bool nearAsylumBonfire(uint32_t entity,Vec3 player) {
    // Same source talk-character positions/radius as the established rest prompt.
    Vec3 p;
    if(entity==1811960)p=Vec3(3.1f,195.91f,-7.44f);
    else if(entity==1811961)p=Vec3(33.34f,193.15f,26.47f);
    else return false;
    const float dx=player.x-p.x,dz=player.z-p.z;
    return dx*dx+dz*dz<=1.5f*1.5f && std::fabs(player.y-p.y)<=1.75f;
}

const char* gameplayContextPrompt(const Actors& actors, const CharacterController& player,
                                 const ProgressionState& progression, bool oscar_choice_pending,
                                 const Vec3& starting_treasure_pos) {
    // Keep the displayed prompt in the same priority order as the A-button handlers below:
    // ladder, door, then treasure. Otherwise a nearby key can be advertised while A is consumed
    // by a closer door or ladder interaction.
    if(actors.taurus_fog_hint)return "A: Enter the fog";
    if (actors.ladder_hint >= 0) return "A: Climb ladder";
    if (actors.door_hint >= 0) {
        const char* name = actors.world.name(actors.doors.handle(actors.door_hint));
        const uint32_t entity = asylumDoorEntity(name);
        if (entity && !canOpenDoor(entity, progression)) {
            if (entity == 1811103) return "Locked: Dungeon Cell Key required";
            if (entity == 1811106) return "Locked: F2 East Key required";
            if (entity == 1811110) return "Locked: Big Pilgrim's Key required";
            return "Locked";
        }
        return "A: Open door";
    }
    if (actors.asylum_route_hint == 1) return "A: Pass through light wall";
    if (actors.asylum_route_hint == 2) return "A: Enter the fog";
    if (actors.oscar_hint >= 0 && progression.flag(1073)) return "A: Search Oscar's corpse";
    if (actors.oscar_hint >= 0)
        return oscar_choice_pending ? "A: Accept Oscar's offer  B: Refuse" : "A: Speak with Oscar";
    if (actors.bonfire_hint >= 0) return "A: Rest at Bonfire";
    const float tx = player.position().x - starting_treasure_pos.x;
    const float tz = player.position().z - starting_treasure_pos.z;
    const bool key_near = !progression.flag(kAsylumCompletionFlag) &&
                          tx * tx + tz * tz <= 1.15f * 1.15f &&
                          std::fabs(player.position().y - starting_treasure_pos.y) <= 1.0f;
    if (key_near && !progression.flag(kStartingTreasureFlag)) return "A: Take Dungeon Cell Key";
    if (actors.map_treasure_hint >= 0) return "A: Pick up item";
    if (actors.enemy_loot_hint >= 0) return "A: Pillage corpse";
    return "";
}

bool segmentHitsExpandedAabb(const Vec3& a, const Vec3& b, const float* mn, const float* mx, float radius) {
    float lo = 0.0f, hi = 1.0f;
    const float start[3] = {a.x, a.y, a.z};
    const float delta[3] = {b.x - a.x, b.y - a.y, b.z - a.z};
    for (int axis = 0; axis < 3; ++axis) {
        const float minv = mn[axis] - radius, maxv = mx[axis] + radius;
        if (std::fabs(delta[axis]) < 1e-6f) {
            if (start[axis] < minv || start[axis] > maxv) return false;
            continue;
        }
        float t0 = (minv - start[axis]) / delta[axis];
        float t1 = (maxv - start[axis]) / delta[axis];
        if (t0 > t1) { const float t = t0; t0 = t1; t1 = t; }
        lo = std::fmax(lo, t0);
        hi = std::fmin(hi, t1);
        if (lo > hi) return false;
    }
    return true;
}

bool asylumScenePartHidden(const dsf::Part& part, const ProgressionState& progression) {
    return ds::visuals::asylumStaticObjectHidden(part.entity_id,
        {progression.flag(11810090),progression.flag(11810201),
         progression.flag(11810220),progression.flag(11810211)});
}

void filterAsylumSceneObjects(const SceneData& scene, const ProgressionState& progression, DrawList* list) {
    if (!list || !list->items) return;
    uint32_t out = 0;
    for (uint32_t i = 0; i < list->count; ++i) {
        const DrawItem item = list->items[i];
        if (item.chunk >= scene.chunk_count) continue;
        const uint32_t part = scene.chunks[item.chunk].part;
        if (part < scene.part_count && asylumScenePartHidden(scene.parts[part], progression)) continue;
        list->items[out++] = item;
    }
    list->count = out;
}

uint32_t asylumDoorEntity(const char* name) {
    if (!name) return 0;
    if (!strcmp(name, "o8540_0000")) return 1811100;
    if (!strcmp(name, "o8540_0001")) return 1811101;
    if (!strcmp(name, "o8540_0002")) return 1811102;
    if (!strcmp(name, "o8540_0003")) return 1811103;
    if (!strcmp(name, "o8540_0004")) return 1811104;
    if (!strcmp(name, "o8540_0005")) return 1811105;
    if (!strcmp(name, "o8540_06")) return 1811106;
    if (!strcmp(name, "o8544_0000")) return 1811110;
    if (!strcmp(name, "o8541_0001")) return 1811111;
    if (!strcmp(name, "o8542_0000")) return 1811115;
    return 0;
}

int asylumDoorIndex(const Actors& actors, uint32_t entity_id) {
    for (uint32_t i = 0; i < actors.doors.count(); ++i) {
        const char* name = actors.world.name(actors.doors.handle(int(i)));
        if (asylumDoorEntity(name) == entity_id) return int(i);
    }
    return -1;
}

bool f2EastRouteSideAction(const Actors& actors, const CollisionWorld& collision,
                           const Vec3& feet, const Vec3& facing, int* door_out, DoorAction* action_out) {
    const int door = asylumDoorIndex(actors, 1811106);
    if (door < 0 || actors.doors.state(door) != DoorState::Closed) return false;
    const int part = actors.doors.collisionPart(door);
    const CollisionData* cd = collision.data();
    if (!cd || part < 0 || uint32_t(part) >= cd->part_count) return false;
    const CharacterData* model = actors.world.modelData(actors.world.model(actors.doors.handle(door)));
    if (!model || !model->obj_action) return false;
    const dsf::CharObjAction& source = *model->obj_action;
    DoorAction action;
    if (!actors.doors.action(door, &action)) return false;
    const auto& box = cd->parts[part];
    if (!routeSideDoorAction(action, box.aabb_min, box.aabb_max,
                             source.valid_distance, source.player_angle_deg, feet, facing, &action)) return false;
    *door_out = door;
    *action_out = action;
    return true;
}

bool insideAsylumRollingRegion(const Vec3& p) {
    // MSB region 1812120: runtime center (-8.0, 203.22, -7.17), box 5 x 2 x 2 m.
    return std::fabs(p.x + 8.0f) <= 2.5f && std::fabs(p.y - 203.22f) <= 1.0f &&
           std::fabs(p.z + 7.17f) <= 1.0f;
}

void updateAsylumRollingBall(Actors* A, ProgressionState* progression, CharacterController* player,
                             CollisionWorld* collision, int wall_part, float dt, bool enabled) {
    if (!A || !progression || !player || !enabled || progression->flag(11810000) ||
        progression->flag(11810211)) return;
    if (!A->asylum_boulder_started && insideAsylumRollingRegion(player->position())) {
        if (!A->asylum_boulder_moving || A->asylum_boulder_root_bone < 0 || A->asylum_boulder_duration <= 0.0f) {
            logf("rolling-boulder event 11810211 blocked: source model o8530/clip 0 unavailable");
            return;
        }
        AnimPlayParams p;
        p.loop = AnimLoop::Once;
        p.speed = 1.0f;
        if (!A->anim.play(A->world.animation(A->asylum_boulder_moving), 0, p)) {
            logf("rolling-boulder event 11810211 failed to start source clip 0");
            return;
        }
        A->asylum_boulder_started = true;
        A->asylum_boulder_has_prev = false;
        A->asylum_boulder_hazard_left = 2.5f;
        A->asylum_boulder_hazard_hit = false;
        progression->setFlag(11810212, true); // CreateHazard(obj_flag=11810212, behavior=5110)
        A->world.setVisible(A->asylum_boulder_moving, true);
        logf("EMEVD 11810211: player entered region 1812120; hazard 5110 (radius 0.8, life 2.5 s), "
             "entity 1811215 animation 0 started; exact HKX duration %.3f s", A->asylum_boulder_duration);
    }
    if (!A->asylum_boulder_started) return;

    const AnimHandle ah = A->world.animation(A->asylum_boulder_moving);
    Mat34 bone{};
    if (A->world.boneWorldTransform(A->asylum_boulder_moving, A->asylum_boulder_root_bone, &bone)) {
        const Vec3 center(bone.m[0][3], bone.m[1][3], bone.m[2][3]);
        if (A->asylum_boulder_has_prev && !progression->flag(11810201) && wall_part >= 0 && collision &&
            uint32_t(wall_part) < collision->partCount()) {
            const CollisionData* cd = collision->data();
            if (cd && cd->parts && uint32_t(wall_part) < cd->part_count) {
                const dsf::CollPart& wall = cd->parts[wall_part];
                if (segmentHitsExpandedAabb(A->asylum_boulder_prev, center, wall.aabb_min, wall.aabb_max, 0.8f)) {
                    const bool collision_disabled = !collision->partEnabled(uint32_t(wall_part)) ||
                                                    collision->setPartEnabled(uint32_t(wall_part), false);
                    if (collision_disabled) {
                        progression->setFlag(11810201, true); // event 11810200 slot 1
                        logf("rolling boulder ObjectDestroyed: entity 1811215 track crossed collision o8521_0000 "
                             "at %.2f %.2f %.2f; wall entity 1811210 disabled; slot flag 11810201 set",
                             center.x, center.y, center.z);
                    }
                }
            }
        }
        // Hazard 5110 (AtkParam_Npc 5110, atkObj 100) breaks props along the ball's path during its 2.5 s
        // hazard life, the same radius 0.8 m as the player hit below.
        if (A->breakables && A->asylum_boulder_hazard_left > 0.0f) {
            const Vec3 from = A->asylum_boulder_has_prev ? A->asylum_boulder_prev : center;
            A->breakables->sweepCapsule(from, from, center, center, 0.8f, gameplay::breakable_source::atkObjNpc(5110),
                                        BreakSource::Hazard);
        }
        A->asylum_boulder_prev = center;
        A->asylum_boulder_has_prev = true;
        if (A->asylum_boulder_hazard_left > 0.0f && !A->asylum_boulder_hazard_hit) {
            const Vec3 feet = player->position();
            const float target_y = std::fmax(feet.y, std::fmin(center.y, feet.y + 1.7f));
            const float dx = center.x - feet.x, dy = center.y - target_y, dz = center.z - feet.z;
            if (dx * dx + dy * dy + dz * dz <= 0.8f * 0.8f) {
                HitInfo hit=sourceNpcHit(5110,center,kNpcPhysicalScale,&player->combatSettings());
                hit.unblockable = true; // BehaviorParam[5110] / AtkParam_Npc[5110].disableGuard.
                const float before = player->health();
                const HitResult result = player->hit(hit);
                const float applied = std::fmax(0.0f, before - player->health());
                A->asylum_boulder_hazard_hit = true;
                A->last_hit = A->last_hit_shown = int(result);
                if (result == HitResult::Ignored) A->dodged++;
                else if (result == HitResult::Blocked) A->blocked++;
                else A->hits_taken++;
                logf("rolling boulder hazard 5110: entity 1811215 result=%s atkPhys=200 scale=%.3f "
                     "damage=%.1f applied=%.1f player_hp=%.1f",
                     hitResultName(result), A->asylum_boss_damage_scale, hit.damage, applied, player->health());
            }
        }
    }
    A->asylum_boulder_hazard_left = std::fmax(0.0f, A->asylum_boulder_hazard_left - dt);
    if (A->asylum_boulder_hazard_left <= 0.0f) progression->setFlag(11810212, false);

    if (!A->anim.finished(ah)) return;
    if (!progression->flag(11810201)) {
        logf("rolling-boulder animation ended without a source wall collision; wall remains blocked pending "
             "verified ObjectDestroyed contact");
    }
    A->world.setVisible(A->asylum_boulder_moving, false);
    if (A->asylum_boulder_parked) {
        AnimPlayParams parked;
        parked.loop = AnimLoop::Once;
        parked.speed = 0.0f;
        parked.start_time = A->asylum_boulder_duration;
        const AnimHandle final_anim = A->world.animation(A->asylum_boulder_parked);
        if (A->anim.play(final_anim, 0, parked)) A->world.setVisible(A->asylum_boulder_parked, true);
        else logf("rolling-boulder completion: parked entity 1811216 could not seek to source clip end");
    }
    A->asylum_boulder_started = false;
    A->asylum_boulder_complete = true;
    progression->setFlag(11810212, false);
    progression->setFlag(11810211, true); // EMEVD's own event flag after the final object animation.
    logf("EMEVD 11810211 complete: entity 1811215 hidden, entity 1811216 at clip-0 end, entity 1811217 enabled; "
         "flag 11810211 set");
}

} // namespace ds::runtime
