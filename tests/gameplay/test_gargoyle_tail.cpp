// GargoyleTail: the 65 HP NPC part (78 with SpEffect 7003 of its NpcParam row) of EMEVD 11015397 on the tail volumes (partsHitMaskNo 1) of 1010800.
#include <cstdio>
#include "gameplay/boss/gargoyle_tail.h"

using namespace ds::gameplay;
namespace gs = ds::gameplay::bell_gargoyle_source;
static int fails = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++fails; } } while (0)

static int bitOf(uint64_t mask, int skip = 0) {
    for (int i = 0; i < 64; ++i)
        if ((mask >> i) & 1u) { if (!skip--) return i; }
    return -1;
}

int main() {
    const int tail = bitOf(gs::kTailVolumes), tail2 = bitOf(gs::kTailVolumes, 1);
    int other = -1;
    for (int i = 0; i < 64 && other < 0; ++i)
        if (!((gs::kTailVolumes >> i) & 1u)) other = i;
    CHECK(tail >= 0 && tail2 > tail && other >= 0);
    CHECK(gs::kTailPart.health == 65.0f);

    // 65 HP: the part breaks on the hit that reaches <= 0 and not before.
    {
        GargoyleTail t; t.reset(false);
        CHECK(!t.cut() && !t.cutPending() && t.health() == 78.0f);
        CHECK(t.receive(30, tail) == 30.0f);
        CHECK(!t.cutPending() && t.health() == 48.0f);
        CHECK(t.receive(47.5f, tail2) == 47.5f);
        CHECK(!t.cutPending() && t.health() > 0);
        CHECK(t.receive(0.5f, tail) == 0.5f);  // exactly 0
        CHECK(t.cutPending() && !t.cut() && t.health() == 0);
        t.finish();
        CHECK(t.cut() && !t.cutPending());
        // After the cut a tail hit (never delivered: the volumes are masked) only reaches the body.
        CHECK(t.receive(10, tail) == 10.0f && t.cut() && !t.cutPending());
    }
    // One large hit overshoots below 0 and breaks it as well.
    {
        GargoyleTail t; t.reset(false);
        CHECK(t.receive(200, tail) == 200.0f && t.cutPending());
    }
    // Damage on a non-tail volume (or an unknown one) does not touch the part.
    {
        GargoyleTail t; t.reset(false);
        CHECK(t.receive(500, other) == 500.0f);
        CHECK(t.receive(500, -1) == 500.0f);
        CHECK(t.receive(500, 64) == 500.0f);
        CHECK(t.health() == 78.0f && !t.cutPending());
        CHECK(t.receive(-3, tail) == 0 && t.receive(0, tail) == 0 && t.health() == 78.0f);
    }
    // Body damage follows body_damage_correction, part damage damage_correction.
    {
        GargoyleTail t; t.reset(false, PartDamageProfile{65, 2.0f, 0.25f});
        CHECK(t.receive(20, tail) == 5.0f && t.health() == 25.0f);
        CHECK(t.receive(20, other) == 20.0f && t.health() == 25.0f);
        CHECK(t.receive(20, tail) == 5.0f && t.cutPending());
        GargoyleTail source; source.reset(false);
        CHECK(source.receive(8, tail) == 8.0f * gs::kTailPart.body_damage_correction);
    }
    // A reload with the event flag set starts cut: no pending break, no part damage.
    {
        GargoyleTail t; t.reset(true);
        CHECK(t.cut() && !t.cutPending() && t.health() == 0);
        CHECK(t.receive(40, tail) == 40.0f && !t.cutPending());
    }
    if (fails) { std::printf("gargoyle_tail_tests: %d failure(s)\n", fails); return 1; }
    std::puts("gargoyle_tail_tests PASS");
    return 0;
}
