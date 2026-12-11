#include <cstdio>
#include <cstdlib>

#include "gameplay/progression/firelink_lift.h"

using namespace ds;
using namespace ds::gameplay::firelink_lift;
namespace src = ds::gameplay::firelink_lift_source;

static int g_fail = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); g_fail++; } } while (0)

// feet at the middle of region index i (0..3 = 1022000..1022003), 0.1 above its base
static Vec3 in(int i) { const auto& r = src::kRegions[i]; return Vec3{r.x, r.y + 0.1f, r.z}; }
static const Vec3 kAway{50.0f, 0.0f, 50.0f};

static Machine armed(bool a_bottom) { Machine m; m.restore(true, a_bottom); return m; }

// full success path of a trigger: request, driver write, clip
static Command fire(Machine& m, const Vec3& f) {
    Command r = m.update(f, true, false, false);
    CHECK(r.flagRequest() && r.clip == -1);
    return m.update(f, true, false, true);
}

static void test_restore_poses() {
    Machine m;
    Command c = m.restore(false, false);
    CHECK(c.stop_pose && c.pose_end_clip == 0 && m.phase() == Phase::Unarmed);
    c = m.restore(true, false);
    CHECK(!c.stop_pose && c.pose_end_clip == 11 && m.phase() == Phase::Armed && !m.aBottom());
    c = m.restore(true, true);
    CHECK(c.pose_end_clip == 12 && m.phase() == Phase::Armed && m.aBottom() && m.activated());
}

static void test_first_activation_only_from_top_a() {
    Machine m; m.restore(false, false);
    for (int i = 0; i < 3; i++) {
        Command c = m.update(in(i), true, false, false);
        CHECK(c.clip == -1 && !c.flagRequest() && m.phase() == Phase::Unarmed);
    }
}

static void test_first_activation_protocol() {
    // success
    Machine m; m.restore(false, false);
    Command c = m.update(in(3), true, false, false);
    CHECK(c.clip == -1 && c.set_activated && c.set_a_bottom == 1);
    CHECK(m.phase() == Phase::Unarmed && !m.activated());
    c = m.update(in(3), true, false, true);
    CHECK(c.clip == 0 && !c.flagRequest() && m.phase() == Phase::Riding && m.clip() == 0);
    CHECK(m.activated() && m.aBottom());
    // failure: repeated while inside
    Machine f; f.restore(false, false);
    f.update(in(3), true, false, false);
    c = f.update(in(3), true, false, false);
    CHECK(c.set_activated && c.set_a_bottom == 1 && c.clip == -1 && f.phase() == Phase::Unarmed);
    c = f.update(in(3), true, false, false);
    CHECK(c.set_activated);
    // cancel: left without a write
    c = f.update(kAway, true, false, false);
    CHECK(!c.flagRequest() && c.clip == -1 && !f.requestPending() && f.phase() == Phase::Unarmed);
    // a late flags_written without a pending request is ignored
    c = f.update(kAway, true, false, true);
    CHECK(c.clip == -1 && f.phase() == Phase::Unarmed);
}

static void test_four_triggers() {
    { Machine m = armed(false); Command r = m.update(in(0), true, false, false);
      CHECK(r.clip == -1 && r.set_a_bottom == 1 && !r.set_activated);
      Command c = m.update(in(0), true, false, true);
      CHECK(c.clip == 2 && m.phase() == Phase::Riding && m.aBottom()); }
    { Machine m = armed(false); Command c = fire(m, in(3));
      CHECK(c.clip == 2 && m.aBottom()); }
    { Machine m = armed(true); Command r = m.update(in(1), true, false, false);
      CHECK(r.clip == -1 && r.set_a_bottom == 0 && !r.set_activated);
      Command c = m.update(in(1), true, false, true);
      CHECK(c.clip == 1 && !m.aBottom() && m.phase() == Phase::Riding); }
    { Machine m = armed(true); Command c = fire(m, in(2));
      CHECK(c.clip == 1 && !m.aBottom()); }
    // wrong flag/region pairs do nothing
    { Machine m = armed(false); CHECK(!m.update(in(1), true, false, false).flagRequest());
      CHECK(!m.update(in(2), true, false, false).flagRequest()); }
    { Machine m = armed(true); CHECK(!m.update(in(0), true, false, false).flagRequest());
      CHECK(!m.update(in(3), true, false, false).flagRequest()); }
}

static void test_armed_failure_and_cancel() {
    Machine m = armed(true);
    m.update(in(1), true, false, false);
    Command c = m.update(in(1), true, false, false);
    CHECK(c.set_a_bottom == 0 && m.phase() == Phase::Armed && m.aBottom());
    c = m.update(kAway, true, false, false);
    CHECK(!c.flagRequest() && !m.requestPending() && m.phase() == Phase::Armed && m.aBottom());
    // absent player drops a pending request too
    m.update(in(1), true, false, false);
    c = m.update(in(1), false, false, false);
    CHECK(!c.flagRequest() && !m.requestPending());
}

