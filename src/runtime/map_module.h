#pragma once
#include <cstddef>
#include <cstdint>
#include <new>
#include "engine/scene/character_world.h"
#include "engine/math3d.h"
namespace ds { class Renderer; }
namespace ds::app { struct Config; }
namespace ds::ui { class DualScreenUI; struct UIAction; }
namespace ds::gameplay {
class CharacterController;
class CombatInputBuffer;
class ProgressionState;
class ThirdPersonCamera;
class WorldCollision;
}
namespace ds::runtime {
class GameRuntime;
class MapManager;
class MapSession;
class PersistentSession;
struct RuntimeFrame;

// Gameplay that belongs to one map: its scripted events, NPCs, encounters and
// map-to-map travel. GameRuntime calls these hooks at fixed points of a map
// session and of each frame and never names a map itself; MapModuleSlot::bind
// (maps/map_module_registry.cpp) chooses the module for a world_maps identity.
// A map without a hand-written module gets ScriptedModule, which runs its original event script.
//
// Every hook runs on the main thread. The base versions do nothing, so a
// module overrides only the points its map needs.
class MapModule {
public:
    virtual ~MapModule() = default;
    virtual const char* name() const { return "none"; }

    // Map session, in call order.
    // Required gameplay collision bindings, after BVH/filter setup and before placement.
    // False uses the existing map activation failure/rollback path.
    virtual bool prepareCollision(GameRuntime&) { return true; }
    // After active collision filters, before the first player/camera placement.
    virtual bool prepareCamera(GameRuntime&) { return true; }
    virtual void beforeActorsLoad(GameRuntime&) {}      // progression that the actor loader reads
    virtual void actorsLoaded(GameRuntime&) {}          // actors exist; saved defeats are applied
    virtual void worldObjectsRestored(GameRuntime&) {}  // saved door/chest states are applied
    // Staged map entry. Change only `next`; false rejects the activation.
    virtual bool enterMap(GameRuntime&, gameplay::ProgressionState& next) { (void)next; return true; }
    virtual void activated(GameRuntime&) {}             // entry committed and saved
    virtual void actorsReset(GameRuntime&) {}           // actors restored after respawn or bonfire rest
    virtual void playerRespawned(GameRuntime& rt) { actorsReset(rt); } // after death, in the same map
    // An object residency unit (actor_residency.h) has just placed its instance: pose it now, before
    // the animation update samples it or a frame draws it (map placement and gameplay updates).
    virtual void residencyObjectsPlaced(GameRuntime&) {}
    // Audio start: the MSB sound entity of the track this visit may need first (music_<entity>.dsb), 0 for none.
    virtual int32_t firstMusic(GameRuntime&) { return 0; }
    virtual void shutdown(GameRuntime&) {}              // before map resources are released

    // Gameplay frame, in call order. Hooks taking RuntimeFrame may consume input in it.
    virtual bool uiAction(GameRuntime&, const ds::ui::UIAction&) { return false; } // true: consumed
    virtual void uiInput(GameRuntime&, RuntimeFrame&) {}          // menu keys while the UI updates
    virtual void interaction(GameRuntime&, RuntimeFrame&) {}      // map interactions (A button)
    // The ladder at `foot` can be climbed; `registered`: the core runtime's own tables say so.
    virtual bool ladderOpen(GameRuntime&, const Vec3& /*foot*/, bool registered) { return registered; }
    // The map's script says the player stands on the side a one-way door opens from.
    virtual bool atOpenSide(GameRuntime&) { return false; }
    virtual void beforeNpcUpdate(GameRuntime&, RuntimeFrame&) {}  // unpaused, before NPC AI
    // unpaused, once per frame after the step count is known and before the player's fixed steps and
    // before anything reads the player position: move moving platforms and carry the rider (dt = steps * 1/60)
    virtual void beforePlayerSteps(GameRuntime&, RuntimeFrame&, float /*dt*/) {}
    virtual void afterBossUpdate(GameRuntime&, RuntimeFrame&) {}  // unpaused, after boss movement
    virtual void afterGameplayFrame(GameRuntime&, const Vec3& /*previous_position*/) {} // not during cinematics
    virtual void prepareVisuals(GameRuntime&, RuntimeFrame&) {}    // presentation state after gameplay, before drawing
    // The instance of an object by its MSB name, for the scenes that move it; invalid: the map has none.
    virtual CharHandle objectNamed(GameRuntime&, const char* /*part*/) { return {}; }
    virtual void afterFrame(GameRuntime&) {}                      // every frame, after core transitions
    virtual void cinematicFrame(GameRuntime&, float /*dt*/) {}    // instead of the gameplay hooks while a source cinematic plays

protected:
    // The runtime services available to a map module (defined in game_runtime.h).
    static ds::app::Config& config(GameRuntime&);
    static MapSession& session(GameRuntime&);
    static PersistentSession& persistentSession(GameRuntime&);
    static gameplay::CharacterController& playerCharacter(GameRuntime&);
    static gameplay::ThirdPersonCamera& followCamera(GameRuntime&);
    static ds::ui::DualScreenUI& dualScreen(GameRuntime&);
    static bool uiReady(const GameRuntime&);
    static bool gamePaused(const GameRuntime&);
    static const gameplay::WorldCollision& collision(const GameRuntime&);
    static gameplay::CombatInputBuffer& combatInput(GameRuntime&);
    static bool playerUsingItem(const GameRuntime&);
    static uint32_t frameNumber(const GameRuntime&);
    static MapManager* mapManager(GameRuntime&);
    static Renderer& renderer(GameRuntime&);  // a model loaded during play (the Bell Gargoyle's tail)
    static uint32_t respawnEntity(const GameRuntime&);
    static void saveProgression(GameRuntime&, bool force);
    static void improvedEquipment(GameRuntime&);  // GameRuntime::equipmentImproved
    static bool sendPlayer(GameRuntime&, uint32_t map, const Vec3& position, float yaw, uint32_t scene=0);
    static void setRespawnPoint(GameRuntime&, uint32_t entity);
    static bool beginCrowTransfer(GameRuntime&, bool arrival);
    static bool beginCrowScene(GameRuntime&, uint32_t scene);
    static bool beginStoryScene(GameRuntime&, uint32_t scene);
};

// Owns the module of one map session in fixed storage: binding allocates nothing.
class MapModuleSlot {
public:
    static constexpr size_t kStorageBytes = 128;
    MapModuleSlot() = default;
    ~MapModuleSlot() { reset(); }
    MapModuleSlot(const MapModuleSlot&) = delete;
    MapModuleSlot& operator=(const MapModuleSlot&) = delete;
    // Binds the module registered for `map_id`. An unregistered map binds none.
    void bind(uint32_t map_id);
    void reset() {
        if (module_) module_->~MapModule();
        module_ = nullptr;
        bound_ = false;
    }
    bool bound() const { return bound_; }
    // The bound module, or one whose hooks do nothing.
    MapModule& get() { return module_ ? *module_ : none_; }
private:
    template <class T> void emplace() {
        static_assert(sizeof(T) <= kStorageBytes, "raise MapModuleSlot::kStorageBytes");
        static_assert(alignof(T) <= alignof(std::max_align_t), "over-aligned map module");
        module_ = new (storage_) T();
    }
    alignas(std::max_align_t) unsigned char storage_[kStorageBytes];
    MapModule* module_ = nullptr;
    MapModule none_;
    bool bound_ = false;
};
} // namespace ds::runtime
