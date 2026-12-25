// Host tests of large characters: CombatWorld swing channels and body parts, the combat sections of a
// converted model (CMB1, DMY1, ATK1, BDV1), TAE attack windows and the large-body mover, and a
// deterministic Asylum Demon (c2232) encounter on the converted gameplay map:
// spawn, idle, turn, an attack that misses and the same attack that hits in its window, a second
// attack, the player's hit on a body part, death, removal.
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

#include "engine/anim/animation.h"
#include "engine/anim/character.h"
#include "engine/assets/scene_file.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "engine/combat/boss_actor.h"
#include "engine/combat/character_volumes.h"
#include "engine/combat/combat_world.h"
#include "engine/scene/character_world.h"
#include "gameplay/boss/asylum_demon_runtime.h"
#include "gameplay/core/world_collision.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/ai/common_goal_policy.h"

using namespace ds;

namespace {

int g_checks = 0, g_failures = 0;
#define BCHECK(cond)                                                                 \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

// --- CombatWorld: channels, body parts, sub-steps -------------------------------------------------

void test_swing_channels() {
    CombatWorld cw;
    BCHECK(cw.init(8, 16));
    const int boss = cw.add(CombatantDesc{2.5f, 7.5f, 1}, Vec3(0, 0, 0));
    const int player = cw.add(CombatantDesc{0.32f, 1.65f, 0}, Vec3(0, 0, 4));
    BCHECK(cw.beginSwing(boss, -1) == -1 && cw.beginSwing(boss, CombatWorld::kSwingChannels) == -1);
    const int hammer = cw.beginSwing(boss, 0), wave = cw.beginSwing(boss, 1);
    BCHECK(hammer >= 0 && wave >= 0 && hammer != wave && cw.swingActive(hammer) && cw.swingActive(wave));
    const Vec3 a(-1, 1, 4), b(1, 1, 4);
    BCHECK(cw.sweep(hammer, a, b, a, b, 0.5f) == 1);  // two attacks, one hit each
    BCHECK(cw.sweep(wave, a, b, a, b, 3.0f) == 1);
    BCHECK(cw.sweep(hammer, a, b, a, b, 0.5f) == 0 && cw.sweep(wave, a, b, a, b, 3.0f) == 0);  // once per swing
    HitEvent e[4];
    BCHECK(cw.takeHits(e, 4) == 2 && e[0].swing == hammer && e[1].swing == wave && e[0].part == -1);
    // beginSwing(attacker) is channel 0: it replaces the hammer swing, not the other channel's
    const int again = cw.beginSwing(boss);
    BCHECK(!cw.swingActive(hammer) && cw.swingActive(wave) && cw.swingActive(again) && ((again >> 6) & 3) == 0);
    cw.endSwing(wave);
    BCHECK(!cw.swingActive(wave) && cw.swingActive(again));
    cw.remove(player);
    BCHECK(cw.sweep(again, a, b, a, b, 0.5f) == 0);
}

void test_body_parts_and_substeps() {
    CombatWorld cw;
    BCHECK(cw.init(8, 16));
    const int player = cw.add(CombatantDesc{0.32f, 1.65f, 0}, Vec3(0, 0, 0));
    const int boss = cw.add(CombatantDesc{2.5f, 7.5f, 1}, Vec3(0, 0, 10));
    // two legs and a body high above: a blade between the legs at knee height hits nothing
    BodyPart parts[3] = {{Vec3(-1.5f, 0.3f, 10), Vec3(-1.5f, 2.0f, 10), 0.4f},
                         {Vec3(1.5f, 0.3f, 10), Vec3(1.5f, 2.0f, 10), 0.4f},
                         {Vec3(0, 3.5f, 10), Vec3(0, 4.5f, 10), 1.5f}};
    BodyPart bad = {Vec3(NAN, 0, 0), Vec3(0, 0, 0), 0.5f};
    BCHECK(!cw.setBodyParts(boss, &bad, 1) && !cw.setBodyParts(99, parts, 3) && cw.bodyPartCount(boss) == 0);
    BCHECK(cw.setBodyParts(boss, parts, 3) && cw.bodyPartCount(boss) == 3);
    int s = cw.beginSwing(player);
    BCHECK(cw.sweep(s, Vec3(-0.3f, 1.0f, 9.0f), Vec3(-0.3f, 1.0f, 11.0f), Vec3(0.3f, 1.0f, 9.0f), Vec3(0.3f, 1.0f, 11.0f),
                    0.12f) == 0);  // the upright capsule (r 2.5) would have been hit
    // across the right leg: the part is reported
    BCHECK(cw.sweep(s, Vec3(0.5f, 1.0f, 9.0f), Vec3(0.5f, 1.0f, 11.0f), Vec3(2.5f, 1.0f, 9.0f), Vec3(2.5f, 1.0f, 11.0f),
                    0.12f) == 1);
    HitEvent e[4];
    BCHECK(cw.takeHits(e, 4) == 1 && e[0].target == boss && e[0].part == 1 && std::fabs(e[0].point.x - 1.5f) < 0.6f);
    // cleared: back to the upright capsule
    BCHECK(cw.setBodyParts(boss, nullptr, 0) && cw.bodyPartCount(boss) == 0);
    s = cw.beginSwing(player);
    BCHECK(cw.sweep(s, Vec3(-0.3f, 1.0f, 9.0f), Vec3(-0.3f, 1.0f, 11.0f), Vec3(0.3f, 1.0f, 9.0f), Vec3(0.3f, 1.0f, 11.0f),
                    0.12f) == 1);
    BCHECK(cw.takeHits(e, 4) == 1 && e[0].part == -1);
    // a small sphere moving 6 m in one frame across a thin target: 4 poses miss it, 32 catch it
    const int thin = cw.add(CombatantDesc{0.2f, 1.7f, 1}, Vec3(0.75f, 0, -5));
    s = cw.beginSwing(player);
    BCHECK(cw.sweep(s, Vec3(-3, 1, -5), Vec3(-3, 1, -5), Vec3(3, 1, -5), Vec3(3, 1, -5), 0.2f) == 0);
    s = cw.beginSwing(player);
    BCHECK(cw.sweep(s, Vec3(-3, 1, -5), Vec3(-3, 1, -5), Vec3(3, 1, -5), Vec3(3, 1, -5), 0.2f, 32) == 1);
    BCHECK(cw.takeHits(e, 4) == 1 && e[0].target == thin);
}

// --- the converted boss ---------------------------------------------------------------------------

bool readFile(const std::string& path, std::vector<uint8_t>* out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    out->resize(size_t(ftell(f)));
    fseek(f, 0, SEEK_SET);
    const bool ok = fread(out->data(), 1, out->size(), f) == out->size();
    fclose(f);
    return ok;
}

uint32_t sectionOffset(const std::vector<uint8_t>& file, uint32_t type, uint32_t* count = nullptr) {
    dsf::FileHeader h;
    memcpy(&h, file.data(), sizeof(h));
    for (uint32_t i = 0; i < h.section_count; i++) {
        dsf::SectionEntry s;
        memcpy(&s, &file[sizeof(h) + i * sizeof(s)], sizeof(s));
        if (s.type == type) {
            if (count) *count = s.count;
            return s.offset;
        }
    }
    return 0;
}

LoadError parseMutated(const std::vector<uint8_t>& file, uint32_t offset, const void* bytes, size_t n) {
    std::vector<uint8_t> bad = file;
    memcpy(&bad[offset], bytes, n);
    dsf::FileHeader h;
    memcpy(&h, bad.data(), sizeof(h));
    const uint32_t crc = crc32(bad.data() + sizeof(h), h.meta_end - uint32_t(sizeof(h)));
    memcpy(bad.data() + offsetof(dsf::FileHeader, meta_crc32), &crc, 4);
    CharacterData x;
    return parseCharacter(bad.data(), uint32_t(bad.size()), &x);
}

int boneNamed(const CharacterData& c, const char* name) {
    for (uint32_t i = 0; i < c.bone_count; i++)
        if (!strcmp(c.bones[i].name, name)) return int(i);
    return -1;
}

void test_boss_sections(const std::vector<uint8_t>& file, const CharacterData& c) {
    BCHECK(c.combat && c.combat->npc_param_id == 223200 && c.combat->hp == 813 && c.combat->body_radius == 2.5f &&
           c.combat->body_height == 7.5f && c.combat->team_type == 1 && c.combat->turn_speed_deg == 90.0f);
    BCHECK(c.dummy_count == 9 && c.attack_count == 27 && c.body_volume_count == 39);
    for (uint32_t i = 0; i < c.batch_count; i++) BCHECK(c.batches[i].palette_count <= dsf::kMaxPalette);
    const dsf::CharAttack* a = findAttack(c, 100);
    BCHECK(a && a->ref_id == 223200 && a->hit_count == 2 && a->atk_phys == 190 && a->dmg_level == 6);
    if (a) {
        BCHECK(c.dummies[a->hits[0].dummy_a].ref_id == 11 && c.dummies[a->hits[0].dummy_b].ref_id == 12 &&
               a->hits[0].radius == 1.0f);
        BCHECK(!strcmp(c.bones[c.dummies[a->hits[0].dummy_a].bone].name, "R_weapon"));
    }
    const dsf::CharAttack* bullet = findAttack(c, 190);
    BCHECK(bullet && bullet->ref_type == dsf::kAttackRefBullet && bullet->hit_count == 0 && !findAttack(c, 12345));
    // corrupt sections are rejected
    const uint32_t dmy = sectionOffset(file, dsf::kSecCharDummies), atk = sectionOffset(file, dsf::kSecCharAttacks);
    const uint32_t bdv = sectionOffset(file, dsf::kSecCharBodyVolumes), cmb = sectionOffset(file, dsf::kSecCharCombat);
    BCHECK(dmy && atk && bdv && cmb);
    const uint16_t bone_bad = 0xFFF;
    const int16_t dummy_bad = int16_t(c.dummy_count); // one-past, including source sound dummies
    const float nan = NAN, zero = 0.0f, tiny = 1.0f;
    const uint32_t hp0 = 0;
    BCHECK(parseMutated(file, dmy + offsetof(dsf::CharDummy, bone), &bone_bad, 2) == LoadError::BadReference);
    BCHECK(parseMutated(file, dmy + offsetof(dsf::CharDummy, pos), &nan, 4) == LoadError::BadReference);
    BCHECK(parseMutated(file, atk + offsetof(dsf::CharAttack, hits), &dummy_bad, 2) == LoadError::BadReference);
    BCHECK(parseMutated(file, atk + offsetof(dsf::CharAttack, hits) + offsetof(dsf::CharAttackHit, radius), &zero, 4) ==
           LoadError::BadReference);
    // the second record's judge made equal to the first's
    uint32_t first_judge;
    memcpy(&first_judge, &file[atk], 4);
    BCHECK(parseMutated(file, atk + sizeof(dsf::CharAttack), &first_judge, 4) == LoadError::BadReference);
    BCHECK(parseMutated(file, bdv + offsetof(dsf::CharHitVolume, bone), &bone_bad, 2) == LoadError::BadReference);
    BCHECK(parseMutated(file, bdv + offsetof(dsf::CharHitVolume, radius), &nan, 4) == LoadError::BadReference);
    BCHECK(parseMutated(file, cmb + offsetof(dsf::CharCombat, hp), &hp0, 4) == LoadError::BadReference);
    BCHECK(parseMutated(file, cmb + offsetof(dsf::CharCombat, body_height), &tiny, 4) == LoadError::BadReference);
    // a section size that does not match its count
    dsf::FileHeader h;
    memcpy(&h, file.data(), sizeof(h));
    for (uint32_t i = 0; i < h.section_count; i++) {
        dsf::SectionEntry s;
        memcpy(&s, &file[sizeof(h) + i * sizeof(s)], sizeof(s));
        if (s.type != dsf::kSecCharAttacks) continue;
        const uint32_t more = s.count + 1;
        BCHECK(parseMutated(file, uint32_t(sizeof(h) + i * sizeof(s) + offsetof(dsf::SectionEntry, count)), &more, 4) ==
               LoadError::BadSectionTable);
    }
}

// Skin matrices of every palette bone are rigid (rotation + translation) in every clip, and the two
// ends of the hammer's capsule (dummies 11 and 12, one bone) keep their bind distance in any pose.
void test_boss_poses(const CharacterData& c) {
    std::vector<Mat34> model(c.bone_count), skin(c.bone_count);
    float worst_ortho = 0.0f, worst_len = 0.0f;
    const dsf::CharAttack* a = findAttack(c, 100);
    if (!a) return;
    const dsf::CharDummy& d11 = c.dummies[a->hits[0].dummy_a];
    const dsf::CharDummy& d12 = c.dummies[a->hits[0].dummy_b];
    const float bind_len = std::sqrt((d11.pos[0] - d12.pos[0]) * (d11.pos[0] - d12.pos[0]) +
                                     (d11.pos[1] - d12.pos[1]) * (d11.pos[1] - d12.pos[1]) +
                                     (d11.pos[2] - d12.pos[2]) * (d11.pos[2] - d12.pos[2]));
    Mat34 ident;
    memset(&ident, 0, sizeof(ident));
    ident.m[0][0] = ident.m[1][1] = ident.m[2][2] = 1.0f;
    for (uint32_t clip = 0; clip < c.anim_count; clip++) {
        for (int k = 0; k <= 4; k++) {
            evaluatePose(c, int(clip), c.anims[clip].duration * float(k) / 4.0f, model.data(), skin.data());
            for (uint32_t b = 0; b < c.batch_count; b++)
                for (uint32_t p = 0; p < c.batches[b].palette_count; p++) {
                    const Mat34& m = skin[c.batches[b].palette[p]];
                    for (int i = 0; i < 3; i++)
                        for (int j = 0; j < 3; j++) {
                            float dotv = 0;
                            for (int r = 0; r < 3; r++) dotv += m.m[r][i] * m.m[r][j];
                            worst_ortho = std::fmax(worst_ortho, std::fabs(dotv - (i == j ? 1.0f : 0.0f)));
                        }
                }
            PoseSource pose;
            pose.model = model.data();
            Vec3 p11, p12;
            BCHECK(dummyWorldPosition(c, uint32_t(a->hits[0].dummy_a), pose, ident, &p11) &&
                   dummyWorldPosition(c, uint32_t(a->hits[0].dummy_b), pose, ident, &p12));
            worst_len = std::fmax(worst_len, std::fabs(length(p11 - p12) - bind_len));
        }
    }
    BCHECK(worst_ortho < 2e-3f);
    BCHECK(worst_len < 2e-3f);
    printf("boss poses: %u clips, palette skin matrices rigid within %.1e, hammer capsule length %.3f m kept within %.1e\n",
           c.anim_count, worst_ortho, bind_len, worst_len);
}

// --- the encounter ---------------------------------------------------------------------------------

struct Map {
    CollisionData data;
    CollisionWorld world;
    CollisionQuery col;
    bool ok = false;
    explicit Map(const std::string& dir) {
        ok = loadCollision((dir + "/collision.dsc").c_str(), &data) == LoadError::None && world.init(&data) &&
             col.init(&world);
    }
    ~Map() {
        world.shutdown();
        if (ok) freeCollision(&data);
    }
};

struct HitRecord {
    int frame;
    uint32_t clip_id;
    float clip_time;
    uint32_t judge;
    int target, part;
    Vec3 point;
};

// One boss through the public BossActor API, the frame order of the game: anim.update(), evaluate(),
// boss.update(), then the CombatWorld hits and the animation events.
class Encounter {
public:
    static constexpr float kDt = 1.0f / 30.0f;
    AnimationSystem anim;
    CharacterWorld world;
    CombatWorld combat;
    BossActor boss;
    CharacterData* data = nullptr;
    const CollisionQuery* col = nullptr;
    int model = -1, player = -1;
    Vec3 player_feet;
    int frame = 0;
    std::vector<HitRecord> hits;
    std::vector<AnimEvent> sounds;  // TAE 128 (PlaySound) Begin events of the boss
    BossFrameResult last;

