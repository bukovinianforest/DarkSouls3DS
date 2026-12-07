// Host tests of DoorSystem: doors bound to their collision part by name, found in reach and ahead,
// opened by playing clip 0 once, collision switched off part-way through the clip.
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "anim_test_util.h"
#include "collision_test_util.h"
#include "engine/scene/door_system.h"
#include "gameplay/progression/asylum_door_action.h"

using namespace ds;

namespace {

int g_checks = 0, g_failures = 0;
#define DCHECK(cond)                                                                 \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

CharHandle place(CharacterWorld& w, int model, Vec3 p, const char* name) {
    CharTransform t;
    t.position = p;
    CharHandle h = w.create(model, t);
    w.setName(h, name);
    return h;
}

bool blockedAt(const CollisionWorld& world, float z) {
    RayHit rh;
    return world.raycast(Vec3(2, 1, z), Vec3(1, 0, 0), 10, &rh) && rh.part == 1;
}

void test_doors() {
    coltest::TestWorld w;
    w.quad(Vec3(-10, 0, -10), Vec3(-10, 0, 10), Vec3(30, 0, 10), Vec3(30, 0, -10), 0);  // floor
    w.box(Vec3(4.9f, 0, 2), Vec3(5.1f, 2.2f, 4), 1);                                    // door_a
    w.box(Vec3(19.9f, 0, 2), Vec3(20.1f, 2.2f, 4), 2);                                  // door_b
    w.part_flags = {0, dsf::kCollPartObject | dsf::kCollPartDoor, dsf::kCollPartObject | dsf::kCollPartDoor};
    w.finish(4.0f);
    snprintf(w.parts[1].name, sizeof(w.parts[1].name), "door_a");
    snprintf(w.parts[2].name, sizeof(w.parts[2].name), "door_b");
    CollisionWorld world;
    DCHECK(world.init(&w.data));

    animtest::SyntheticCharacter ch;  // clip 0: 1.0 s
    AnimationSystem anim;
    CharacterWorld cw;
    DCHECK(anim.init() && cw.init(&anim, 8, 2));
    int model = cw.addModel(&ch.data, "door");
    CharHandle a = place(cw, model, Vec3(5, 0, 3), "door_a");
    CharHandle b = place(cw, model, Vec3(20, 0, 3), "door_b");
    CharHandle c = place(cw, model, Vec3(0, 0, -5), "gate");  // no collision part of that name

    DoorSystem doors;
    DCHECK(!doors.init(nullptr, &anim, &world, 4) && !doors.init(&cw, nullptr, &world, 4) && !doors.init(&cw, &anim, &world, 0));
    DCHECK(doors.init(&cw, &anim, &world, 2));
    DCHECK(doors.add(a) == 0 && doors.add(b) == 1 && doors.add(c) == -1 && doors.count() == 2);  // full
    DCHECK(doors.add(CharHandle()) == -1);
    DCHECK(doors.init(&cw, &anim, &world, 4) && doors.count() == 0);
    DCHECK(doors.add(a) == 0 && doors.add(b) == 1 && doors.add(c) == 2);
    DCHECK(doors.collisionPart(0) == 1 && doors.collisionPart(1) == 2 && doors.collisionPart(2) == -1 &&
           doors.collisionPart(7) == -1 && doors.handle(1) == b);

    // closed: clip 0 held at its first frame
    anim.update(0.5f);
    DCHECK(doors.state(0) == DoorState::Closed && anim.clip(cw.animation(a)) == 0 && anim.time(cw.animation(a)) == 0.0f);
    DCHECK(blockedAt(world, 3));

    // in reach and ahead: the box face is 1.1 m away along +x; facing away, too far or another floor: none
    const Vec3 px(1, 0, 0), nx(-1, 0, 0), nz(0, 0, -1);
    DCHECK(doors.findInteractable(Vec3(3.8f, 0, 3), px) == 0);
    DCHECK(doors.findInteractable(Vec3(3.8f, 0, 1.5f), px) == 0);    // off to the side, still within 60 degrees
    DCHECK(doors.findInteractable(Vec3(3.8f, 0, 3), nx) == -1);
    DCHECK(doors.findInteractable(Vec3(3.8f, 0, 3), nz) == -1);
    DCHECK(doors.findInteractable(Vec3(2.0f, 0, 3), px) == -1);
    DCHECK(doors.findInteractable(Vec3(3.8f, 5, 3), px) == -1);
    DCHECK(doors.findInteractable(Vec3(6.0f, 0, 3), nx) == 0);       // from the other side
    DCHECK(doors.findInteractable(Vec3(0, 0, -3.8f), nz) == 2);      // 1 m box around the instance without collision

    // opening: collision stays until 35 % of the clip, the clip plays once, then Open
    DCHECK(doors.open(0) && doors.state(0) == DoorState::Opening && !doors.open(0));
    anim.update(0.2f);
    doors.update();
    DCHECK(world.partEnabled(1) && blockedAt(world, 3) && doors.state(0) == DoorState::Opening);
    anim.update(0.2f);
    doors.update();
    DCHECK(!world.partEnabled(1) && !blockedAt(world, 3) && doors.state(0) == DoorState::Opening);
    anim.update(0.7f);
    doors.update();
    DCHECK(doors.state(0) == DoorState::Open && anim.finished(cw.animation(a)) && !doors.open(0));
    DCHECK(doors.findInteractable(Vec3(3.8f, 0, 3), px) == -1);

    // openAll: the rest at once, at the clip's last frame
    DCHECK(doors.openAll() == 2 && doors.state(1) == DoorState::Open && doors.state(2) == DoorState::Open);
    DCHECK(!world.partEnabled(2) && world.partEnabled(0) && doors.openAll() == 0);
    DCHECK(std::fabs(anim.time(cw.animation(b)) - ch.anims[0].duration) < 1e-6f);

    // A source event can use another original animation. Returning to an ordinary
    // action must restore clip0's duration and existing 35% collision boundary.
    DCHECK(doors.close(0));DCHECK(doors.openSource(0,200));
    anim.update(.45f);doors.update();DCHECK(world.partEnabled(1));
    anim.update(.1f);doors.update();DCHECK(!world.partEnabled(1));
    DCHECK(doors.close(0));DCHECK(doors.open(0));
    anim.update(.2f);doors.update();DCHECK(world.partEnabled(1));
    anim.update(.2f);doors.update();DCHECK(!world.partEnabled(1));

    // without collision: doors animate, the box comes from the instance position
    DoorSystem loose;
    DCHECK(loose.init(&cw, &anim, nullptr, 1) && loose.add(a) == 0 && loose.collisionPart(0) == -1);
    loose.shutdown();
    doors.shutdown();
    DCHECK(doors.count() == 0 && doors.state(0) == DoorState::Closed && !doors.open(0));
    world.shutdown();  // restores the switched-off parts
    printf("doors: bound by name, reach/facing, collision off at 35 %% of the clip, open once, openAll\n");
}

// Object actions (OACT, from ObjActParam): the stand point clears the panel, only the push side and a
// facing along the swing open the door, and action() reports it in world space.
void test_door_actions() {
    coltest::TestWorld w;
    w.quad(Vec3(-10, 0, -10), Vec3(-10, 0, 20), Vec3(30, 0, 20), Vec3(30, 0, -10), 0);  // floor
    w.box(Vec3(9.9f, 0, 6), Vec3(10.1f, 2.2f, 8), 1);                                   // the panel
    w.part_flags = {0, dsf::kCollPartObject | dsf::kCollPartDoor};
    w.finish(4.0f);
    snprintf(w.parts[1].name, sizeof(w.parts[1].name), "door_c");
    CollisionWorld world;
    DCHECK(world.init(&w.data));
    animtest::SyntheticCharacter plain, pushed;
    dsf::CharObjAction act{};
    act.player_anim = 7110;
    act.object_anim = 100;
    act.valid_distance = 0.6f;
    act.player_angle_deg = 60.0f;
    act.object_angle_deg = 60.0f;
    act.dummy_pos[0] = -0.1f;      // on the panel's -x face (the instance stands at the panel's centre)
    act.dummy_forward[0] = 1.0f;   // it swings towards +x
    pushed.data.obj_action = &act;
    AnimationSystem anim;
    CharacterWorld cw;
    DCHECK(anim.init() && cw.init(&anim, 8, 2));
    const int mp = cw.addModel(&plain.data, "plain"), ma = cw.addModel(&pushed.data, "pushed");
    DCHECK(cw.modelData(ma) == &pushed.data && cw.modelData(7) == nullptr);
    CharHandle c = place(cw, ma, Vec3(10, 0, 7), "door_c");
    CharHandle q = place(cw, mp, Vec3(0, 0, -5), "gate");
    DoorSystem doors;
    DCHECK(doors.init(&cw, &anim, &world, 4) && doors.add(c) == 0 && doors.add(q) == 1);
    DoorAction a;
    DCHECK(doors.action(0, &a) && a.player_anim == 7110 && !doors.action(1, &a) && !doors.action(5, &a));
    doors.action(0, &a);
    // dummy on the panel: stand 0.47 m behind it, facing the way the door swings
    DCHECK(std::fabs(a.stand.x - (9.9f - 0.47f)) < 1e-4f && std::fabs(a.stand.z - 7) < 1e-4f && std::fabs(a.facing.x - 1) < 1e-5f);
    const Vec3 px(1, 0, 0), nx(-1, 0, 0), pz(0, 0, 1);
    DCHECK(doors.findInteractable(a.stand, px) == 0);
    DCHECK(doors.findInteractable(Vec3(9.0f, 0, 7.5f), px) == 0);    // 0.66 m from the stand point
    DCHECK(doors.findInteractable(a.stand, nx) == -1);               // facing away
    DCHECK(doors.findInteractable(a.stand, pz) == -1);               // 90 degrees off
    DCHECK(doors.findInteractable(Vec3(10.6f, 0, 7), nx) == -1);     // the side it swings to
    DCHECK(doors.findInteractable(Vec3(8.3f, 0, 7), px) == -1);      // 1.13 m: beyond 0.6 + 0.35
    DCHECK(doors.findInteractable(Vec3(9.4f, 3.5f, 7), px) == -1);   // another floor
    // dummy already 0.8 m before the panel (the double doors): the stand point is the dummy
    act.dummy_pos[0] = -0.9f;
    DoorSystem wide;
    DCHECK(wide.init(&cw, &anim, &world, 1) && wide.add(c) == 0 && wide.action(0, &a));
    DCHECK(std::fabs(a.stand.x - 9.1f) < 1e-4f);
    // turned instance (yaw = pi/2): position and direction follow the instance
    act.dummy_pos[0] = -0.1f;
    CharHandle t = place(cw, ma, Vec3(10, 0, 7), "door_c");
    cw.setYaw(t, 1.5707963f);
    DoorSystem turned;
    DCHECK(turned.init(&cw, &anim, &world, 1) && turned.add(t) == 0 && turned.action(0, &a));
    DCHECK(std::fabs(a.facing.z + 1) < 1e-5f && std::fabs(a.facing.x) < 1e-5f);  // +x turned by +90 degrees about y
    wide.shutdown();
    turned.shutdown();
    doors.shutdown();
    world.shutdown();
    printf("doors: object action stand point (0.47 m clear of the panel, or the dummy), push side, facing, turned instance\n");
}

// The loader's checks on the optional OACT section of a converted door.
void test_oact_loader(const std::string& path) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return;
    std::vector<uint8_t> file;
    fseek(f, 0, SEEK_END);
    file.resize(size_t(ftell(f)));
    fseek(f, 0, SEEK_SET);
    const bool read_ok = fread(file.data(), 1, file.size(), f) == file.size();
    fclose(f);
    DCHECK(read_ok);
    dsf::FileHeader h;
    memcpy(&h, file.data(), sizeof(h));
    uint32_t entry = 0, off = 0;
    for (uint32_t i = 0; i < h.section_count; i++) {
        dsf::SectionEntry e;
        memcpy(&e, &file[sizeof(h) + i * sizeof(e)], sizeof(e));
        if (e.type == dsf::kSecCharObjAction) {
            entry = uint32_t(sizeof(h) + i * sizeof(e));
            off = e.offset;
        }
    }
    DCHECK(off != 0);
    if (!off) return;
    auto parse = [&](auto&& damage) {
        std::vector<uint8_t> b = file;
        damage(&b);
        uint32_t crc = crc32(b.data() + sizeof(h), h.meta_end - uint32_t(sizeof(h)));
        memcpy(b.data() + offsetof(dsf::FileHeader, meta_crc32), &crc, 4);
        CharacterData c;
        LoadError e = parseCharacter(b.data(), uint32_t(b.size()), &c);
        return e == LoadError::None && c.obj_action ? (c.obj_action->player_anim == 7110 ? LoadError::None : LoadError::BadReference) : e;
    };
    DCHECK(parse([](std::vector<uint8_t>*) {}) == LoadError::None);
    DCHECK(parse([&](std::vector<uint8_t>* b) {  // two records
               dsf::SectionEntry e;
               memcpy(&e, &(*b)[entry], sizeof(e));
               e.count = 2;
               memcpy(&(*b)[entry], &e, sizeof(e));
           }) == LoadError::BadSectionTable);
    DCHECK(parse([&](std::vector<uint8_t>* b) {  // NaN dummy
               float nan = NAN;
               memcpy(&(*b)[off + offsetof(dsf::CharObjAction, dummy_pos)], &nan, 4);
           }) == LoadError::BadReference);
    DCHECK(parse([&](std::vector<uint8_t>* b) {  // angle over 180 degrees
               float big = 200.0f;
               memcpy(&(*b)[off + offsetof(dsf::CharObjAction, player_angle_deg)], &big, 4);
           }) == LoadError::BadReference);
    DCHECK(parse([&](std::vector<uint8_t>* b) {  // vertical forward
               float zero[3] = {0, 1, 0};
               memcpy(&(*b)[off + offsetof(dsf::CharObjAction, dummy_forward)], zero, sizeof(zero));
           }) == LoadError::BadReference);
    printf("doors real: OACT loader checks (record count, NaN, angle, vertical forward)\n");
}

