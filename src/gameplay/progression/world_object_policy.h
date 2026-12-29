#pragma once

#include <cmath>
#include <cstring>
#include "progression_state.h"
#include "world_interaction_source_tables.h"

namespace ds::gameplay {

// Eligibility and persistent transactions only. DoorSystem, AnimationSystem and
// CharacterController retain ownership of the actual object/player actions.
struct WorldObjectPolicy {
    // The effect a map's script keeps on a player who stands where a one-way door opens from (ObjActParam type 2).
    static constexpr uint32_t kOpenSideEffect = 4150;
    enum class Result : uint8_t { Ready, Locked, OtherSide, AlreadyOpen, EventOwned, Unsupported, Capacity };

    static const world_source::Object* object(uint32_t map, const char* part) {
        if (!part) return nullptr;
        for (const auto& o : world_source::kObjects)
            if (o.map == map && !std::strcmp(o.part, part)) return &o;
        return nullptr;
    }

    // Where the one who pulls the door stands, in the space of its model; nullptr: it opens from one side only.
    static const world_source::PullSide* pullSide(const world_source::Object& o) {
        for (const auto& s : world_source::kPullSides)
            if (s.map == o.map && s.entity == o.entity) return &s;
        return nullptr;
    }

    static bool opened(const world_source::Object& o, const ProgressionState& p) {
        return (o.opened_flag && p.flag(o.opened_flag)) || (o.msb_flag && p.flag(o.msb_flag));
    }

    static Result eligible(const world_source::Object& o, const ProgressionState& p, bool open_side = false) {
        if (p.currentMap() != o.map || o.kind == world_source::ObjectKind::Asylum) return Result::Unsupported;
        if (opened(o, p)) return Result::AlreadyOpen;
        if (o.kind != world_source::ObjectKind::Door || o.constructor_disabled) return Result::EventOwned;
        if (!o.opened_flag) return Result::Unsupported;
        if (o.pass_flag && p.flag(o.pass_flag)) return Result::Ready;
        if (o.requirement_type == 0) return Result::Ready;
        if (o.requirement_type == 2 && o.requirement == kOpenSideEffect && !o.alternate_type)
            return open_side ? Result::Ready : Result::OtherSide;
        if (o.requirement_type != 1 || (o.alternate_type != 0 && o.alternate_type != 1))
            return Result::Unsupported; // no invented SpEffect qualification
        return p.has(o.requirement) || (o.alternate_type == 1 && p.has(o.alternate))
            ? Result::Ready : Result::Locked;
    }

    // Prepare before action admission so capacity failure cannot open an
    // unpersistable door. The caller commits only after both animations admit.
    static Result prepare(const world_source::Object& o, const ProgressionState& p, ProgressionState* next, bool open_side = false) {
        const auto admission = eligible(o, p, open_side);
        if (admission != Result::Ready || !next) return admission == Result::Ready ? Result::Capacity : admission;
        ProgressionState candidate = p;
        if (!candidate.setFlag(o.opened_flag) || (o.msb_flag && !candidate.setFlag(o.msb_flag)))
            return Result::Capacity;
        *next = candidate;
        return Result::Ready; // source keys are retained, never consumed here
    }

    static const world_source::Ladder* ladder(uint32_t map, Vec3 foot) {
        const world_source::Ladder* found = nullptr;
        // Association slack, not a controller/collision tolerance. Source MSB
        // roots and NVM bottom floors differ by <=0.25m in the verified maps.
        for (const auto& l : world_source::kLadders) {
            if (l.map != map || !std::isfinite(foot.x) || !std::isfinite(foot.y) || !std::isfinite(foot.z)) continue;
            const float dx = foot.x-l.x, dz = foot.z-l.z;
            if (dx*dx+dz*dz > .5f*.5f || std::fabs(foot.y-l.y) > .5f) continue;
            if (found) return nullptr; // ambiguous source binding fails closed
            found = &l;
        }
        return found;
    }

    static bool ladderRegistered(uint32_t map, Vec3 foot, const ProgressionState& p) {
        const auto* l = ladder(map, foot);
        return l && p.currentMap() == map && (!l->require_flag || p.flag(l->require_flag));
    }

    static const char* reason(Result r) {
        switch (r) {
        case Result::Ready: return "ready";
        case Result::Locked: return "source-key-missing";
        case Result::OtherSide: return "opens-from-the-other-side";
        case Result::AlreadyOpen: return "already-open";
        case Result::EventOwned: return "source-event-owned";
        case Result::Capacity: return "persistent-capacity";
        default: return "unsupported-source-qualifier-or-binding";
        }
    }
};
} // namespace ds::gameplay
