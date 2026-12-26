// Loading and validation of scene.dsm / collision.dsc. Platform independent (stdio only) so the
// same code runs in the host tests under AddressSanitizer.
#pragma once

#include <cstdint>
#include <cstdio>

#include "../core/crc32.h"
#include "dsm_format.h"

namespace ds {

enum class LoadError {
    None,
    FileNotFound,
    ReadFailed,
    OutOfMemory,
    BadMagic,
    BadVersion,
    Truncated,
    BadSectionTable,
    CrcMismatch,
    MissingSection,
    BadReference,
    BadBlob,
    Format,  // parts that do not fit together (e.g. CompositeCharacter: another skeleton)
};

const char* loadErrorString(LoadError e);

// crc32() lives in core/crc32.h (included above).

// Parsed scene metadata. Owns one heap buffer holding [0, meta_end) of the file; all pointers
// below point into it. Cell blobs (vertex/index data) are streamed separately.
struct SceneData {
    uint8_t* meta = nullptr;
    uint32_t meta_size = 0;
    uint32_t file_size = 0;

    const dsf::MapInfo* info = nullptr;
    const dsf::TextureEntry* textures = nullptr;
    uint32_t texture_count = 0;
    const dsf::Material* materials = nullptr;
    uint32_t material_count = 0;
    const dsf::EnvLight* envs = nullptr;
    uint32_t env_count = 0;
    const dsf::Cell* cells = nullptr;
    uint32_t cell_count = 0;
    const uint16_t* texrefs = nullptr;
    uint32_t texref_count = 0;
    const dsf::Chunk* chunks = nullptr;
    uint32_t chunk_count = 0;
    const dsf::Batch* batches = nullptr;
    uint32_t batch_count = 0;
    const dsf::Part* parts = nullptr;
    uint32_t part_count = 0;
    const dsf::SceneContext* contexts = nullptr;
    uint32_t context_count = 0;
    const uint32_t* chunk_contexts = nullptr; // bitset per chunk, zero = active map
    const dsf::Entity* entities = nullptr;
    uint32_t entity_count = 0;
};

// Validates header, section table, CRC and every cross reference (textures, chunks, batches,
// blob ranges). On success `out` owns `buffer` (allocated with malloc); on failure the caller frees it.
LoadError parseScene(uint8_t* buffer, uint32_t meta_size, uint32_t file_size, SceneData* out);
LoadError loadScene(const char* path, SceneData* out);
void freeScene(SceneData* scene);

// Bounded, read-only spawn preflight when another map owns the normal heap.
// Checks the container/table/metadata CRC and the selected records. Full scene
// cross-reference validation remains mandatory when loading the destination.
struct SceneSpawnProbe {
    dsf::MapInfo info{};
    dsf::Entity entity{};
    bool found = false;
};
LoadError readSceneSpawn(const char* path, int32_t entity_id, SceneSpawnProbe* out);

// Validates one cell blob (lod 0 or 1) after it was read: optional CRC and every 16-bit index < vertex_count.
LoadError validateCellBlob(const SceneData& scene, uint32_t cell, int lod, const uint8_t* blob, uint32_t size,
                           bool check_crc);

// Reads `size` bytes at `offset` into dst. Shared by scene and collision loading.
LoadError readAt(FILE* f, uint32_t offset, void* dst, uint32_t size);
// True when both files open and hold the same bytes (compared in small stack chunks, no allocation).
bool sameFileContents(const char* a, const char* b);

// Parsed collision file (fully resident).
struct CollisionData {
    uint8_t* data = nullptr;
    uint32_t size = 0;
    const dsf::CollisionInfo* info = nullptr;
    const float* vertices = nullptr;            // xyz triplets
    uint32_t vertex_count = 0;
    const dsf::CollTriangle* triangles = nullptr;
    uint32_t triangle_count = 0;
    const dsf::CollPart* parts = nullptr;
    uint32_t part_count = 0;
    const uint32_t* grid_offsets = nullptr;     // grid_nx * grid_nz + 1
    const uint32_t* grid_indices = nullptr;
    uint32_t grid_index_count = 0;
    const float* nav_vertices = nullptr;
    uint32_t nav_vertex_count = 0;
    const dsf::NavTriangle* nav_triangles = nullptr;
    uint32_t nav_triangle_count = 0;
};

LoadError parseCollision(uint8_t* buffer, uint32_t size, CollisionData* out);

// Bounding volume hierarchy over the collision triangles (collision.bvh, written by the converter).
struct CollisionBvh {
    uint8_t* data = nullptr;
    uint32_t size = 0;
    const dsf::BvhHeader* header = nullptr;
    const dsf::BvhNode* nodes = nullptr;
    uint32_t node_count = 0;
    const uint32_t* triangles = nullptr;  // triangle indices in leaf order (each exactly once)
    uint32_t triangle_count = 0;
};

// Validates structure (tree shape, ranges, every triangle exactly once) and binding to `collision`
// (triangle count, meta CRC; a BVH built for other collision data is rejected with BadReference)
// and checks that every triangle lies inside its leaf's bounds.
LoadError parseCollisionBvh(uint8_t* buffer, uint32_t size, const CollisionData& collision, CollisionBvh* out);
LoadError loadCollisionBvh(const char* path, const CollisionData& collision, CollisionBvh* out);
void freeCollisionBvh(CollisionBvh* b);
LoadError loadCollision(const char* path, CollisionData* out);
// Gives back the memory of the file's XZ grid once a BVH does its work (CollisionWorld::useBvh, CollisionQuery with the
// BVH broad phase): what lies behind it moves down and the block shrinks. Every pointer into the data changes; the header
// keeps the file's own size and checksum. Returns the bytes freed, 0 if there is no grid (any more).
uint32_t dropCollisionGrid(CollisionData* c);
void freeCollision(CollisionData* c);

// Sound bank (sounds.dsb). Initially owns the whole file; audio backends copy `adpcm` to wherever
// their hardware reads samples from. Metadata can remain resident without the uploaded samples.
struct SoundBankData {
    uint8_t* data = nullptr;
    uint32_t size = 0;
    const dsf::SoundInfo* info = nullptr;
    const dsf::SoundEvent* events = nullptr;
    uint32_t event_count = 0;
    const dsf::SoundVariant* variants = nullptr;
    uint32_t variant_count = 0;
    const dsf::SoundSample* samples = nullptr;
    uint32_t sample_count = 0;
    const uint8_t* adpcm = nullptr;  // SDAT
    uint32_t adpcm_size = 0;
};

// Validates counts, event order, variant and sample references, sample ranges inside SDAT and that
// each sample's initial predictor matches its first frame.
LoadError parseSoundBank(uint8_t* buffer, uint32_t size, SoundBankData* out);
LoadError loadSoundBank(const char* path, SoundBankData* out);
// Metadata-only bank (an overlay whose samples are read straight into a backend's block): the file's
// prefix up to SDAT. soundBankMetaBytes() reads the header and section table from the first `size`
// bytes and returns the bytes parseSoundBankMeta() needs (SDAT's offset); 0 if the table is not in
// `size` yet or the file is not a bank whose SDAT is its last section. parseSoundBankMeta() validates
// and binds SINF, SEVT, SVAR and SSMP like parseSoundBank and only locates SDAT (*sdat_offset,
// *sdat_bytes, in the file); the sample ranges are checked against SDAT's size, the samples'
// predictors cannot be (no data). `out` views `data` (4-byte aligned; the caller keeps it alive):
// out->data and out->adpcm are null, out->adpcm_size is SDAT's size. The metadata CRC covers SDAT, so
// it is checked separately once SDAT has been read: soundBankCrcMatches(prefix, prefix_size, sdat, n).
//
// loadSoundBankMeta() reads that prefix of a file into an owned buffer (freeSoundBank), for a bank whose samples are
// read while playing (kSoundBankStreamed; audio/sample_cache.h).
LoadError loadSoundBankMeta(const char* path, SoundBankData* out, uint32_t* sdat_offset);
uint32_t soundBankMetaBytes(const uint8_t* data, uint32_t size);
LoadError parseSoundBankMeta(const uint8_t* data, uint32_t size, SoundBankData* out, uint32_t* sdat_offset,
                             uint32_t* sdat_bytes);
bool soundBankCrcMatches(const uint8_t* prefix, uint32_t prefix_size, const uint8_t* sdat, uint32_t sdat_bytes);
// After a backend has made an independent sample copy, discard the owned CPU SDAT tail while
// retaining/rebasing all metadata views. Returns the bytes released (0: unchanged, including a
// failed realloc or a layout whose metadata follows SDAT). No backend may still borrow `adpcm`.
// Afterwards adpcm/adpcm_size are empty; a new upload requires loading the bank again.
uint32_t discardSoundBankSamples(SoundBankData* b);
void freeSoundBank(SoundBankData* b);

// Ambience (ambience.dsb): only the metadata is read; the streams' blocks stay in the file and are
// read while playing (from `path`).
struct AmbienceData {
    uint8_t* meta = nullptr;
    uint32_t meta_size = 0;
    uint32_t file_size = 0;
    char path[192] = {};
    const dsf::AmbienceInfo* info = nullptr;
    const dsf::AmbientEmitter* emitters = nullptr;
    uint32_t emitter_count = 0;
    const dsf::AmbientStream* streams = nullptr;
    uint32_t stream_count = 0;
    const dsf::AmbientContext* contexts = nullptr;
    uint32_t context_count = 0;
    const int32_t* entities = nullptr;  // per emitter, or null
    const dsf::AmbientPlace* places = nullptr;
    uint32_t place_count = 0;
};

// Validates counts, emitter shapes and references, and that each stream's blocks and contexts lie
// inside the file (`file_size`) and the context table.
LoadError parseAmbience(uint8_t* meta, uint32_t meta_size, uint32_t file_size, AmbienceData* out);
LoadError loadAmbience(const char* path, AmbienceData* out);
void freeAmbience(AmbienceData* a);

}  // namespace ds