// Converted gameplay set (convert_gameplay_assets.sh): the cell doors o8540 of the Undead Asylum bound to
// their collision parts, each with its object action (push 7110); from its stand point, facing the
// way it swings, each door is found (not from the other side), a capsule pushed through the doorway is
// stopped by it and passes once the door has opened. The start cell's door opens from inside.
void test_real_doors(const std::string& map) {
    CollisionData cd;
    CharacterData door;
    if (loadCollision((map + "/collision.dsc").c_str(), &cd) != LoadError::None) {
        printf("doors real: skipped (no gameplay set)\n");
        return;
    }
    if (loadCharacter((map + "/objs/o8540/o8540.dsa").c_str(), &door) != LoadError::None) {
        printf("doors real: skipped (gameplay set without animated doors)\n");
        freeCollision(&cd);
        return;
    }
    CollisionWorld world;
    CollisionQuery query;
    AnimationSystem anim;
    CharacterWorld cw;
    DoorSystem doors;
    DCHECK(world.init(&cd) && query.init(&world) && anim.init() && cw.init(&anim, 16, 2));
    int model = cw.addModel(&door, "o8540");
    DCHECK(doors.init(&cw, &anim, &world, 16));
    for (uint32_t i = 0; i < door.instance_count; i++) {
        const dsf::CharInstance& in = door.instances[i];
        CharTransform t;
        t.position = vec3(in.pos);
        quatFromYaw(in.yaw, t.rotation);
        CharHandle h = cw.create(model, t);
        cw.setName(h, in.name);
        DCHECK(doors.add(h) == int(i) && doors.collisionPart(int(i)) >= 0);
    }
    DCHECK(doors.count() == 7);
    // the start cell (player start -13.75 184.75 44.5): o8540_0003 is pushed from inside, outwards
    DoorAction sa;
    DCHECK(doors.action(3, &sa) && sa.player_anim == 7110 && sa.facing.z < -0.99f && sa.stand.z > 42.5f && sa.stand.z < 43.5f);
    DCHECK(doors.findInteractable(Vec3(-13.9f, 184.75f, 43.2f), Vec3(0, 0, -1)) == 3);
    DCHECK(doors.findInteractable(Vec3(-13.9f, 184.75f, 41.7f), Vec3(0, 0, 1)) != 3);   // from the corridor: no
    int f2_east = -1;
    for (int d = 0; d < int(doors.count()); d++)
        if (!strcmp(cw.name(doors.handle(d)), "o8540_06")) f2_east = d;
    DCHECK(f2_east >= 0);
    if (f2_east >= 0 && doors.collisionPart(f2_east) >= 0) {
        const dsf::CollPart& panel = cd.parts[doors.collisionPart(f2_east)];
        const Vec3 feet(-7.87f, 208.43f, 8.33f); // failed physical interaction after Oscar's gift
        const Vec3 facing(0.209f, 0.0f, 0.978f);
        DoorAction source, route;
        const bool has_action = door.obj_action && doors.action(f2_east, &source);
        DCHECK(has_action);
        if (has_action) {
            DCHECK(doors.findInteractable(feet, facing) != f2_east);
            DCHECK(gameplay::routeSideDoorAction(source, panel.aabb_min, panel.aabb_max,
                                                 door.obj_action->valid_distance, door.obj_action->player_angle_deg,
                                                 feet, facing, &route));
            DCHECK(route.player_anim == 7110 && route.facing.z > 0.99f);
            DCHECK(route.stand.z < panel.aabb_min[2]);
        }
    }
    const float r = 0.32f;
    uint32_t checked = 0;
    for (int d = 0; d < int(doors.count()); d++) {
        const dsf::CollPart& part = cd.parts[doors.collisionPart(d)];
        DCHECK((part.flags & dsf::kCollPartDoor) != 0);
        // the action's facing is the panel's thin axis, the way the door swings
        DoorAction act;
        DCHECK(doors.action(d, &act));
        const Vec3 n = act.facing;
        const int axis = std::fabs(n.x) > std::fabs(n.z) ? 0 : 2;
        DCHECK(std::fabs(axis == 0 ? n.x : n.z) > 0.99f);
        DCHECK(axis == (part.aabb_max[0] - part.aabb_min[0] < part.aabb_max[2] - part.aabb_min[2] ? 0 : 2));
        Vec3 centre((part.aabb_min[0] + part.aabb_max[0]) * 0.5f, part.aabb_min[1], (part.aabb_min[2] + part.aabb_max[2]) * 0.5f);
        float half = (axis == 0 ? part.aabb_max[0] - part.aabb_min[0] : part.aabb_max[2] - part.aabb_min[2]) * 0.5f;
        Vec3 front = act.stand;
        front.y = centre.y;
        DCHECK(dot(front - centre, n) < -(half + 0.32f));                // clear of the panel, on the push side
        DCHECK(doors.findInteractable(front, n) == d);
        DCHECK(doors.findInteractable(front, n * -1.0f) != d);           // facing away
        DCHECK(doors.findInteractable(centre + n * (half + 0.5f), n * -1.0f) != d);  // from the swing side
        CollisionHit hit;
        Vec3 a = front + Vec3(0, r + 0.3f, 0), b = front + Vec3(0, 1.4f, 0), delta = n * (2.0f * half + 1.6f);
        DCHECK(query.sweepCapsule(a, b, r, delta, CollisionFilter(), &hit) && hit.surface.part == doors.collisionPart(d));
        DCHECK(doors.open(d));
        for (int k = 0; k < 75; k++) {  // 2.5 s at 30 Hz
            anim.update(1.0f / 30.0f);
            doors.update();
        }
        DCHECK(doors.state(d) == DoorState::Open && !world.partEnabled(uint32_t(doors.collisionPart(d))));
        bool hit_door = query.sweepCapsule(a, b, r, delta, CollisionFilter(), &hit) && hit.surface.part == doors.collisionPart(d);
        DCHECK(!hit_door);
        checked++;
    }
    printf("doors real: %lu cell doors found from their stand points (push side only), blocking when closed, "
           "passable when open; the start cell's door opens from inside\n", (unsigned long)checked);
    test_oact_loader(map + "/objs/o8540/o8540.dsa");
    doors.shutdown();
    cw.shutdown();
    anim.shutdown();
    query.shutdown();
    world.shutdown();
    freeCharacter(&door);
    freeCollision(&cd);
}

}  // namespace

void runDoorTests(const char* gameplay_map, int* checks, int* failures) {
    test_doors();
    test_door_actions();
    if (gameplay_map) test_real_doors(gameplay_map);
    *checks += g_checks;
    *failures += g_failures;
}
