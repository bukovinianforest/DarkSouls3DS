#pragma once
#include "engine/anim/pose.h"
#include "engine/core/finite.h"
#include "engine/nav/navmesh.h"
#include "gameplay/combat/equipment_source_tables.h"

namespace ds::gameplay::parish_gate {
constexpr uint32_t kClosed = 61010610, kGuardComplete = 11010607;
constexpr uint32_t kSideOpen = 11010621;         // the event's own flag: the gate o1201_1001 is up
constexpr uint32_t kSideDown = 3, kSideRaise = 4; // its clips: EndOfAnimation of the closed gate, ForceAnimation on use
constexpr uint32_t kGuard = 6010, kBoar = 1010310;
constexpr int kNavFaces[] = {1130, 1131}; // NVM n1018B1, event 1013100, local faces 80/81.
constexpr float kRaisedHeight = 5.f;
// Minimum and maximum relative Y over all exported o1201_00 keys, including rebound.
constexpr float kLowestOffset = -5.023195f, kHighestOffset = .127562f;
constexpr combat_source::NpcAttack kCrush{5010,400.f,0.f,true,0.f,0.f,0.f,4,999.f,7};
// o1201 FLVER dummies relative to the animated gate bone (runtime Z).
inline const Vec3 kDummies[] = {{-1.36915755f,-.049030304f,-.00373447f},
                             {.00989735f,-.049030304f,-.00373447f},
                             {1.34005094f,-.049030304f,-.00373447f}};

inline bool navPhase(NavMesh& mesh, bool closed) {
    for (int face : kNavFaces) {
        NavPolyInfo p;
        if (!mesh.polyInfo(face, &p) || p.navmesh != 18) return false;
    }
    for (int face : kNavFaces) {
        const unsigned flags = mesh.flags(face);
        mesh.setFlags(face, uint16_t(closed ? flags | kNavFlagDisable : flags & ~kNavFlagDisable));
    }
    return true;
}

// o1201_00 is track 1 under an identity root. The same compressed clip is sampled by the renderer.
inline bool gateHeight(const CharacterData& data, int clip, float t, float& height) {
    if (!ds::isFinite(t) || !data.info || !data.bones || data.info->track_count != 2 || data.bone_count != 2 ||
        data.bones[1].track != 1 || data.bones[1].parent != 0 ||
        std::strcmp(data.bones[1].name, "o1201_00") != 0) return false;
    ClipSample sample;
    if (!sampleClip(data, clip, t, false, &sample)) return false;
    LocalTq local[2];
    sampleLocals(sample, 2, local);
    height = local[1].t[1];
    return ds::isFinite(height);
}

inline bool requestGuard(bool inside, bool closed, bool complete, bool dead) {
    return inside && !closed && !complete && !dead;
}
inline bool canUseLever(bool alive, bool reacting, bool arrived, bool behindGate, bool closing, bool busy) {
    return alive && !reacting && arrived && behindGate && !closing && !busy;
}
inline int boarCommand(bool closed, bool inside, bool wasCommanded) {
    if (!closed) return -1;
    return inside || wasCommanded ? 1 : -1;
}
} // namespace ds::gameplay::parish_gate