static void test_rearm_needs_leaving() {
    // clip 2 (A down) arrives at the bottom of shaft A (1022001): stay -> WaitLeave, leave -> clip 22
    Machine m = armed(false); fire(m, in(0));
    CHECK(!m.update(in(1), true, false, false).flagRequest() && m.phase() == Phase::Riding);
    Command c = m.update(in(1), true, true, false);
    CHECK(c.clip == -1 && m.phase() == Phase::WaitLeave);
    c = m.update(in(1), true, false, false);
    CHECK(c.clip == -1 && m.phase() == Phase::WaitLeave);
    c = m.update(in(0), true, false, false);   // 1022000 is not an arrival region for clip 2: still outside 1022001/2
    CHECK(c.clip == 22 && m.phase() == Phase::Plates);
    CHECK(m.update(kAway, true, false, false).clip == -1);
    c = m.update(kAway, true, true, false);
    CHECK(c.clip == -1 && m.phase() == Phase::Armed && m.aBottom());
    // clip 0 also ends in 1022001/1022002 -> 22; clip 1 ends in 1022000/1022003 -> 21
    Machine f; f.restore(false, false); fire(f, in(3));
    f.update(kAway, true, true, false);
    CHECK(f.update(in(2), true, false, false).clip == -1 && f.phase() == Phase::WaitLeave);
    CHECK(f.update(kAway, true, false, false).clip == 22);
    Machine u = armed(true); fire(u, in(1));
    u.update(kAway, true, true, false);
    CHECK(u.update(in(3), true, false, false).clip == -1 && u.phase() == Phase::WaitLeave);
    CHECK(u.update(in(0), true, false, false).clip == -1);
    CHECK(u.update(kAway, true, false, false).clip == 21 && u.phase() == Phase::Plates);
    // after the plates clip ends the lift is armed again with the flipped flag
    u.update(kAway, true, true, false);
    CHECK(u.phase() == Phase::Armed && !u.aBottom());
}

static void test_flag_write_failure_keeps_state() {
    Machine m = armed(false);
    for (int i = 0; i < 5; i++) {
        Command c = m.update(in(0), true, false, false);
        CHECK(c.flagRequest() && c.clip == -1);
        CHECK(m.phase() == Phase::Armed && !m.aBottom() && m.activated());
    }
}

static void test_absent_player_triggers_nothing() {
    Machine a = armed(false);
    CHECK(!a.update(in(0), false, false, false).flagRequest());
    Machine u; u.restore(false, false);
    CHECK(!u.update(in(3), false, false, false).flagRequest());
    Machine w = armed(false); fire(w, in(0)); w.update(in(1), true, true, false);
    CHECK(w.update(kAway, false, false, false).clip == -1 && w.phase() == Phase::WaitLeave);
    Vec3 nan{__builtin_nanf(""), 0.0f, 0.0f};
    CHECK(!a.update(nan, true, false, false).flagRequest());
    CHECK(w.update(nan, true, false, false).clip == -1 && w.phase() == Phase::WaitLeave);
}

static void test_region_base_anchor() {
    const auto& r = src::kRegions[3];
    CHECK(insideRegion(r, Vec3{r.x, 28.27f, r.z}));
    CHECK(!insideRegion(r, Vec3{r.x, 28.22f, r.z}));
    CHECK(insideRegion(r, Vec3{r.x, 28.75f, r.z}));
    CHECK(!insideRegion(r, Vec3{r.x, 28.76f, r.z}));
    CHECK(!insideRegion(r, Vec3{r.x + 0.61f, 28.5f, r.z}));
    CHECK(!insideRegion(r, Vec3{r.x, 28.5f, r.z - 0.61f}));
}

static void test_restore_cancels_pending_request() {
    Machine m = armed(false);
    CHECK(m.update(in(0), true, false, false).flagRequest() && m.requestPending());
    m.restore(true, true);
    CHECK(!m.requestPending());
    Command c = m.update(in(0), true, false, true);
    CHECK(c.clip == -1 && !c.flagRequest() && m.phase() == Phase::Armed && m.aBottom() && m.activated());
    // restore to the unactivated state: a stale write must not start the first ride
    Machine u; u.restore(false, false);
    CHECK(u.update(in(3), true, false, false).flagRequest());
    u.restore(false, false);
    c = u.update(in(3), true, false, true);
    CHECK(c.clip == -1 && u.phase() == Phase::Unarmed && !u.activated() && !u.aBottom());
}

static void test_stray_inputs_are_ignored() {
    Machine m = armed(false); fire(m, in(0));  // Riding, clip 2
    Command c = m.update(kAway, true, false, true);
    CHECK(c.clip == -1 && !c.flagRequest() && m.phase() == Phase::Riding && m.clip() == 2);
    m.update(in(1), true, true, false);  // WaitLeave
    c = m.update(in(1), true, false, true);
    CHECK(c.clip == -1 && m.phase() == Phase::WaitLeave);
    c = m.update(kAway, true, false, false);  // Plates (clip 22)
    CHECK(c.clip == 22 && m.phase() == Phase::Plates);
    c = m.update(kAway, true, false, true);
    CHECK(c.clip == -1 && m.phase() == Phase::Plates && m.clip() == 2);
    // clip_finished does nothing in Unarmed, Armed and WaitLeave
    Machine u; u.restore(false, false);
    CHECK(u.update(kAway, true, true, false).clip == -1 && u.phase() == Phase::Unarmed);
    Machine a = armed(true);
    CHECK(a.update(kAway, true, true, false).clip == -1 && a.phase() == Phase::Armed);
    Machine w = armed(false); fire(w, in(0)); w.update(in(1), true, true, false);
    CHECK(w.update(in(1), true, true, false).clip == -1 && w.phase() == Phase::WaitLeave);
}

int main() {
    test_restore_poses();
    test_first_activation_only_from_top_a();
    test_first_activation_protocol();
    test_four_triggers();
    test_armed_failure_and_cancel();
    test_rearm_needs_leaving();
    test_flag_write_failure_keeps_state();
    test_absent_player_triggers_nothing();
    test_region_base_anchor();
    test_restore_cancels_pending_request();
    test_stray_inputs_are_ignored();
    if (g_fail) { std::printf("%d failures\n", g_fail); return 1; }
    std::printf("firelink_lift_machine_tests: PASS\n");
    return 0;
}
