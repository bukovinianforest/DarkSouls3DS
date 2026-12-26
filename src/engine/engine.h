// Umbrella header of the platform-independent engine API: one include for gameplay code, tools
// and tests. It pulls in every public engine header that builds on the host (no
// libctru / citro3d types), so anything reachable from here is host-testable in tests/engine.
//
// Not included on purpose (3DS-only, they pull in <3ds.h> / <citro3d.h>):
//   renderer/renderer.h, renderer/texture_cache.h, renderer/screen_dither_3ds.h,
//   renderer/picascale/picascale_3ds.h,
//   platform/*_3ds.h (blob reader, async writer thread, ndsp audio, linear memory observer).
#pragma once

// core: shared building blocks (no dependencies besides math3d.h)
#include "core/crc32.h"     // CRC-32 of converter containers, compile-time table, thread safe
#include "core/finite.h"    // isFinite / allFinite: finite checks that survive -ffast-math
#include "core/handle.h"    // SlotHandle<Tag> + handle_slots: generational handles for slot-based systems
#include "math3d.h"         // Vec3, Mat4, Frustum, view matrix, AABB distance

// assets: converter file formats and loaders (scene.dsm, collision.dsc, collision.bvh, banks)
#include "assets/dsm_format.h"
#include "assets/scene_file.h"
#include "assets/breakable_file.h"  // breakables.dbk: breakable props, hiding triangle runs, debris tables

// scene: streaming, visibility, draw lists; character instances; doors
#include "scene/character_world.h"
#include "scene/door_system.h"
#include "scene/scene.h"

// animation: skinned characters, pose kernels, the handle-based animation system
#include "anim/animation.h"
#include "anim/character_visibility.h"
#include "anim/character.h"
#include "anim/composite_character.h"
#include "anim/pose.h"

// camera: handle-based cameras; the debug free camera
#include "camera/camera.h"
#include "camera/free_camera.h"

// collision: static map collision queries (grid / BVH broad phase)
#include "collision/collision_query.h"
#include "collision/collision_window.h"  // the tree around one place, for many small questions there
#include "collision/collision_world.h"
#include "collision/sight_mask.h"

// navigation: navmesh, A* queries, ladders, agent movement along paths
#include "nav/agent_motion.h"
#include "nav/ladders.h"
#include "nav/nav_query.h"
#include "nav/navmesh.h"

// combat: hit detection, attack/body volumes, large actors (bosses)
#include "combat/boss_actor.h"
#include "combat/character_volumes.h"
#include "combat/combat_world.h"

// audio: sound bank playback and ambience (the ndsp backend is platform/audio_3ds.h)
#include "audio/ambience_system.h"
#include "audio/sound_places.h"
#include "audio/audio_system.h"

// rendering data that is platform independent (the PICA200 renderer itself is 3DS-only)
#include "renderer/fog_curve.h"
#include "renderer/foliage_sway.h"
#include "renderer/texture_flow.h"
#include "renderer/source_tone.h"
#include "renderer/picascale/picascale_types.h"       // PicaScale profiles, config keys, present mapping
#include "renderer/picascale/dynamic_resolution.h"   // PicaScale dynamic resolution controller

// diagnostics: frame profiler, spatial benchmark, asynchronous text output
#include "platform/async_writer.h"
#include "platform/blob_queue_step.h"  // the order of ThreadedBlobReader's queue pass
#include "platform/io_activity.h"
#include "profiling/profiler.h"
#include "profiling/spatial_benchmark.h"

#include "renderer/stereo_view.h"
