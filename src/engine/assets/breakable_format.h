// Binary layout of the breakables sidecar maps/<map>/breakables.dbk: breakable props, the triangle
// runs that hide them in scene.dsm, and the debris model / piece tables. Mirrored in
// tools/asset_converter/dsconv/formats.py (BREAKABLE_*), documented in docs/ENGINE_API.md.
// Little-endian, tightly packed. After the 40-byte header the sections follow in this order:
// records, runs, debris models, debris pieces. payload_crc32 covers every byte after the header.
#pragma once

#include <cstdint>

#include "dsm_format.h"

namespace dsf {

constexpr uint32_t kBreakableMagic = fourcc('D', 'B', 'K', '1');
constexpr uint16_t kBreakableVersion = 1;
constexpr uint16_t kNoDebrisModel = 0xFFFF;  // BreakableRecord::debris_model: nothing to spawn
constexpr uint32_t kNoCollPart = 0xFFFFFFFFu;  // BreakableRecord::coll_part: the prop has no collision part

struct BreakableHeader {
    uint32_t magic;
    uint16_t version;
    uint16_t map;               // world map id: 1001 = m10_01, 1002 = m10_02, 1801 = m18_01
    uint32_t record_count;
    uint32_t run_count;
    uint32_t model_count;
    uint32_t piece_count;
    uint32_t scene_meta_crc32;  // FileHeader::meta_crc32 of the scene.dsm the runs were built against
    uint32_t collision_crc32;   // FileHeader::meta_crc32 of the collision.dsc (as collision_meta_crc)
    uint32_t table_hash;        // CRC-32 over each record's entity_id (i32) and model (u16), in order
    uint32_t payload_crc32;     // CRC-32 (zlib) of every byte after this header
};
static_assert(sizeof(BreakableHeader) == 40, "BreakableHeader layout");

enum BreakableFlags : uint8_t { kBrkPlayerCollide = 1, kBrkChrHit = 2, kBrkCamHit = 4 };
constexpr uint8_t kBrkKnownFlags = kBrkPlayerCollide | kBrkChrHit | kBrkCamHit;

struct BreakableRecord {
    int32_t entity_id;
    uint16_t model;
    uint16_t debris_model;      // index into the debris models, or kNoDebrisModel
    uint32_t coll_part;         // part index in collision.dsc, or kNoCollPart
    uint32_t sound_event;
    int16_t hp;
    uint8_t defense;
    uint8_t flags;              // BreakableFlags
    uint32_t first_run;         // [first_run, first_run + run_count) in the run table
    uint32_t run_count;         // 0 is valid: a prop with nothing to hide
    float position[3];
    float rotation[4];          // quaternion x, y, z, w
    float box_center[3];        // object-local
    float box_half[3];
};
static_assert(sizeof(BreakableRecord) == 80, "BreakableRecord layout");

struct BreakableRun {
    uint32_t cell;
    uint32_t batch;             // index into the scene's batch table
    uint32_t first_index;       // in indices, from the start of the batch's index data
    uint16_t index_count;       // multiple of 3
    uint16_t breakable;         // owning record
};
static_assert(sizeof(BreakableRun) == 16, "BreakableRun layout");

struct DebrisModel {
    uint16_t model;
    uint16_t piece_count;
    uint32_t first_piece;       // [first_piece, first_piece + piece_count) in the piece table
    uint32_t pack_offset;
    uint32_t pack_bytes;
    uint32_t texture_count;
};
static_assert(sizeof(DebrisModel) == 20, "DebrisModel layout");

struct DebrisPiece {
    uint16_t bone;
    uint8_t fixed;
    uint8_t reserved;
    float centre[3];
    float radius;
    float mass;
};
static_assert(sizeof(DebrisPiece) == 24, "DebrisPiece layout");

}  // namespace dsf
