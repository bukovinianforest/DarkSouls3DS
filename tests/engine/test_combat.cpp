// Host tests of CombatWorld (melee hits: capsules vs swept blades) and the HITV section of the
// converted knight.
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "engine/anim/character.h"
#include "engine/combat/combat_world.h"
#include "engine/combat/character_volumes.h"
#include "engine/collision/collision_geometry.h"

using namespace ds;

namespace {

int g_checks = 0, g_failures = 0;
#define KCHECK(cond)                                                                 \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

// Targets past the first 64 bits: one hit per swing, and removal clears the upper word.
void test_combat_world_wide() {
    CombatWorld cw;
    KCHECK(cw.init(CombatWorld::kMaxCombatants, 8));
    const int player = cw.add(CombatantDesc{0.32f, 1.65f, 0}, Vec3(0, 0, 0));
    int far = -1;
    for (uint32_t i = 1; i < CombatWorld::kMaxCombatants - 1; i++)
        far = cw.add(CombatantDesc{0.35f, 1.7f, 1}, Vec3(50.0f + float(i), 0, 0));
    const int near = cw.add(CombatantDesc{0.35f, 1.7f, 1}, Vec3(0, 0, -1.2f));
    KCHECK(far == int(CombatWorld::kMaxCombatants) - 2 && near == int(CombatWorld::kMaxCombatants) - 1);
    KCHECK(cw.add(CombatantDesc{0.35f, 1.7f, 1}, Vec3(0, 0, 9)) == -1);
    const Vec3 a0(-0.6f, 1.2f, -0.5f), b0(-0.6f, 1.2f, -1.2f), a1(0.6f, 1.2f, -0.5f), b1(0.6f, 1.2f, -1.2f);
    for (int channel = 0; channel < CombatWorld::kSwingChannels; channel++) {
        const int s = cw.beginSwing(player, channel);
        KCHECK(cw.swingActive(s) && cw.sweep(s, a0, b0, a1, b1, 0.12f) == 1 && cw.sweep(s, a1, b1, a0, b0, 0.12f) == 0);
        HitEvent e[2];
        KCHECK(cw.takeHits(e, 2) == 1 && e[0].attacker == player && e[0].target == near && e[0].swing == s);
        cw.endSwing(s);
    }
    const int s = cw.beginSwing(player);
    KCHECK(cw.sweep(s, a0, b0, a1, b1, 0.12f) == 1);
    HitEvent e[2];
    cw.takeHits(e, 2);
    cw.remove(near);
    const int again = cw.add(CombatantDesc{0.35f, 1.7f, 1}, Vec3(0, 0, -1.2f));
    KCHECK(again == near && cw.sweep(s, a1, b1, a0, b0, 0.12f) == 1);  // the reused slot is a new target
}

// Swings beside the channels of an attacker: a volley of bullets in the air while it strikes on.
void test_combat_world_free_swings() {
    CombatWorld cw;
    KCHECK(cw.init(100, 16));
    const int shooter = cw.add(CombatantDesc{0.35f, 1.7f, 1}, Vec3(0, 0, 5));
    const int other = cw.add(CombatantDesc{0.35f, 1.7f, 1}, Vec3(3, 0, 5));
    for (int i = 0; i < 70; i++) cw.add(CombatantDesc{0.35f, 1.7f, 0}, Vec3(20.0f + float(i), 0, 0));
    const int target = cw.add(CombatantDesc{0.35f, 1.7f, 0}, Vec3(0, 0, 0));
    KCHECK(target > 64);  // the upper word of a target set
    const Vec3 from(0, 1, 2), to(0, 1, 0);
    HitEvent e[16];
    // As many as there are, none of which ends another or a channel's swing; each hits the target once.
    int blade[CombatWorld::kSwingChannels], bolt[CombatWorld::kFreeSwings];
    for (int c = 0; c < CombatWorld::kSwingChannels; c++) blade[c] = cw.beginSwing(shooter, c);
    for (int i = 0; i < CombatWorld::kFreeSwings; i++) {
        bolt[i] = cw.beginFreeSwing(i % 2 ? shooter : other);
        KCHECK(bolt[i] >= 0 && cw.swingActive(bolt[i]));
        for (int k = 0; k < i; k++) KCHECK(bolt[k] != bolt[i]);
    }
    KCHECK(cw.beginFreeSwing(shooter) == -1);
    for (int i = 0; i < CombatWorld::kFreeSwings; i++) {
        KCHECK(cw.sweep(bolt[i], from, from, to, to, 0.1f, 1, i) == 1 && cw.sweep(bolt[i], from, from, to, to, 0.1f, 1, i) == 0);
        KCHECK(cw.takeHits(e, 16) == 1 && e[0].tag == i && e[0].swing == bolt[i] && e[0].target == target);
        KCHECK(e[0].attacker == (i % 2 ? shooter : other));
    }
    for (int c = 0; c < CombatWorld::kSwingChannels; c++)
        KCHECK(cw.swingActive(blade[c]) && cw.sweep(blade[c], from, from, to, to, 0.1f) == 1);
    KCHECK(cw.takeHits(e, 16) == uint32_t(CombatWorld::kSwingChannels) && e[0].tag == -1);
    KCHECK(!cw.reservePair(bolt[1], target) && cw.reservePair(blade[0], target));  // no backstab by an arrow
    cw.releasePair(blade[0], target);
    // A place is free again after endSwing; the id of the one before stays dead.
    cw.endSwing(bolt[7]);
    KCHECK(!cw.swingActive(bolt[7]) && cw.sweep(bolt[7], from, from, to, to, 0.1f) == 0);
    const int next = cw.beginFreeSwing(shooter);
    KCHECK(next >= 0 && next != bolt[7] && !cw.swingActive(bolt[7]) && cw.sweep(next, from, from, to, to, 0.1f) == 1);
    // A new target in the slot of one that left can be hit; the swings of a shooter that left are over.
    cw.remove(target);
    KCHECK(cw.sweep(next, from, from, to, to, 0.1f) == 0);
    KCHECK(cw.add(CombatantDesc{0.35f, 1.7f, 0}, Vec3(0, 0, 0)) == target && cw.sweep(next, from, from, to, to, 0.1f) == 1);
    cw.remove(shooter);
    int left = 0;
    for (int i = 0; i < CombatWorld::kFreeSwings; i++) left += cw.swingActive(bolt[i]);
    KCHECK(!cw.swingActive(next) && left == CombatWorld::kFreeSwings / 2 && cw.beginFreeSwing(other) >= 0);
    cw.takeHits(e, 16);
    // Who can be hit follows what happens to a combatant: off, on again, gone.
    const int s = cw.beginSwing(other);
    cw.setEnabled(target, false);
    KCHECK(cw.sweep(s, from, from, to, to, 0.1f) == 0);
    cw.setEnabled(target, true);
    KCHECK(cw.sweep(s, from, from, to, to, 0.1f) == 1);
    KCHECK(cw.init(8, 8) && cw.beginFreeSwing(0) == -1 && !cw.swingActive(bolt[0]));
    printf("combat: %d swings beside the channels, one hit each, with the tag of their sweep\n", CombatWorld::kFreeSwings);
}

// Bodies without parts: every sweep must report exactly the hits of a brute-force narrow phase
// (same substep poses, same closest-approach test), also for targets at the edge of reach.
// Guards the conservative broad phase for capsule-only targets.
void test_combat_world_capsule_broad_phase() {
    uint32_t seed = 12345;
    auto rnd = [&seed](float lo, float hi) {
        seed = seed * 1664525u + 1013904223u;
        return lo + (hi - lo) * float(seed >> 8) * (1.0f / 16777216.0f);
    };
    int mismatches = 0, hits = 0, edge_cases = 0;
    for (int round = 0; round < 300; round++) {
        CombatWorld cw;
        KCHECK(cw.init(CombatWorld::kMaxCombatants, CombatWorld::kMaxCombatants));
        const int attacker = cw.add(CombatantDesc{0.4f, 1.8f, 0}, Vec3(0, 0, 0));
        const float radius = rnd(0.0f, 2.0f);
        const int substeps = 1 + int(rnd(0.0f, 7.999f));
        const Vec3 a0(rnd(-6, 6), rnd(-1, 4), rnd(-6, 6)), b0 = a0 + Vec3(rnd(-2, 2), rnd(-2, 2), rnd(-2, 2));
        const Vec3 a1 = a0 + Vec3(rnd(-4, 4), rnd(-1, 1), rnd(-4, 4)), b1 = a1 + Vec3(rnd(-2, 2), rnd(-2, 2), rnd(-2, 2));
        struct Target { int id; CombatantDesc desc; Vec3 feet; };
        std::vector<Target> targets;
        for (int i = 0; i < 60; i++) {
            const float body_radius = rnd(0.2f, 1.5f);
            const CombatantDesc desc{body_radius, 2.0f * body_radius + rnd(0.0f, 4.0f), 1};
            Vec3 feet(rnd(-14, 14), rnd(-4, 4), rnd(-14, 14));
            if (i % 3 == 0) {
                // Place the capsule axis at the edge of reach from the final blade pose's midpoint.
                const Vec3 c = (a1 + b1) * 0.5f;
                const float edge = radius + desc.radius + rnd(-1e-4f, 1e-4f);
                const float angle = rnd(0.0f, 6.2831853f);
                feet = Vec3(c.x + edge * std::cos(angle), c.y - desc.radius - rnd(0.0f, desc.height - 2 * desc.radius),
                            c.z + edge * std::sin(angle));
                edge_cases++;
            }
            const int id = cw.add(desc, feet);
            if (id >= 0) targets.push_back({id, desc, feet});
        }
        const int s = cw.beginSwing(attacker, 0);
        KCHECK(s >= 0);
        const uint32_t added = cw.sweep(s, a0, b0, a1, b1, radius, substeps);
        HitEvent events[CombatWorld::kMaxCombatants];
        const uint32_t n = cw.takeHits(events, CombatWorld::kMaxCombatants);
        KCHECK(n == added);
        // Reference: the narrow phase of sweepImpl for a capsule-only target, without any broad phase.
        uint32_t expected = 0;
        for (const Target& t : targets) {
            const Vec3 p(t.feet.x, t.feet.y + t.desc.radius, t.feet.z);
            const Vec3 q(t.feet.x, t.feet.y + t.desc.height - t.desc.radius, t.feet.z);
            bool hit = false;
            Vec3 point;
            for (int k = 1; k <= substeps && !hit; k++) {
                const float u = float(k) / float(substeps);
                const Vec3 a = a0 + (a1 - a0) * u, b = b0 + (b1 - b0) * u;
                Vec3 cb, ct;
                const float reach = radius + t.desc.radius;
                if (geom::closestSegSeg(a, b, p, q, &cb, &ct) > reach * reach) continue;
                hit = true;
                point = (cb + ct) * 0.5f;
            }
            if (!hit) continue;
            const HitEvent* e = nullptr;
            for (uint32_t i = 0; i < n; i++)
                if (events[i].target == t.id) e = &events[i];
            if (!e || e->part != -1 || std::memcmp(&e->point, &point, sizeof(point)) != 0) mismatches++;
            expected++;
        }
        if (expected != n) mismatches++;
        hits += int(n);
    }
    KCHECK(mismatches == 0);
    KCHECK(hits > 50 && edge_cases > 1000);  // the rounds exercise both hits and the reach boundary
}

void test_combat_world() {
    CombatWorld cw;
    KCHECK(!cw.init(0) && !cw.init(CombatWorld::kMaxCombatants + 1) && cw.init(8, 4));
    KCHECK(cw.add(CombatantDesc{0.0f, 1.7f, 0}, Vec3(0, 0, 0)) == -1);   // no radius
    KCHECK(cw.add(CombatantDesc{0.5f, 0.8f, 0}, Vec3(0, 0, 0)) == -1);   // shorter than its caps
    const int player = cw.add(CombatantDesc{0.32f, 1.65f, 0}, Vec3(0, 0, 0));
    const int ally = cw.add(CombatantDesc{0.35f, 1.7f, 0}, Vec3(1, 0, 0));
    const int a = cw.add(CombatantDesc{0.35f, 1.7f, 1}, Vec3(0, 0, -1.2f));
    const int b = cw.add(CombatantDesc{0.35f, 1.7f, 1}, Vec3(5, 0, 0));
    KCHECK(player >= 0 && ally >= 0 && a >= 0 && b >= 0 && cw.valid(a));
    // a blade at chest height in front of the player reaches target a, not the ally beside
    const int s = cw.beginSwing(player);
    KCHECK(cw.swingActive(s) && !cw.swingActive(s + 128));  // channel 1
    const Vec3 a0(-0.6f, 1.2f, -0.5f), b0(-0.6f, 1.2f, -1.2f), a1(0.6f, 1.2f, -0.5f), b1(0.6f, 1.2f, -1.2f);
    KCHECK(cw.sweep(s, a0, b0, a0, b0, 0.12f) == 0);           // still beside it
    KCHECK(cw.sweep(s, a0, b0, a1, b1, 0.12f) == 1);           // swung across it
    HitEvent e[4];
    KCHECK(cw.takeHits(e, 4) == 1 && e[0].attacker == player && e[0].target == a && e[0].swing == s);
    KCHECK(std::fabs(e[0].point.y - 1.2f) < 0.05f && e[0].point.z < -0.5f);
    KCHECK(cw.sweep(s, a1, b1, a0, b0, 0.12f) == 0);           // once per swing
    // a fast blade passing through between two frames is caught by the sub-steps
    const int s2 = cw.beginSwing(player);
    KCHECK(!cw.swingActive(s) && cw.swingActive(s2));
    KCHECK(cw.sweep(s2, Vec3(-3, 1.0f, -1.2f), Vec3(-3, 1.6f, -1.2f), Vec3(3, 1.0f, -1.2f), Vec3(3, 1.0f, -1.2f), 0.1f) == 1);
    cw.takeHits(e, 4);
    // disabled (dead) targets are not hit; teams are respected; ended swings do nothing
    const int s3 = cw.beginSwing(player);
    cw.setEnabled(a, false);
    KCHECK(!cw.enabled(a) && cw.sweep(s3, a0, b0, a1, b1, 0.12f) == 0);
    KCHECK(cw.sweep(s3, Vec3(0.5f, 1, 0.3f), Vec3(1.5f, 1, 0.3f), Vec3(0.5f, 1, -0.3f), Vec3(1.5f, 1, -0.3f), 0.2f) == 0);  // the ally
    cw.setEnabled(a, true);
    cw.endSwing(s3);
    KCHECK(cw.sweep(s3, a0, b0, a1, b1, 0.12f) == 0);
    // targets of the enemy team hit the player's team
    const int s4 = cw.beginSwing(b);
    cw.setPosition(b, Vec3(0.8f, 0, 0));
    // the blade at x = 0.5 reaches the player (0.5 <= 0.2 + 0.32) and the ally at x = 1 (0.5 <= 0.2 + 0.35)
    KCHECK(cw.sweep(s4, Vec3(0.5f, 1, -0.6f), Vec3(0.5f, 1, 0.6f), Vec3(0.5f, 1, -0.6f), Vec3(0.5f, 1, 0.6f), 0.2f) == 2);
    KCHECK(cw.takeHits(e, 4) == 2 && e[0].attacker == b);
    // a full queue drops and counts
    cw.setPosition(b, Vec3(5, 0, 0));
    for (int i = 0; i < 6; i++) {
        const int sw = cw.beginSwing(player);
        cw.sweep(sw, a0, b0, a1, b1, 0.12f);
    }
    KCHECK(cw.dropped() == 2 && cw.takeHits(e, 4) == 4 && cw.takeHits(e, 4) == 0);
    cw.remove(a);
    KCHECK(!cw.valid(a) && cw.beginSwing(a) == -1);
    cw.shutdown();
    KCHECK(!cw.initialized());
    printf("combat: capsule vs swept blade, once per swing, sub-steps, disabled, teams, queue overflow\n");
}

// The converted knight carries its blade (HITV) on the right weapon bone; damaged records are refused.
// The knight's guard clips on the converted model (it faces +z): 1 holds the shield (L_Weapon) before
// the chest, where 100 ends and from where 110 knocks it aside; idle keeps it low at the side (83, the
// first guess, put it on the back). The death (6065) ends with the head on the floor.
void test_real_guard_clips(const CharacterData& c) {
    auto bone = [&](const char* name) {
        for (uint32_t b = 0; b < c.bone_count; b++)
            if (!strncmp(c.bones[b].name, name, sizeof(c.bones[b].name))) return int(b);
        return -1;
    };
    auto anim = [&](uint32_t id) {
        for (uint32_t i = 0; i < c.anim_count; i++)
            if (c.anims[i].id == id) return int(i);
        return -1;
    };
    const int shield = bone("L_Weapon"), spine = bone("Spine"), head = bone("Head");
    const int idle = anim(0), hold = anim(1), raise = anim(100), broken = anim(110), death = anim(6065);
    KCHECK(shield >= 0 && spine >= 0 && head >= 0 && idle >= 0 && hold >= 0 && raise >= 0 && broken >= 0 && death >= 0);
    if (shield < 0 || spine < 0 || head < 0 || idle < 0 || hold < 0 || raise < 0 || broken < 0 || death < 0) return;
    std::vector<Mat34> model(c.bone_count), skin(c.bone_count);
    struct P { float x, y, z; };
    auto at = [&](int a, float t, int b) {
        evaluatePose(c, a, std::fmin(t, c.anims[a].duration - 0.0001f), model.data(), skin.data());
        return P{model[b].m[0][3], model[b].m[1][3], model[b].m[2][3]};
    };
    auto ahead = [&](int a, float t) { return at(a, t, shield).z - at(a, t, spine).z; };  // shield before the spine
    float worst_hold = 1e9f;
    for (int k = 0; k <= 8; k++) worst_hold = std::fmin(worst_hold, ahead(hold, c.anims[hold].duration * k / 8));
    const P up = at(hold, 0, shield), low = at(idle, 0, shield);
    KCHECK(worst_hold > 0.2f && up.y > 1.0f);
    KCHECK(ahead(idle, 0) < 0.15f && low.y < 0.95f);
    const P end = at(raise, c.anims[raise].duration, shield);
    KCHECK(std::fabs(end.x - up.x) + std::fabs(end.y - up.y) + std::fabs(end.z - up.z) < 0.08f);
    float least = 1e9f;
    for (int k = 0; k <= 8; k++) least = std::fmin(least, ahead(broken, c.anims[broken].duration * k / 8));
    KCHECK(ahead(broken, 0) > 0.2f && least < 0.0f);
    KCHECK(at(death, c.anims[death].duration, head).y < 0.3f);
    printf("combat real: c0000 guard holds the shield %.2f m before the spine at %.2f m (idle %.2f m), death head %.2f m\n",
           worst_hold, up.y, low.y, at(death, c.anims[death].duration, head).y);
}

#include "test_combat_timing.inc"

void test_real_blade(const std::string& map) {
    const std::string path = map + "/chars/c0000/c0000.dsa";
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) {
        printf("combat real: skipped (no c0000)\n");
        return;
    }
    std::vector<uint8_t> file;
    fseek(f, 0, SEEK_END);
    file.resize(size_t(ftell(f)));
    fseek(f, 0, SEEK_SET);
    const bool read_ok = fread(file.data(), 1, file.size(), f) == file.size();
    fclose(f);
    KCHECK(read_ok);
    std::vector<uint8_t> copy = file;
    CharacterData c;
    KCHECK(parseCharacter(copy.data(), uint32_t(copy.size()), &c) == LoadError::None);
    // Combined equipment has multiple weapon volumes. Select the original Broadsword by
    // source mesh name instead of assuming it is the only weapon in the whole character.
    const dsf::CharHitVolume* blade=nullptr;
    for(uint32_t i=0;i<c.hit_volume_count;++i)
        if(!strncmp(c.hit_volumes[i].name,"WP_A_0204",9)) {KCHECK(!blade);blade=&c.hit_volumes[i];}
    KCHECK(blade);
    if(!blade)return;
    const dsf::CharHitVolume& hv = *blade;
    const float len = std::sqrt((hv.a[0] - hv.b[0]) * (hv.a[0] - hv.b[0]) + (hv.a[1] - hv.b[1]) * (hv.a[1] - hv.b[1]) +
                                (hv.a[2] - hv.b[2]) * (hv.a[2] - hv.b[2]));
    KCHECK(!strncmp(c.bones[hv.bone].name, "R_Weapon", 8) && len > 0.6f && len < 0.75f && hv.radius > 0.05f);
    KCHECK(!strncmp(hv.name, "WP_A_0204", 9));
    // the knight's light attack carries its attack window (TAE type 1) from the a23 group's TAE
    int light = -1;
    for (uint32_t i = 0; i < c.anim_count; i++)
        if (c.anims[i].id == 233000) light = int(i);
    KCHECK(light < 0);  // the weapon classes' clips live in packs of their own (wp_a23.dsa) since the weapon system
    {
        const std::string pack = std::string(path).substr(0, std::string(path).rfind('/')) + "/wp_a23.dsa";
        CharacterData w;
        KCHECK(loadCharacter(pack.c_str(), &w) == LoadError::None);
        CharacterData& c = w;
        for (uint32_t i = 0; i < c.anim_count; i++)
            if (c.anims[i].id == 233000) light = int(i);
        KCHECK(light >= 0);
        if (light < 0) return;
        int windows = 0;
        for (uint32_t k = 0; k < c.anims[light].event_count; k++) {
            const dsf::TaeEvent& e = c.events[c.anims[light].first_event + k];
            if (e.type == 1) windows += std::fabs(e.start - 0.533f) < 0.02f && std::fabs(e.end - 0.667f) < 0.02f;
        }
        KCHECK(windows == 1);
        freeCharacter(&w);
    }
    test_real_guard_clips(c);
    dsf::FileHeader h;
    memcpy(&h, file.data(), sizeof(h));
    uint32_t off = 0;
    for (uint32_t i = 0; i < h.section_count; i++) {
        dsf::SectionEntry s;
        memcpy(&s, &file[sizeof(h) + i * sizeof(s)], sizeof(s));
        if (s.type == dsf::kSecCharHitVolumes) off = s.offset;
    }
    KCHECK(off != 0);
    std::vector<uint8_t> bad = file;
    uint16_t big = 0xFFF;
    memcpy(&bad[off], &big, 2);
    uint32_t crc = crc32(bad.data() + sizeof(h), h.meta_end - uint32_t(sizeof(h)));
    memcpy(bad.data() + offsetof(dsf::FileHeader, meta_crc32), &crc, 4);
    CharacterData x;
    KCHECK(parseCharacter(bad.data(), uint32_t(bad.size()), &x) == LoadError::BadReference);
    auto badFloat = [&](size_t field, float value) {
        std::vector<uint8_t> malformed = file;
        memcpy(&malformed[field], &value, sizeof(value));
        const uint32_t sum = crc32(malformed.data() + sizeof(h), h.meta_end - uint32_t(sizeof(h)));
        memcpy(&malformed[offsetof(dsf::FileHeader, meta_crc32)], &sum, 4);
        return parseCharacter(malformed.data(), uint32_t(malformed.size()), &x);
    };
    KCHECK(badFloat(off + offsetof(dsf::CharHitVolume, radius), NAN) == LoadError::BadReference);
    KCHECK(badFloat(off + offsetof(dsf::CharHitVolume, radius), INFINITY) == LoadError::BadReference);
    KCHECK(badFloat(off + offsetof(dsf::CharHitVolume, a), -INFINITY) == LoadError::BadReference);
    printf("combat real: c0000 blade on R_Weapon (%.2f m), light attack window from a23.tae, HITV checks\n", len);
}

}  // namespace

void runCombatTests(const char* gameplay_map, int* checks, int* failures) {
    test_combat_world();
    test_combat_world_wide();
    test_combat_world_free_swings();
    test_combat_world_capsule_broad_phase();
    test_npc_window_timing();
    if (gameplay_map) test_real_blade(gameplay_map);
    *checks += g_checks;
    *failures += g_failures;
}
