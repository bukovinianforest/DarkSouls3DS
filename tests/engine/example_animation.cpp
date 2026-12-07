// Minimal use of the public animation API, as a gameplay module would do it. Runs on the PC with
// the synthetic test character (no game data):  anim_example
#include <cstdio>

#include "anim_test_util.h"
#include "engine/anim/animation.h"

using namespace ds;

int main() {
    animtest::SyntheticCharacter character;  // in the game: loadCharacter("…/c2500.dsa", &data)

    AnimationSystem anim;
    anim.init();
    int model = anim.registerModel(&character.data);
    int walk = anim.findClip(model, 100);  // original animation ids
    int attack = anim.findClip(model, 200);

    AnimHandle a = anim.create(model);
    AnimHandle b = anim.create(model);
    anim.play(a, walk);                                                    // loops (clip default)
    anim.play(b, walk, AnimPlayParams{AnimLoop::Loop, 1.5f, 0.4f, 0.0f});  // own speed and phase

    for (int frame = 0; frame < 45; frame++) {
        if (frame == 20) anim.play(a, attack, AnimPlayParams{AnimLoop::Once, 1.0f, 0.0f, 0.15f});  // crossfade
        // per frame: visibility/size from the scene, then clocks, then poses
        anim.setLodInput(b, true, 20.0f);  // small on screen: pose every 2nd frame, clock every frame
        anim.update(1.0f / 30.0f);
        anim.evaluate();

        AnimEvent ev[16];
        while (uint32_t n = anim.takeEvents(ev, 16))
            for (uint32_t i = 0; i < n; i++) {
                const AnimEvent& e = ev[i];
                const char* kind = e.kind == AnimEventKind::Begin ? "begin" : e.kind == AnimEventKind::End ? "end"
                                 : e.kind == AnimEventKind::ClipLooped ? "looped" : "finished";
                printf("frame %2d  %s  clip %u  %-8s type %-3u [%.3f, %.3f)%s\n", frame, e.instance == a ? "a" : "b",
                       e.clip_id, kind, e.type, e.start, e.end, (e.flags & kAnimEvInterrupted) ? " interrupted" : "");
            }
        if (frame == 44) {
            Mat34 hand;
            if (anim.boneModelTransform(a, 2, &hand))
                printf("bone 2 of a at (%.3f %.3f %.3f), clip finished: %d\n", hand.m[0][3], hand.m[1][3], hand.m[2][3],
                       int(anim.finished(a)));
        }
    }
    anim.destroy(a);  // a stale handle is safe to use: every call fails or returns defaults
    printf("a valid after destroy: %d, state %d\n", int(anim.valid(a)), int(anim.state(a)));
    return 0;
}
