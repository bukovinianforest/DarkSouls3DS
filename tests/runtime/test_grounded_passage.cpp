// The walk through a wall of fog (gameplay/core/grounded_action_passage.h) over one vertical step, up or down, in a corridor built
// in memory. The steps CharacterController::move takes must not end the walk, a higher one up must refuse it before it starts, and
// off a deeper ledge it is refused as well or ends on supported ground (the capsule slides over the edge a little further down).
#include "gameplay/core/grounded_action_passage.h"
#include "../engine/collision_test_util.h"
#include <cstdio>
#include <cstdlib>
using namespace ds;
using namespace ds::gameplay;
#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d REQUIRE %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
namespace {
constexpr uint32_t kClip = 7410;
constexpr float kSeconds = 3.3333333f, kWalk = 2.8f;
using End = GroundedActionPassage::End;
using Refusal = GroundedActionPassage::Refusal;
struct Result { bool started = false; Refusal refusal = Refusal::None; int sample = -1; End end = End::None; Vec3 feet; float above = 0; };

// From z = 1.2 to z = -1.6 through a wall at z = 0. The floor goes from 0 to `step` at z = `edge`.
// `stop`: the action is called off inside the wall, and the walker must be put back before it.
Result walk(float step, float edge, bool stop = false) {
    coltest::TestWorld t;
    t.part_flags = {0, dsf::kCollPartObject};
    t.box(Vec3(-3, -3, edge), Vec3(3, 0, 4));
    t.box(Vec3(-3, -3, -4), Vec3(3, step, edge));
    t.box(Vec3(-2, -1, -.1f), Vec3(2, 3, .1f), 1);
    t.finish();
    CollisionWorld world;
    REQUIRE(world.init(&t.data));
    CollisionQuery query;
    REQUIRE(query.init(&world));
    const ObjectBarrierSource wall = {1, "part1", {-2, -1, -.1f}, {2, 3, .1f}, 12};
    ObjectBarriers barriers;
    REQUIRE(barriers.bind(world, &wall, 1));
    PlayerCollisionLayers layers;
    REQUIRE(layers.bind(&t.data, 0));
    EngineWorldCollision ordinary;
    REQUIRE(ordinary.bind(&query));
    LineActionSource source{};
    source.entity = 1, source.clip = kClip;
    source.basis[0] = source.basis[4] = source.basis[8] = 1;
    source.origin[2] = 1.2f;
    for (int k = 0; k < 3; k++) source.minimum[k] = -1, source.maximum[k] = 1;
    source.line_a[0] = -1, source.line_b[0] = 1;
    source.face[2] = -4;
    source.endpoint_angle = 2.0944f, source.endpoint_distance_squared = 2.25f, source.segment_distance = 1.5f;
    source.parallel_epsilon = 1e-6f, source.outside_facing_angle = .5236f;
    source.collision_end = source.gravity_end = source.body_end = kSeconds;
    GroundedActionPassage passage;
    REQUIRE(passage.bind(source, barriers, world, query, layers));
    CharacterController player;
    player.setStart(Vec3(0, 0, 1.2f), 0, &ordinary);
    for (int i = 0; i < 30; i++) player.update({}, 0, 1.f / 60, &ordinary);
    REQUIRE(player.grounded());
    CharacterController::ActionClip clip;
    clip.clip_id = kClip, clip.duration = kSeconds, clip.count = 51;
    for (int i = 0; i < clip.count; i++) clip.distance[i] = kWalk * float(i) / float(clip.count - 1);
    Result r;
    r.started = passage.begin(player, clip, true, ordinary);
    r.refusal = passage.refusal();
    r.sample = passage.refusalSample();
    for (int i = 0; i < 260 && passage.active(); i++) {  // as GameRuntime::updatePlayer: asked before and after the movement
        if (stop && player.position().z < .2f) REQUIRE(player.cancelAction(kClip));
        r.end = passage.synchronize(player, ordinary);
        if (!passage.active()) break;
        player.update({}, 0, 1.f / 60, passage.exempt() ? &passage.collision() : &ordinary);
        SurfaceHit under;
        if (ordinary.ground(player.position() + Vec3(0, .04f, 0), 2, &under)) r.above = std::fmax(r.above, player.position().y - under.point.y);
        r.end = passage.synchronize(player, ordinary);
    }
    r.feet = player.position();
    passage.clear();
    barriers.clear();
    query.shutdown();
    world.shutdown();
    return r;
}
}  // namespace

int main() {
    const MovementSettings s;
    bool good = true;
    for (float edge : {.5f, .2f, 0.f, -.3f, -.8f})  // before the wall, in it and behind it
        for (float step : {.15f, .21f, .27f, .29f, .33f, .36f, -.15f, -.21f, -.27f, -.31f, -.35f, -.39f, -.47f, -.6f}) {
            const Result r = walk(step, edge);
            const bool through = r.started && r.end == End::Finished && r.feet.z < -1.5f && std::fabs(r.feet.y - step) < .02f;
            const bool ok = step > s.step_height ? !r.started : step >= -s.step_down ? through : !r.started || through || (edge < 0 && r.end == End::Recovered);
            std::printf("edge %4.1f step %5.2f: started=%d refusal=%d at %d end=%d feet=(%.2f %.3f %.2f) at most %.2f above the floor  %s\n", double(edge),
                        double(step), r.started, int(r.refusal), r.sample, int(r.end), double(r.feet.x), double(r.feet.y), double(r.feet.z), double(r.above),
                        ok ? "ok" : "WRONG");
            good = good && ok;
        }
    for (float edge : {.5f, .45f, .2f})
        for (float step : {.27f, -.21f, -.27f, -.35f, -.39f}) {
            const Result r = walk(step, edge, true);
            const bool ok = r.started && r.end == End::Recovered && r.feet.z > .42f && r.feet.z < 1.2f;
            std::printf("edge %4.2f step %5.2f, called off in the wall: started=%d end=%d feet=(%.2f %.3f %.2f)  %s\n", double(edge), double(step), r.started,
                        int(r.end), double(r.feet.x), double(r.feet.y), double(r.feet.z), ok ? "ok" : "WRONG");
            good = good && ok;
        }
    REQUIRE(good);
    std::puts("grounded passage: PASS");
}