    bool start(CharacterData* c, const CollisionQuery* q, const Vec3& spawn, float spawn_yaw, const Vec3& player_at) {
        data = c;
        col = q;
        if (!anim.init() || !world.init(&anim, 4, 2) || !combat.init(8, 32)) return false;
        model = world.addModel(c, "c2232");
        if (model < 0 || !boss.spawn(&world, &anim, &combat, model, spawn, spawn_yaw)) return false;
        player_feet = player_at;
        player = combat.add(CombatantDesc{0.32f, 1.65f, 0}, player_feet);
        return player >= 0;
    }
    AnimHandle ah() const { return boss.animation(); }
    bool play(uint32_t id, bool loop) { return boss.playClip(id, loop, 0.0f); }
    void step(bool follow_ground = true) {
        anim.update(kDt);
        anim.evaluate();
        UprightBody pb{player_feet, 0.32f, 1.65f};
        BossMoveInput in;
        in.bodies = &pb;
        in.body_count = 1;
        in.follow_ground = follow_ground;
        CollisionFilter filter;
        last = boss.update(col, filter, in);
        const BossClipState cs = boss.clipState();
        HitEvent ev[8];
        while (uint32_t k = combat.takeHits(ev, 8))
            for (uint32_t i = 0; i < k; i++) {
                const dsf::CharAttack* atk = boss.attackOfSwing(ev[i].swing);
                hits.push_back(HitRecord{frame, cs.clip >= 0 ? cs.anim_id : 0u, cs.time, atk ? atk->behavior_judge_id : 0u,
                                         ev[i].target, ev[i].part, ev[i].point});
            }
        AnimEvent evs[32];
        while (uint32_t k = anim.takeEvents(evs, 32))
            for (uint32_t i = 0; i < k; i++)
                if (evs[i].instance == ah() && evs[i].kind == AnimEventKind::Begin && evs[i].type == 128)
                    sounds.push_back(evs[i]);
        frame++;
    }
    // plays a clip once to its end (max seconds), returns the frames run
    int runOnce(uint32_t id, float max_seconds = 20.0f, bool follow_ground = true) {
        play(id, false);
        int n = 0;
        while (!anim.finished(ah()) && n < int(max_seconds / kDt)) {
            step(follow_ground);
            n++;
        }
        return n;
    }
    bool headHeight(float* out) {
        const int head = boneNamed(*data, "Head");
        Mat34 m;
        anim.trackBone(world.animationModel(model), head);
        if (head < 0 || !anim.boneModelTransform(ah(), head, &m)) return false;
        *out = m.m[1][3];  // model space: height above the feet
        return true;
    }
    void stop() { boss.release(); }
};

void reportHits(const char* label, const std::vector<HitRecord>& hits, size_t from) {
    for (size_t i = from; i < hits.size(); i++)
        printf("  %s: frame %d clip %u t %.3f judge %u target %d part %d at %.2f %.2f %.2f\n", label, hits[i].frame,
               hits[i].clip_id, hits[i].clip_time, hits[i].judge, hits[i].target, hits[i].part, hits[i].point.x,
               hits[i].point.y, hits[i].point.z);
}

// True if every hit of `judge` lies in that judge's window of clip `id` (within one frame).
bool hitsInWindow(const CharacterData& c, const std::vector<HitRecord>& hits, size_t from, uint32_t id) {
    int clip = -1;
    for (uint32_t i = 0; i < c.anim_count; i++)
        if (c.anims[i].id == id) clip = int(i);
    if (clip < 0) return false;
    for (size_t i = from; i < hits.size(); i++) {
        bool ok = false;
        for (uint32_t k = 0; k < c.anims[clip].event_count; k++) {
            const dsf::TaeEvent& e = c.events[c.anims[clip].first_event + k];
            int32_t j;
            memcpy(&j, e.params + 8, 4);
            if (e.type == 1 && uint32_t(j) == hits[i].judge && hits[i].clip_time >= e.start &&
                hits[i].clip_time <= e.end + Encounter::kDt)
                ok = true;
        }
        if (!ok) return false;
    }
    return true;
}

// Runs the scripted encounter; returns the hit log (for the determinism check).
std::vector<HitRecord> runEncounter(CharacterData& c, const CollisionQuery& col, bool verbose) {
    const dsf::CharInstance& inst = c.instances[0];
    const Vec3 spawn(inst.pos[0], inst.pos[1], inst.pos[2]);
    std::vector<HitRecord> log;
    // 1. a probe run of attack 3000 with the player far behind: where the hammer head is mid-window
    Vec3 impact;
    {
        Encounter e;
        BCHECK(e.start(&c, &col, spawn, inst.yaw, spawn + Vec3(0, 0, -25)));
        e.play(0, true);
        for (int i = 0; i < 15; i++) e.step();
        e.play(3000, false);
        const dsf::CharAttack* a = findAttack(c, 100);
        float best = 1e9f;
        while (!e.anim.finished(e.ah()) && a) {
            e.step();
            const float t = e.anim.time(e.ah());
            PoseSource pose;
            pose.anim = &e.anim;
            pose.handle = e.ah();
            Vec3 p;
            if (std::fabs(t - 1.75f) < best &&
                dummyWorldPosition(c, uint32_t(a->hits[0].dummy_a), pose, e.boss.worldMatrix(), &p)) {
                best = std::fabs(t - 1.75f);
                impact = p;
            }
        }
        BCHECK(e.hits.empty());  // the miss: nobody within reach
        const TaeAttackDriver::Window* open = nullptr;
        BCHECK(e.boss.attackStats().windows_opened == 2 && e.boss.attackStats().windows_closed == 2 &&
               e.boss.activeAttacks(&open) == 0);
        if (verbose)
            printf("boss encounter: 3000 with the player 25 m behind: 0 hits, 2 windows; hammer head mid-window at "
                   "%.2f %.2f %.2f (%.2f m from the spawn)\n",
                   impact.x, impact.y, impact.z, length(Vec3(impact.x - spawn.x, 0, impact.z - spawn.z)));
        e.stop();
    }
    // 2. the encounter with the player standing where the hammer comes down
    Encounter e;
    const Vec3 player_at(impact.x, spawn.y, impact.z);
    BCHECK(e.start(&c, &col, spawn, inst.yaw, player_at));
    e.play(0, true);  // spawn, idle
    for (int i = 0; i < 30; i++) e.step();
    BCHECK(e.hits.empty() && e.boss.attackStats().windows_opened == 0 && e.last.move.on_ground &&
           std::fabs(e.boss.feet().y - spawn.y) < 0.3f);
    const float yaw0 = e.boss.yaw();  // turn (602: +90 degrees of root yaw)
    e.runOnce(602);
    BCHECK(std::fabs(e.boss.yaw() - yaw0 - 1.5708f) < 0.02f);
    const float yaw1 = e.boss.yaw();
    e.runOnce(603);  // and back (-90)
    BCHECK(std::fabs(e.boss.yaw() - yaw1 + 1.5708f) < 0.02f);
    // put it back on the spawn so the attack meets the probe's geometry
    BCHECK(e.boss.setPlacement(spawn, inst.yaw));
    e.play(0, true);
    e.step();
    size_t from = e.hits.size();
    e.runOnce(3000);
    bool hammer = false;
    int per_judge[2] = {0, 0};
    for (size_t i = from; i < e.hits.size(); i++) {
        BCHECK(e.hits[i].target == e.player && e.hits[i].clip_id == 3000);
        if (e.hits[i].judge == 100) per_judge[0]++;
        if (e.hits[i].judge == 101) per_judge[1]++;
        hammer = hammer || e.hits[i].judge == 100;
    }
    BCHECK(hammer && per_judge[0] == 1 && per_judge[1] <= 1);  // once per window
    BCHECK(hitsInWindow(c, e.hits, from, 3000));
    if (verbose) reportHits("3000", e.hits, from);
    // 3. a second attack (3008: spheres at the pelvis and the feet) with the player 3.5 m in front
    const Mat34 w = e.boss.worldMatrix();
    const Vec3 fwd(w.m[0][2], 0, w.m[2][2]);
    e.player_feet = e.boss.feet() + fwd * 3.5f;
    e.combat.setPosition(e.player, e.player_feet);
    from = e.hits.size();
    e.runOnce(3008);
    BCHECK(e.hits.size() > from && hitsInWindow(c, e.hits, from, 3008));
    for (size_t i = from; i < e.hits.size(); i++) BCHECK(e.hits[i].judge == 180 || e.hits[i].judge == 181);
    if (verbose) reportHits("3008", e.hits, from);
    // 4. the player's blade across the boss's right calf: the hit names that body part
    e.play(0, true);
    e.step();
    const BodyPart* parts = nullptr;
    BCHECK(e.boss.bodyParts(&parts) == c.body_volume_count);
    const int calf = boneNamed(c, "R Calf");
    int calf_part = -1;
    for (uint32_t i = 0; i < c.body_volume_count; i++)
        if (int(c.body_volumes[i].bone) == calf) calf_part = int(i);
    BCHECK(calf_part >= 0);
    if (calf_part >= 0) {
        const Vec3 mid = (parts[calf_part].a + parts[calf_part].b) * 0.5f;
        const Vec3 side(w.m[0][0], 0, w.m[2][0]);  // the model's +x
        const int s = e.combat.beginSwing(e.player);
        const Vec3 up(0, 0.3f, 0);
        e.combat.sweep(s, mid - side * 2.0f - up, mid - side * 2.0f + up, mid - up, mid + up, 0.12f, 16);
        HitEvent ev[4];
        const uint32_t n = e.combat.takeHits(ev, 4);
        BCHECK(n == 1 && ev[0].target == e.boss.combatant() && ev[0].part >= 0);
        if (n == 1 && ev[0].part >= 0) {
            BCHECK(e.boss.bodyPartBone(ev[0].part) == int(c.body_volumes[ev[0].part].bone));
            const char* bone = c.bones[e.boss.bodyPartBone(ev[0].part)].name;
            BCHECK(!strcmp(bone, "R Calf") || !strcmp(bone, "R Thigh") || !strcmp(bone, "R Foot"));
            if (verbose) printf("  player blade: boss body part %d (%s, bone %s)\n", ev[0].part, e.boss.bodyPartName(ev[0].part), bone);
            log.push_back(HitRecord{e.frame, 0, 0, 0, ev[0].target, ev[0].part, ev[0].point});
        }
        e.combat.endSwing(s);
    }
    // 5. death: HP (CMB1) at 0 -> 2200, which ends lying (head near the floor), held by 2250
    int hp = int(c.combat->hp);
    hp -= 813;
    BCHECK(hp <= 0);
    e.boss.setHittable(false);
    e.boss.stopAttacks();
    float head0 = 0, head1 = 0;
    BCHECK(e.headHeight(&head0));
    e.runOnce(2200);
    BCHECK(e.headHeight(&head1) && head0 > 3.0f && head1 < 1.0f);
    e.play(2250, true);
    e.step();
    if (verbose) printf("  death: 2200 head %.2f -> %.2f m above the feet; then 2250\n", head0, head1);
    // 6. removal
    const AnimHandle ah = e.ah();
    const CharHandle ch = e.boss.handle();
    const int id = e.boss.combatant();
    const Vec3 moved = e.boss.feet() - spawn;
    e.stop();
    BCHECK(!e.world.valid(ch) && !e.anim.valid(ah) && !e.combat.valid(id) && e.world.count() == 0 && !e.boss.active());
    const TaeAttackDriver::Window* wins = nullptr;
    const TaeAttackDriver::Stats& st = e.boss.attackStats();
    BCHECK(e.boss.activeAttacks(&wins) == 0 && st.unknown_judges == 0 && st.no_channel == 0);
    BCHECK(!e.sounds.empty());
    if (verbose)
        printf("  driver: %u windows, %u sweeps, up to %d sub-steps, %u hits; boss moved %.2f m from the spawn; "
               "%zu PlaySound events\n",
               st.windows_opened, st.sweeps, st.max_substeps, st.hits, length(moved), e.sounds.size());
    for (const HitRecord& r : e.hits) log.push_back(r);
    return log;
}

void test_boss_mover(const CollisionQuery& col, const CharacterData& c) {
    // pushing the boss into the arena's wall: it stops short and slides; the player blocks it
    const dsf::CharInstance& inst = c.instances[0];
    const Vec3 spawn(inst.pos[0], inst.pos[1], inst.pos[2]);
    LargeBodyDesc d;
    CollisionFilter f;
    Vec3 feet = spawn;
    bool blocked = false;
    for (int i = 0; i < 300; i++) {  // 30 m towards +x at 0.1 m a frame
        LargeBodyMove m = moveLargeBody(col, f, d, feet, Vec3(0.1f, 0, 0), nullptr, 0, true);
        blocked = blocked || m.blocked;
        feet = m.feet;
    }
    BCHECK(blocked);
    // after the wall stops it, nothing of the raised capsule overlaps the map
    const float lo = d.step_height + d.radius, hi = d.height - d.radius;
    Vec3 push;
    const uint32_t touching = col.computePenetration(feet + Vec3(0, lo, 0), feet + Vec3(0, hi, 0), d.radius, f, &push);
    if (touching) {  // against a breakable prop it may rest a few centimetres in: it must be able to leave
        BCHECK(length(push) < 0.05f);
        Vec3 back = feet;
        for (int i = 0; i < 10; i++) back = moveLargeBody(col, f, d, back, Vec3(-0.1f, 0, 0), nullptr, 0, true).feet;
        BCHECK(feet.x - back.x > 0.95f);
        BCHECK(col.computePenetration(back + Vec3(0, lo, 0), back + Vec3(0, hi, 0), d.radius, f, &push) == 0);
    }
    // a body in the way takes away the part of the move towards it
    UprightBody pb{spawn + Vec3(0, 0, 2.6f), 0.32f, 1.65f};
    LargeBodyMove m = moveLargeBody(col, f, d, spawn, Vec3(0, 0, 0.5f), &pb, 1, true);
    BCHECK(m.body_contacts == 1 && std::fabs(m.feet.z - spawn.z) < 1e-4f);
    m = moveLargeBody(col, f, d, spawn, Vec3(0.3f, 0, 0.5f), &pb, 1, true);  // sliding past it sideways
    BCHECK(m.body_contacts == 1 && m.feet.x > spawn.x + 0.25f && std::fabs(m.feet.z - spawn.z) < 1e-4f);
    m = moveLargeBody(col, f, d, spawn, Vec3(0, 0, -0.5f), &pb, 1, true);  // away from it: untouched
    BCHECK(m.body_contacts == 0 && m.feet.z < spawn.z - 0.45f);
    printf("boss mover: stopped by the arena wall %.2f m from the spawn, kept out of the player\n", length(feet - spawn));
}

// The BossActor API on its own: refused spawns, release and respawn, clips by id, a loop's root
// motion across the wrap, a scripted drop, attacks off and a restarted attack, the sounds the boss's
// clips name (sounds.dsb of the same conversion), and the attack windows a clip can hold at once.
void test_boss_actor_api(CharacterData& c, const CollisionQuery& col, const std::string& map) {
    const dsf::CharInstance& inst = c.instances[0];
    const Vec3 spawn(inst.pos[0], inst.pos[1], inst.pos[2]);
    AnimationSystem anim;
    CharacterWorld world;
    CombatWorld combat;
    BCHECK(anim.init() && world.init(&anim, 4, 3) && combat.init(4, 16));
    CharacterData plain = c;
    plain.combat = nullptr;  // a model without CMB1
    const int pm = world.addModel(&plain, "plain"), m = world.addModel(&c, "c2232");
    BossActor boss;
    BCHECK(!boss.spawn(&world, &anim, &combat, pm, spawn, 0.0f) && !boss.active() && world.count() == 0);
    BCHECK(!boss.spawn(&world, &anim, &combat, 99, spawn, 0.0f) && !boss.spawn(nullptr, &anim, &combat, m, spawn, 0.0f));
    for (int k = 0; k < 3; k++) {  // spawn, release (twice), respawn
        BCHECK(boss.spawn(&world, &anim, &combat, m, spawn, inst.yaw) && world.count() == 1 &&
               combat.valid(boss.combatant()) && anim.lod(boss.animation()) == 0);
        const CharHandle h = boss.handle();
        const AnimHandle ah = boss.animation();
        const int id = boss.combatant();
        BCHECK(boss.hasClip(3000) && !boss.hasClip(12345) && !boss.playClip(12345));
        BCHECK(boss.playClip(0, true) && boss.clipState().anim_id == 0 && boss.clipState().looping);
        boss.release();
        boss.release();
        BCHECK(!world.valid(h) && !anim.valid(ah) && !combat.valid(id) && world.count() == 0 && !boss.active());
        BCHECK(!boss.playClip(0) && boss.clipState().clip == -1 && !boss.setPlacement(spawn, 0.0f));
    }
    const float dt = 1.0f / 30.0f;
    CollisionFilter filter;
    auto run = [&](int frames, const CollisionQuery* q, const BossMoveInput& in) {
        for (int i = 0; i < frames; i++) {
            anim.update(dt);
            anim.evaluate();
            boss.update(q, filter, in);
        }
    };
    // a looping walk (200) for 140 frames: one full loop and 2.167 s of the next, motion kept across the wrap
    BCHECK(boss.spawn(&world, &anim, &combat, m, spawn, inst.yaw) && boss.playClip(200, true, 0.0f));
    const int walk = anim.findClip(world.animationModel(m), 200);
    AnimClipInfo wi;
    Vec3 full, part;
    float yfull = 0, ypart = 0;
    BCHECK(anim.clipInfo(world.animationModel(m), walk, &wi) &&
           anim.rootMotion(world.animationModel(m), walk, 0.0f, wi.duration, &full, &yfull));
    BossMoveInput free_in;
    run(140, nullptr, free_in);
    const float t_end = boss.clipState().time;
    BCHECK(anim.rootMotion(world.animationModel(m), walk, 0.0f, t_end, &part, &ypart));
    auto rot = [](float yaw, const Vec3& v) {
        CharTransform t;
        quatFromYaw(yaw, t.rotation);
        const Mat34 r = transformMatrix(t);
        return Vec3(r.m[0][0] * v.x + r.m[0][2] * v.z, v.y, r.m[2][0] * v.x + r.m[2][2] * v.z);
    };
    const Vec3 expect = rot(inst.yaw, full) + rot(inst.yaw + yfull, part);
    const Vec3 got = boss.feet() - spawn;
    const float err = length(Vec3(got.x - expect.x, 0, got.z - expect.z));
    BCHECK(err < 0.01f && length(Vec3(got.x, 0, got.z)) > 5.0f && std::fabs(t_end - (140 * dt - wi.duration)) < 0.01f);
    // a scripted drop (9060) without ground following keeps the clip's height change
    BCHECK(boss.setPlacement(spawn, inst.yaw) && boss.playClip(9060, false, 0.0f));
    BossMoveInput drop;
    drop.follow_ground = false;
    run(int(5.0f / dt), nullptr, drop);
    const float fell = boss.feet().y - spawn.y;
    BCHECK(boss.clipState().finished && std::fabs(fell + 28.21f) < 0.05f);
    // attacks off: 3000 opens no window; on again, then restarted while its first window is open
    BCHECK(boss.setPlacement(spawn, inst.yaw));
    boss.setAttacksEnabled(false);
    BCHECK(boss.playClip(3000, false, 0.0f));
    run(int(6.5f / dt), &col, BossMoveInput());
    BCHECK(boss.clipState().finished && boss.attackStats().windows_opened == 0);
    boss.setAttacksEnabled(true);
    BCHECK(boss.setPlacement(spawn, inst.yaw) && boss.playClip(3000, false, 0.0f));
    run(52, &col, BossMoveInput());  // t 1.733: judge 100 [1.7, 1.8) open, 101 [1.767, ..) not yet
    const TaeAttackDriver::Window* open = nullptr;
    const uint32_t open_n = boss.activeAttacks(&open);
    BCHECK(open_n == 1 && open[0].behavior_judge_id == 100 && open[0].volume_count == 2 && open[0].swing >= 0);
    const BodyPart was = open[0].volumes[0];  // a window remembers where its volumes were a frame ago
    run(1, &col, BossMoveInput());
    BCHECK(boss.activeAttacks(&open) >= 1 && open[0].behavior_judge_id == 100 && length(open[0].from[0].a - was.a) == 0 &&
           length(open[0].from[0].b - was.b) == 0 && length(open[0].volumes[0].a - was.a) > 0.1f);
    BCHECK(boss.playClip(3000, false, 0.0f));
    run(int(6.5f / dt), &col, BossMoveInput());
    const TaeAttackDriver::Stats& st = boss.attackStats();
    BCHECK(st.windows_opened == 3 && st.windows_closed == 3 && boss.activeAttacks(&open) == 0);
    // PlaySound (TAE 128) events of every converted clip resolve in the conversion's sound bank
    SoundBankData bank;
    const bool have_bank = loadSoundBank((map + "/sounds.dsb").c_str(), &bank) == LoadError::None;
    BCHECK(have_bank);
    uint32_t sound_events = 0, resolved = 0, max_open = 0;
    for (uint32_t a = 0; a < c.anim_count; a++) {
        const dsf::CharAnim& ca = c.anims[a];
        for (uint32_t k = 0; k < ca.event_count; k++) {
            const dsf::TaeEvent& e = c.events[ca.first_event + k];
            if (e.type == 1) {  // windows open at e.start alongside this one
                uint32_t n = 0;
                for (uint32_t j = 0; j < ca.event_count; j++) {
                    const dsf::TaeEvent& o = c.events[ca.first_event + j];
                    if (o.type == 1 && o.start <= e.start && o.end > e.start) n++;
                }
                max_open = n > max_open ? n : max_open;
            }
            if (e.type != 128) continue;
            int32_t type, id;
            memcpy(&type, e.params, 4);
            memcpy(&id, e.params + 4, 4);
            sound_events++;
            for (uint32_t i = 0; have_bank && i < bank.event_count; i++)
                if (bank.events[i].type == uint32_t(type) && bank.events[i].id == uint32_t(id)) {
                    resolved++;
                    break;
                }
        }
    }
    if (have_bank) freeSoundBank(&bank);
    BCHECK(sound_events > 0 && resolved == sound_events);
    BCHECK(max_open <= TaeAttackDriver::kMaxWindows);
    boss.release();
    BCHECK(world.count() == 0);
    printf("boss actor: spawn/release x3, walk loop (200) moved %.2f m, within %.4f m of its root motion across the "
           "wrap, 9060 drop %.2f m, attacks off/restart (3 windows), %u/%u PlaySound events in sounds.dsb, at most %u "
           "windows at once\n",
           length(Vec3(got.x, 0, got.z)), err, fell, resolved, sound_events, max_open);
}

void test_runtime_wiring(CharacterData& c, const CollisionQuery& col);

void test_source_combo_timing(CharacterData& c,const CollisionQuery& col) {
    using namespace ds::gameplay;
    struct Source {
        bool issued=false;
        static bool select(void* p,const AsylumDemonInput&,AsylumAttackPlan& plan) {
            auto& self=*static_cast<Source*>(p);plan={};plan.original=true;
            if(self.issued){plan.kind=AsylumSourceAction::Wait;plan.seconds=10;plan.source_goals[0]=2000;return true;}
            self.issued=true;plan.count=3;plan.clips[0]=3002;plan.clips[1]=3011;plan.clips[2]=3012;
            plan.source_goals[0]=2102;plan.source_goals[1]=2210;plan.source_goals[2]=2211;
            plan.attack_distance_known=7;
            for(unsigned i=0;i<3;++i){plan.attack_distance[i]=3;plan.attack_lifetime[i]=10;}
            return true;
        }
    };
    for(unsigned hz:{60u,30u,20u}) {
        const auto& inst=c.instances[0];const Vec3 spawn(inst.pos[0],inst.pos[1],inst.pos[2]);
        const Vec3 player=spawn+Vec3(std::sin(inst.yaw),0,std::cos(inst.yaw))*3;
        Encounter e;BCHECK(e.start(&c,&col,spawn,inst.yaw,player));
        AsylumDemonController controller;Source source;ProgressionState progression;
        controller.setSourceDecision(&source,Source::select,nullptr);controller.reset();
        BCHECK(controller.enterEncounter()&&controller.beginEntrance());
        AsylumDemonInput in;in.clip_id=9060;in.clip_finished=true;controller.update(in);
        in={};in.dt=1.f/float(hz);in.player_feet=player;in.target_visible=true;
        unsigned combos=0;float times[2]{};
        for(unsigned frame=0;frame<hz*8&&combos<2;++frame) {
            const auto clip=e.boss.clipState();in.boss_feet=e.boss.feet();in.boss_yaw=e.boss.yaw();
            in.clip_id=clip.anim_id;in.clip_time=clip.time;in.clip_finished=clip.finished;
            in.target_distance_known=sourceAttackDistance(player-in.boss_feet,c.combat->body_radius,.32f,in.target_distance);
            in.source_combo=clip.clip>=0&&sourceActionFlag(c,unsigned(clip.clip),clip.time,23);
            const auto out=updateAsylumDemonBeforeAnimation(controller,e.boss,in,progression);
            if(out.source_combo) {
                const float start=combos==0?2.f:1.8333333730697632f;
                BCHECK(clip.anim_id==(combos==0?3002u:3011u)&&out.clip_id==(combos==0?3011u:3012u));
                BCHECK(clip.time>=start&&clip.time<=start+in.dt+0.00002f&&!clip.finished);
                const TaeAttackDriver::Window* windows=nullptr;
                BCHECK(e.boss.activeAttacks(&windows)==0); // predecessor retired before animation advances
                times[combos++]=clip.time;
            }
            e.anim.update(in.dt);e.anim.evaluate();
            BossMoveInput move;move.root_motion=false;move.follow_ground=false; // isolate real pose/TAE clocks
            updateAsylumDemonAfterAnimation(e.boss,&col,move);
            HitEvent hits[8];while(e.combat.takeHits(hits,8)){} // no forced runtime damage or victory
        }
        BCHECK(combos==2&&e.boss.clipState().anim_id==3012&&!progression.flag(16));
        BCHECK(controller.takeDamage(1000)); // host death/interrupt fixture
        updateAsylumDemonBeforeAnimation(controller,e.boss,in,progression);
        const TaeAttackDriver::Window* windows=nullptr;BCHECK(!e.boss.attacksEnabled()&&e.boss.activeAttacks(&windows)==0);
        e.stop();BCHECK(!e.boss.active());
        std::printf("boss native combo real asset: %uHz 3002->3011 at %.6f / 3011->3012 at %.6f; old windows retired\n",hz,times[0],times[1]);
    }
}

// Each supported source ground attack must be able to hit an upright player through
// the real skeletal pose, TAE driver and CombatWorld, including the newly selected
// foot attacks and combo continuations. Probe a source volume near ground, then replay
// the whole clip against that fixed target; never synthesize an attack window or hit.
void test_ground_attack_coverage(CharacterData& c, const CollisionQuery& col) {
    const auto& inst = c.instances[0];
    const Vec3 home(inst.pos[0], inst.pos[1], inst.pos[2]);
    for (uint32_t clip : {3000u,3001u,3002u,3003u,3004u,3005u,3006u,3007u,3008u,
                          3010u,3011u,3012u,3013u}) {
        Vec3 target;
        float best_gap = std::numeric_limits<float>::infinity();
        Encounter probe;
        BCHECK(probe.start(&c, &col, home, inst.yaw, home + Vec3(50,0,50)));
        BCHECK(probe.play(clip, false));
        for (int frame = 0; !probe.anim.finished(probe.ah()) && frame < 600; ++frame) {
            probe.step();
            const TaeAttackDriver::Window* windows = nullptr;
            const uint32_t count = probe.boss.activeAttacks(&windows);
            for (uint32_t w = 0; w < count; ++w) {
                const auto& window = windows[w];
                if (!window.attack || window.attack->ref_type == dsf::kAttackRefBullet) continue;
                for (uint32_t v = 0; v < window.volume_count; ++v) {
                    const auto& volume = window.volumes[v];
                    const Vec3 mid = (volume.a + volume.b) * 0.5f;
                    const float floor = probe.boss.feet().y;
                    const float gap = std::fmax(0.0f, std::fmax(
                        std::fmin(volume.a.y,volume.b.y) - volume.radius - (floor + 1.65f),
                        floor - std::fmax(volume.a.y,volume.b.y) - volume.radius));
                    if (gap < best_gap) {
                        best_gap = gap;
                        target = Vec3(mid.x, floor, mid.z);
                    }
                }
            }
        }
        BCHECK(probe.anim.finished(probe.ah()) && probe.hits.empty());
        BCHECK(best_gap == 0.0f);
        probe.stop();
        if (best_gap != 0.0f) continue;
        Encounter replay;
        BCHECK(replay.start(&c, &col, home, inst.yaw, target));
        replay.runOnce(clip);
        BCHECK(!replay.hits.empty() && hitsInWindow(c,replay.hits,0,clip));
        BCHECK(replay.boss.attackStats().unknown_judges == 0 && replay.boss.attackStats().no_channel == 0);
        printf("boss ground attack %u: fixed target %.2f %.2f %.2f, %zu source-window hits\n",
               clip,target.x,target.y,target.z,replay.hits.size());
        replay.stop();
    }
}

void test_real_boss(const std::string& map) {
    std::vector<uint8_t> file;
    if (!readFile(map + "/chars/c2232/c2232.dsa", &file)) {
        printf("boss real: skipped (no c2232 in %s)\n", map.c_str());
        return;
    }
    std::vector<uint8_t> buf = file;
    CharacterData c;
    BCHECK(parseCharacter(buf.data(), uint32_t(buf.size()), &c) == LoadError::None);
    if (!c.combat || c.instance_count == 0) {
        BCHECK(false);
        return;
    }
    test_boss_sections(file, c);
    test_boss_poses(c);
    Map m(map);
    BCHECK(m.ok);
    if (!m.ok) return;
    test_boss_mover(m.col, c);
    test_boss_actor_api(c, m.col, map);
    test_ground_attack_coverage(c, m.col);
    test_runtime_wiring(c, m.col);
    test_source_combo_timing(c,m.col);
    const std::vector<HitRecord> a = runEncounter(c, m.col, true);
    const std::vector<HitRecord> b = runEncounter(c, m.col, false);
    bool same = a.size() == b.size();
    for (size_t i = 0; same && i < a.size(); i++)
        same = a[i].frame == b[i].frame && a[i].judge == b[i].judge && a[i].part == b[i].part &&
               a[i].point.x == b[i].point.x && a[i].point.y == b[i].point.y && a[i].point.z == b[i].point.z;
    BCHECK(same && !a.empty());
    printf("boss encounter: deterministic (%zu hit records, identical in two runs)\n", a.size());
}

void test_file_without_optional_combat_sections(const std::string& map) {
    std::vector<uint8_t> file;
    if (!readFile(map + "/chars/c2500/c2500.dsa", &file)) return;
    // Build a genuine absent-section fixture. The current c2500 includes ATK1/DMY1/BDV1;
    // feeding that full bundle to an "old file" assertion tests the wrong contract.
    dsf::FileHeader header;
    memcpy(&header,file.data(),sizeof(header));
    uint32_t kept=0;
    for(uint32_t i=0;i<header.section_count;++i) {
        dsf::SectionEntry section;
        memcpy(&section,file.data()+sizeof(header)+i*sizeof(section),sizeof(section));
        if(section.type==dsf::kSecCharCombat || section.type==dsf::kSecCharDummies ||
           section.type==dsf::kSecCharAttacks || section.type==dsf::kSecCharBodyVolumes)continue;
        memcpy(file.data()+sizeof(header)+kept++*sizeof(section),&section,sizeof(section));
    }
    header.section_count=kept;
    header.meta_crc32=crc32(file.data()+sizeof(header),header.meta_end-uint32_t(sizeof(header)));
    memcpy(file.data(),&header,sizeof(header));
    CharacterData c;
    BCHECK(parseCharacter(file.data(), uint32_t(file.size()), &c) == LoadError::None);
    BCHECK(!c.combat && c.dummy_count == 0 && c.attack_count == 0 && c.body_volume_count == 0 && !findAttack(c, 100));
}

// Exercises the same shared pre-animation, post-animation, damage, encounter-entry and respawn
// functions called by main.cpp against the converted boss/map assets.
void test_runtime_wiring(CharacterData& c, const CollisionQuery& col) {
    using namespace ds::gameplay;
    const dsf::CharInstance& inst = c.instances[0];
    const Vec3 home(inst.pos[0], inst.pos[1], inst.pos[2]);
    Encounter e;
    BCHECK(e.start(&c, &col, home, inst.yaw, home + Vec3(0, 0, -25)));
    AsylumDemonController controller;
    controller.reset(false);
    ProgressionState progression;
    progression.newGame();
    AsylumEncounterBoundary boundary;
    BCHECK(boundary.update(Vec3(1000, 0, 1000)) == 0 && controller.state() == AsylumDemonState::Inactive);
    const Vec3 trigger = msbPointToRuntime(3.1f, 197.0f, -23.0f);
    BCHECK(boundary.update(trigger) == kAsylumGroundEncounterRegion);
    const Vec3 standby = msbPointToRuntime(3.59f, 226.15f, -36.62f);
    BCHECK(controller.enterEncounter() && e.boss.setPlacement(standby, inst.yaw));
    BCHECK(e.boss.playClip(9000, true, 0.0f));
    BCHECK(enterAsylumDemonEncounter(controller, e.boss, e.world));
    BCHECK(!enterAsylumDemonEncounter(controller, e.boss, e.world));

    bool saw_standby = true, saw_drop = false, saw_idle = false;
    auto frame = [&]() {
        AsylumDemonInput input;
        input.dt = Encounter::kDt;
        input.boss_feet = e.boss.feet();
        input.boss_yaw = e.boss.yaw();
        input.player_feet = e.player_feet;
        input.player_alive = false; // keep the boss in its encounter without scripted player motion
        input.player_in_arena = true;
        const BossClipState clip = e.boss.clipState();
        input.clip_id = clip.anim_id;
        input.clip_time = clip.time;
        input.clip_finished = clip.finished;
        bool clip_started = true;
        const AsylumDemonCommand cmd = updateAsylumDemonBeforeAnimation(controller, e.boss, input, progression,
                                                                         &clip_started);
        BCHECK(!cmd.play_clip || clip_started);
        saw_standby |= clip.anim_id == 9000;
        saw_drop |= clip.anim_id == 9060;
        saw_idle |= clip.anim_id == 0 && controller.state() == AsylumDemonState::Idle;
        e.anim.update(Encounter::kDt);
        e.anim.evaluate();
        BossMoveInput move;
        move.follow_ground = controller.state() != AsylumDemonState::Entrance;
        e.last = updateAsylumDemonAfterAnimation(e.boss, &col, move);
        HitEvent discarded[8];
        while (e.combat.takeHits(discarded, 8)) {} // the application consumes each batch once
        AnimEvent sounds[32];
        while (e.anim.takeEvents(sounds, 32)) {} // drain the shared queue exactly as updateActors does
        e.frame++;
    };
    for (int i = 0; i < 1800 && controller.state() != AsylumDemonState::Idle; i++) frame();
    if (controller.state() == AsylumDemonState::Idle && e.boss.attacksEnabled()) frame();
    BCHECK(controller.state() == AsylumDemonState::Idle && saw_standby && saw_drop && saw_idle &&
           !e.boss.attacksEnabled());

    // Sample a real boss attack window and route its verified AtkParam record through the same
    // damage adapter and CharacterController hit rules that main.cpp uses for CombatWorld events.
    e.boss.setAttacksEnabled(true);
    BCHECK(e.boss.playClip(3000, false, 0.0f));
    const TaeAttackDriver::Window* active_window = nullptr;
    for (int i = 0; i < 240 && e.boss.activeAttacks(&active_window) == 0; i++) {
        e.anim.update(Encounter::kDt);
        e.anim.evaluate();
        BossMoveInput move;
        e.last = updateAsylumDemonAfterAnimation(e.boss, &col, move);
    }
    BCHECK(e.boss.activeAttacks(&active_window) > 0 && active_window && active_window->swing >= 0 &&
           e.boss.attackOfSwing(active_window->swing));
    if (active_window && active_window->swing >= 0) {
        EngineWorldCollision player_collision;
        BCHECK(player_collision.bind(&col));
        const Mat34 pose = e.boss.worldMatrix();
        const Vec3 forward(pose.m[0][2], 0, pose.m[2][2]);
        const Vec3 player_at = e.boss.feet() + forward * 4.0f;
        const Vec3 to_boss = e.boss.feet() - player_at;
        const float face_boss = std::atan2(-to_boss.x, -to_boss.z);
        CharacterController guarded;
        guarded.setStart(player_at, face_boss, &player_collision);
        PlayerInput guard;
        guard.guard = true;
        for (int i = 0; i < 10; i++) guarded.update(guard, face_boss, 1.0f / 30.0f, &player_collision);
        const float guard_stamina = guarded.stamina();
        // First active channel is judge100 -> AtkParam223200: explicitly unblockable.
        const int first_swing=active_window->swing;
        const auto* first_attack=e.boss.attackOfSwing(first_swing);
        const auto* source_attack=combat_source::npcAttack(first_attack->ref_id);
        BCHECK(first_attack->ref_id==223200 && source_attack && source_attack->unblockable &&
               source_attack->physical==190 && source_attack->stamina==150 && guarded.guardUp());
        const AsylumDemonPlayerHit unguardable = applyAsylumDemonAttackToPlayer(
            e.boss, guarded, active_window->swing, 20.0f / 190.0f);
        BCHECK(unguardable.mapped && unguardable.result==HitResult::Staggered &&
               std::fabs(unguardable.applied-18.0f)<1e-4f && guarded.stamina()==guard_stamina);
        // Later judge101 is a different source channel (223201, strike125/stamina60).
        // Test it with the same Knight equipment configuration used by main.cpp.
        int blockable_swing=-1;
        for(int i=0;i<240 && blockable_swing<0;++i) {
            e.anim.update(Encounter::kDt); e.anim.evaluate();
            BossMoveInput move;e.last=updateAsylumDemonAfterAnimation(e.boss,&col,move);
            const TaeAttackDriver::Window* windows=nullptr;
            const uint32_t count=e.boss.activeAttacks(&windows);
            for(uint32_t j=0;j<count;++j) {
                const auto* attack=e.boss.attackOfSwing(windows[j].swing);
                if(attack && attack->ref_id==223201)blockable_swing=windows[j].swing;
            }
        }
        BCHECK(blockable_swing>=0);
        if(blockable_swing>=0) {
            ProgressionState knight;knight.newGame();BCHECK(knight.initializeKnightEquipment());
            CombatSettings settings;applyKnightGuard(knight.shield(),&settings);applyKnightArmor(knight,&settings);
            CharacterController shield;shield.setCombatSettings(settings);shield.setStart(player_at,face_boss,&player_collision);
            for(int i=0;i<12;++i)shield.update(guard,face_boss,1.0f/60,&player_collision);
            const float stamina=shield.stamina(),hp=shield.health();
            const auto blocked=applyAsylumDemonAttackToPlayer(e.boss,shield,blockable_swing,kNpcPhysicalScale);
            const float cost=60.0f*settings.block_stamina_per_damage;
            BCHECK(shield.guardUp() && blocked.mapped && blocked.result==HitResult::Blocked && blocked.applied==0 &&
                   shield.health()==hp && std::fabs(shield.stamina()-(stamina-cost))<1e-4f);
            printf("boss source guard: 223200 unblockable18HP (zero defense, legacy scale); 223201 blocked stamina %.3f->%.3f cost %.3f shield %u\n",
                   stamina,shield.stamina(),cost,knight.shield());
        }

        CharacterController evading;
        evading.setStart(player_at, face_boss, &player_collision);
        PlayerInput roll;
        roll.roll = true;
        evading.update(roll, face_boss, 0.20f, &player_collision);
        roll.roll = false;
        for (int i = 0; i < 12; i++) evading.update(roll, face_boss, 1.0f / 60.0f, &player_collision);
        if (!evading.invulnerable())
            fprintf(stderr, "boss evade adapter: grounded=%d state=%u time=%.3f invuln=%d\n", evading.grounded(),
                    unsigned(evading.state()), evading.stateTime(), evading.invulnerable());
        BCHECK(evading.invulnerable());
        const AsylumDemonPlayerHit dodged = applyAsylumDemonAttackToPlayer(
            e.boss, evading, first_swing, 20.0f / 190.0f);
        BCHECK(dodged.mapped && dodged.result == HitResult::Ignored && dodged.applied == 0.0f);
        CharacterController exposed;
        exposed.setStart(player_at, face_boss, &player_collision);
        const AsylumDemonPlayerHit received = applyAsylumDemonAttackToPlayer(
            e.boss, exposed, first_swing, 20.0f / 190.0f);
        BCHECK(received.mapped && received.incoming >= 1.0f && received.applied > 0.0f &&
               exposed.health() < 100.0f);
        BCHECK(exposed.damage(1000.0f) && exposed.state() == CharacterState::Dead);
        exposed.setStart(home, inst.yaw, &player_collision);
        BCHECK(exposed.state() == CharacterState::Idle && exposed.health() == 100.0f);
        BCHECK(!applyAsylumDemonAttackToPlayer(e.boss, exposed, first_swing,
                                               std::numeric_limits<float>::infinity()).mapped);

        const dsf::CharAttack* attack3000 = e.boss.attackOfSwing(first_swing);
        const float incoming3000 = received.incoming;
        e.boss.stopAttacks();
        e.boss.setAttacksEnabled(true);
        BCHECK(e.boss.playClip(3008, false, 0.0f));
        const TaeAttackDriver::Window* window3008 = nullptr;
        for (int i = 0; i < 240 && e.boss.activeAttacks(&window3008) == 0; i++) {
            e.anim.update(Encounter::kDt);
            e.anim.evaluate();
            BossMoveInput move;
            e.last = updateAsylumDemonAfterAnimation(e.boss, &col, move);
        }
        BCHECK(e.boss.activeAttacks(&window3008) > 0 && window3008 && window3008->swing >= 0);
        if (window3008 && window3008->swing >= 0) {
            CharacterController heavy_hit;
            heavy_hit.setStart(player_at, face_boss, &player_collision);
            const dsf::CharAttack* attack3008 = e.boss.attackOfSwing(window3008->swing);
            const AsylumDemonPlayerHit heavy = applyAsylumDemonAttackToPlayer(
                e.boss, heavy_hit, window3008->swing, 20.0f / 190.0f);
            BCHECK(attack3008 && heavy.mapped &&
                   attack3008->ref_id==223212 && attack3008->atk_phys==275 &&
                   // Zero source defense still retains the native kernel's 10% floor reduction.
                   std::fabs(heavy.incoming - 275.0f*0.9f*(20.0f/190.0f)) < 1e-4f &&
                   heavy.applied > 0.0f);
            printf("boss damage adapter: clip 3000 AtkParam phys %u -> %.2f HP; clip 3008 AtkParam phys %u -> %.2f HP\n",
                   attack3000 ? attack3000->atk_phys : 0, incoming3000,
                   attack3008 ? attack3008->atk_phys : 0, heavy.incoming);
        }
    }
    e.boss.stopAttacks();
    e.boss.setAttacksEnabled(false);

    BCHECK(!applyPlayerDamageToAsylumDemon(controller, e.boss, 13.0f) &&
           std::fabs(controller.hp() - 800.0f) < 1e-4f);
    BCHECK(resetAsylumDemonAfterPlayerDeath(controller, e.boss, e.world, home, inst.yaw, false, standby));
    BCHECK(controller.state() == AsylumDemonState::Idle && controller.hp() == AsylumDemonController::kMaxHp &&
           length(e.boss.feet() - home) < 1e-4f && e.boss.clipState().anim_id == 0 && e.boss.attacksEnabled());
    BCHECK(resetAsylumDemonAfterPlayerDeath(controller, e.boss, e.world, home, inst.yaw, true, standby));
    BCHECK(controller.state() == AsylumDemonState::Standby && controller.hp() == AsylumDemonController::kMaxHp &&
           length(e.boss.feet() - standby) < 1e-4f && e.boss.clipState().anim_id == 9000 &&
           !e.boss.attacksEnabled() && !e.combat.enabled(e.boss.combatant()));
    BCHECK(resetAsylumDemonAfterPlayerDeath(controller, e.boss, e.world, home, inst.yaw, false, standby));
    BCHECK(!applyPlayerDamageToAsylumDemon(controller, e.boss, 812.0f));
    BCHECK(applyPlayerDamageToAsylumDemon(controller, e.boss, 1.0f) && !e.boss.attacksEnabled());
    for (int i = 0; i < 1800 && !progression.flag(16); i++) frame();
    BCHECK(controller.state() == AsylumDemonState::Defeated && progression.flag(16) &&
           e.boss.clipState().anim_id == 2250);
    controller.reset(progression.flag(16));
    BCHECK(controller.state() == AsylumDemonState::Defeated && controller.hp() == 0.0f &&
           !enterAsylumDemonEncounter(controller, e.boss, e.world) &&
           !resetAsylumDemonAfterPlayerDeath(controller, e.boss, e.world, home, inst.yaw, false, standby));
    e.stop();
    BCHECK(e.world.count() == 0 && !e.boss.active());
    printf("boss runtime: shared main wiring passed spawn/trigger/standby/drop/combat/reset/death/victory/release\n");
}

}  // namespace

void runBossTests(const char* baseline_map, const char* gameplay_map, int* checks, int* failures) {
    test_swing_channels();
    test_body_parts_and_substeps();
    if (gameplay_map) {
        // The old-format assertion belongs to the baseline asset root. The current gameplay root
        // intentionally carries combat data for c2500 and must not be treated as a legacy fixture.
        if (baseline_map) test_file_without_optional_combat_sections(baseline_map);
        test_real_boss(gameplay_map);
    }
    *checks += g_checks;
    *failures += g_failures;
}
