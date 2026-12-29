// Doors and gates: animated MSB objects (converter --object-collision writes them to
// maps/<map>/objs/<model>/<model>.dsa; clip 0 is the opening motion from the closed rest pose) bound to
// the collision part of the same name, which is switched off while the door opens.
//
//   DoorSystem doors;  doors.init(&char_world, &anim, &collision_world, 16);
//   doors.add(handle);                                   // instance created in the CharacterWorld
//   int d = doors.findInteractable(feet, facing);        // nearest closed door in reach, ahead
//   if (d >= 0 && pressed) doors.open(d);
//   per frame, after AnimationSystem::update(): doors.update();
#pragma once

#include <cstdint>

#include "../collision/collision_world.h"
#include "../math3d.h"
#include "character_world.h"

namespace ds {

enum class DoorState : uint8_t { Closed, Opening, Open };

struct DoorConfig {
    float reach = 1.5f;           // metres from the feet to the door's collision box, horizontally
    float max_angle_deg = 60.0f;  // between the facing and the direction to the nearest point of the box
    float pass_fraction = 0.35f;  // of the opening clip, after which the collision part is switched off
    // Doors whose model carries an object action (dsf::CharObjAction, from ObjActParam):
    float stand_clearance = 0.47f;  // stand point at least this far before the panel (capsule radius + margin)
    float action_slack = 0.35f;     // added to the action's valid distance (from the stand point)
};

// How a character opens a door with an object action: walk to `stand`, face along `facing` (the way
// the door swings) and play `player_anim` while the door plays its clip 0 (DoorSystem::open).
struct DoorAction {
    uint32_t player_anim = 0;
    Vec3 stand;
    Vec3 facing;  // unit, horizontal
};

class DoorSystem {
public:
    DoorSystem() = default;
    ~DoorSystem() { shutdown(); }
    DoorSystem(const DoorSystem&) = delete;
    DoorSystem& operator=(const DoorSystem&) = delete;

    // `anim` is the AnimationSystem `world` was initialised with. All three must outlive the door system;
    // `collision` may be nullptr (doors then only animate and are found by their instance position).
    bool init(CharacterWorld* world, AnimationSystem* anim, CollisionWorld* collision, uint32_t capacity,
              const DoorConfig& cfg = DoorConfig());
    void shutdown();

    // Registers a closed door: shows clip 0's first frame and binds the collision part whose name equals
    // the instance name (CharacterWorld::setName). Returns the door index, -1 if full, the handle is
    // invalid or its model has no clip.
    int add(CharHandle h, bool retain_collision = false);
    uint32_t count() const { return count_; }

    DoorState state(int door) const;
    CharHandle handle(int door) const;
    int collisionPart(int door) const;  // -1 if none was found

    // Nearest closed door within reach of `feet`, -1 if none. With an object action: `feet` on the push
    // side of the door, within the action's valid distance (+ slack) of the stand point, `facing`
    // within the action's player angle of the push direction. Otherwise: the collision box within
    // `reach` (horizontally, at a height the box spans) and roughly ahead of `facing` (unit, horizontal).
    int findInteractable(const Vec3& feet, const Vec3& facing) const;
    // The door's object action in world space; false if its model has none (open it without one).
    bool action(int door, DoorAction* out) const;
    // The same for the side `feet` is on: the pull side has its own stand point and player clip.
    bool action(int door, const Vec3& feet, DoorAction* out) const;
    // A door of the source opens from both sides: whoever stands where it swings to pulls it. `stand`: the marker of
    // that side in the model's space. Without a call only the push side is offered. False if the model has no action.
    bool setPullSide(int door, const Vec3& stand, uint32_t player_anim);
    bool pushSide(int door, const Vec3& feet) const;  // true: `feet` is on the side it is pushed from
    // How far `feet` is from the stand point of the closest shut door it would pull (1e9: none).
    float pullDistance(const Vec3& feet) const;
    // Starts the opening clip (instant: jumps to its last frame and switches the collision off now).
    bool open(int door, bool instant = false);
    // Source event opening. Selects an exported original animation ID; collision
    // remains solid until completion (the event's wait_for_completion boundary).
    // Existing player-operated doors retain their established opening policy.
    bool openSource(int door, uint32_t animation_id, bool instant = false);
    // Back to the closed pose (clip 0's first frame) with the collision part switched on again, at
    // once: the converted door models carry only their opening clip. False if already closed.
    bool close(int door);
    // A map event owns the animation, nav and movement of this registered object.
    // Generic open/close and proximity prompts must not claim it.
    bool claimForEvent(int door);
    uint32_t openAll();  // instant; returns the doors that were closed

    // Advances the state machine from the animation clock: switches the collision part off once the
    // clip passes pass_fraction, Opening -> Open when the clip has finished.
    void update();

private:
    struct Door {
        CharHandle h;
        int part = -1;
        float mn[3] = {}, mx[3] = {};  // collision box (or a 1 m box at the instance position)
        float duration = 0;
        float pass_fraction = 0.35f;
        DoorState st = DoorState::Closed;
        bool has_action = false;
        bool event_owned = false;
        bool retain_collision = false; // source chests keep their original body collision
        uint32_t player_anim = 0;
        float valid_distance = 0, cos_player = 1;
        Vec3 stand, facing;
        bool two_sided = false;
        int16_t open_clip = 0;  // clip of the model that opens it
        uint32_t pull_anim = 0;
        Vec3 pull_stand;
    };
    CharacterWorld* world_ = nullptr;
    AnimationSystem* anim_ = nullptr;
    CollisionWorld* collision_ = nullptr;
    DoorConfig cfg_;
    Door* doors_ = nullptr;
    uint32_t count_ = 0, capacity_ = 0;
};

}  // namespace ds
