// Binary formats produced by tools/asset_converter and consumed by the runtime.
// Mirrored in tools/asset_converter/dsconv/formats.py; layout documented in docs/FORMAT.md.
// All values are little-endian (the ARM11 is little-endian), all sections are 4-byte aligned.
#pragma once

#include <cstdint>

namespace dsf {

constexpr uint32_t fourcc(char a, char b, char c, char d) {
    return uint32_t(uint8_t(a)) | (uint32_t(uint8_t(b)) << 8) | (uint32_t(uint8_t(c)) << 16) |
           (uint32_t(uint8_t(d)) << 24);
}

constexpr uint32_t kSceneMagic = fourcc('D', 'S', 'M', '1');
constexpr uint32_t kCollisionMagic = fourcc('D', 'S', 'C', '1');
constexpr uint32_t kCutsceneCameraMagic = fourcc('D', 'C', 'C', '1');
constexpr uint32_t kCutsceneActorMagic = fourcc('D', 'C', 'A', '1');
constexpr uint32_t kCutsceneSoundMagic = fourcc('D', 'C', 'S', '1');
constexpr uint16_t kSceneVersion = 2;
constexpr uint16_t kContextSceneVersion = 3;
constexpr uint16_t kCollisionVersion = 2;
constexpr uint16_t kCutsceneCameraVersion = 1;
constexpr uint16_t kCutsceneActorVersion = 1;
constexpr uint16_t kCutsceneSoundVersion = 1;
constexpr uint16_t kNoTexture = 0xFFFF;

// Common to both files.
struct FileHeader {
    uint32_t magic;
    uint16_t version;
    uint16_t header_size;          // sizeof(FileHeader)
    uint32_t file_size;            // must equal the real file size
    uint32_t section_count;
    uint32_t section_table_offset; // == header_size
    uint32_t meta_end;             // end of the section payloads; streamed blobs follow
    uint32_t meta_crc32;           // CRC-32 (zlib) of bytes [header_size, meta_end)
    uint32_t flags;
};
static_assert(sizeof(FileHeader) == 32, "FileHeader layout");

// Raw SIBCAM camera-track export (maps/<map>/cutscene_180101.dcc). It intentionally preserves
// source cut-local ticks, Euler transforms, and FOV keys; no global timeline or world transform is
// implied. Python writer: tools/asset_converter/dsconv/cutscene_camera.py.
struct CutsceneCameraHeader {
    uint32_t magic;
    uint16_t version;
    uint16_t header_size;
    uint32_t file_size;
    uint32_t track_count;
    uint32_t payload_crc32;
    uint32_t reserved;
};
static_assert(sizeof(CutsceneCameraHeader) == 24, "CutsceneCameraHeader layout");
struct CutsceneCameraTrack {
    uint32_t track_id;             // original cut number, e.g. 10 for cut0010
    int32_t clip_start, clip_end;  // SIBCAM source ticks; not global seconds
    uint32_t transform_count, fov_count;
    uint32_t transform_offset, fov_offset;
    uint32_t flags;
};
static_assert(sizeof(CutsceneCameraTrack) == 32, "CutsceneCameraTrack layout");
struct CutsceneCameraTransform {
    int32_t time;
    float position[3];
    float position_diff_prev[3];
    float rotation[3];
    float rotation_diff_prev[3];
    float scale[3];
};
static_assert(sizeof(CutsceneCameraTransform) == 64, "CutsceneCameraTransform layout");
struct CutsceneCameraFov {
    int32_t time;
    float fov, tangent_in, tangent_out;
};

// Optional REMO actor sidecar (`cutscene_180101.dca`). The HKX root is world-space; pose entries
// are per-bone armature/model-space TRS. Runtime resolves names against the ordinary DSA skeleton.
// Entity ID zero is reserved for source Player root c0000_0000 and binds to the active avatar.
struct CutsceneActorHeader {
    uint32_t magic;
    uint16_t version;
    uint16_t header_size;
    uint32_t file_size;
    uint32_t actor_count;
    uint32_t table_offset;
    uint32_t payload_crc32;
    uint32_t flags;
    uint32_t reserved;
};
static_assert(sizeof(CutsceneActorHeader) == 32, "CutsceneActorHeader layout");
struct CutsceneActorTrack {
    uint32_t cut_id;
    uint32_t entity_id;
    int32_t start_tick;
    int32_t end_tick;
    float start_time;
    float end_time;
    uint32_t sample_count;
    uint32_t bone_count;
    uint32_t sample_offset;
    uint32_t bone_offset;
    char root_name[24];
    char model_name[24];
};
static_assert(sizeof(CutsceneActorTrack) == 88, "CutsceneActorTrack layout");
struct CutsceneActorBone {
    char name[24];
    char parent_name[24];
};
static_assert(sizeof(CutsceneActorBone) == 48, "CutsceneActorBone layout");
struct CutsceneActorRootSample {
    float time;
    float position[3];
    float rotation[4];
};
static_assert(sizeof(CutsceneActorRootSample) == 32, "CutsceneActorRootSample layout");
struct CutsceneActorPoseSample {
    float position[3];
    float rotation[4];
    float scale[3];
};
static_assert(sizeof(CutsceneActorPoseSample) == 40, "CutsceneActorPoseSample layout");

// REMO TAE type-128 PlaySound events in cut-local seconds. Audio is currently centered at the
// diagnostic listener; source emitter/group transforms are retained as unresolved work.
struct CutsceneSoundHeader {
    uint32_t magic;
    uint16_t version;
    uint16_t header_size;
    uint32_t file_size;
    uint32_t cue_count;
    uint32_t payload_crc32;
    uint32_t reserved;
};
static_assert(sizeof(CutsceneSoundHeader) == 24, "CutsceneSoundHeader layout");
struct CutsceneSoundCue {
    uint32_t cut_id;
    uint16_t sound_type;
    uint16_t reserved;
    uint32_t sound_id;
    float start_time;
    float end_time;
};
static_assert(sizeof(CutsceneSoundCue) == 20, "CutsceneSoundCue layout");
static_assert(sizeof(CutsceneCameraFov) == 16, "CutsceneCameraFov layout");

struct SectionEntry {
    uint32_t type;
    uint32_t offset;
    uint32_t size;
    uint32_t count;
};
static_assert(sizeof(SectionEntry) == 16, "SectionEntry layout");

// ---------------------------------------------------------------------------------------------
// Scene file (scene.dsm)

enum SceneSection : uint32_t {
    kSecInfo = fourcc('I', 'N', 'F', 'O'),
    kSecTextures = fourcc('T', 'E', 'X', 'T'),
    kSecMaterials = fourcc('M', 'A', 'T', 'L'),
    kSecEnvLights = fourcc('E', 'N', 'V', 'L'),
    kSecCells = fourcc('C', 'E', 'L', 'L'),
    kSecTexRefs = fourcc('T', 'R', 'E', 'F'),
    kSecChunks = fourcc('C', 'H', 'N', 'K'),
    kSecBatches = fourcc('B', 'T', 'C', 'H'),
    kSecParts = fourcc('P', 'A', 'R', 'T'),
    kSecEntities = fourcc('E', 'N', 'T', 'S'),
};

struct MapInfo {
    char map_id[16];
    char quality[16];
    float bounds_min[3];
    float bounds_max[3];
    float cell_size;
    float start_pos[3];
    float start_yaw;               // radians; 0 looks down -Z
    uint32_t default_env;          // index into ENVL
    float fog_color[3];
    float fog_near;
    float fog_far;
    uint32_t total_triangles;      // after conversion
    uint32_t source_triangles;     // before simplification
    float lod1_distance;           // chunks farther than this draw their LOD1 batches
    uint32_t reserved[4];
};
static_assert(sizeof(MapInfo) == 128, "MapInfo layout");

enum TextureKind : uint8_t { kTexDiffuse = 0, kTexLightmap = 1, kTexBuiltin = 2 };
enum TextureFlags : uint8_t { kTexHasAlpha = 1 };

struct TextureEntry {
    char file[32];                 // stem under textures/ (".t3x" appended at runtime)
    uint16_t width;
    uint16_t height;
    uint8_t gpu_format;            // GPU_TEXCOLOR
    uint8_t mip_levels;            // including level 0
    uint8_t flags;                 // TextureFlags
    uint8_t kind;                  // TextureKind
    uint32_t gpu_bytes;            // bytes of texel data incl. mips
    uint32_t reserved;
};
static_assert(sizeof(TextureEntry) == 48, "TextureEntry layout");

enum MaterialType : uint8_t {
    kMatLightmap = 0,              // diffuse(tc0) * (lightmap(tc1) + ambient)
    kMatLightmapBlend2 = 1,        // lerp(diffuse, diffuse2(tc2), vcolor.a) * (lightmap + ambient)
    kMatUnlit = 2,                 // diffuse only (sky, background cards, debug markers)
    kMatLit = 3,                   // diffuse * ambient
    kMatTypeCount = 4,
};
enum BlendMode : uint8_t { kBlendOpaque = 0, kBlendAlphaTest = 1, kBlendAlpha = 2, kBlendAdd = 3 };
enum RenderPass : uint8_t { kPassBackground = 0, kPassOpaque = 1, kPassTransparent = 2, kPassCount = 3 };

struct Material {
    uint16_t tex[3];               // diffuse, lightmap, diffuse2 (kNoTexture if unused)
    uint8_t type;                  // MaterialType
    uint8_t blend;                 // BlendMode
    uint8_t cull;                  // 0 = cull back faces, 1 = two-sided
    uint8_t pass;                  // RenderPass
    uint16_t reserved;
    float lightmap_scale;         // DSM unlit: source RGB gain [0,16], legacy 1; DSA: MTD diffuse (or specular, FORMAT.md) irradiance gain
    char name[32];
};
static_assert(sizeof(Material) == 48, "Material layout");

struct EnvLight {
    int32_t env_id;                // original environment-event id (GI_Env_mAA_BB_<id>)
    float sh[3][4];                // rows R,G,B: ambient = max(0, dot(xyz, n) + w), pre-scaled by 0.5
    float reserved[3];
};
static_assert(sizeof(EnvLight) == 64, "EnvLight layout");

enum CellFlags : uint32_t { kCellAlwaysLoaded = 1, kCellRequiredCoverage = 2 };
// DSM3 adjacent render contexts: active-map display groups and foreign-map
// draw groups never share a namespace. ENVL points to a copied source cube.
struct SceneContext { uint32_t active_groups[4], source_groups[4], env, source_map; };
static_assert(sizeof(SceneContext)==40,"SceneContext layout");

// Each cell has two independently streamed blobs: [0] full detail (LOD0), [1] far LOD (LOD1).
// A blob is [vertices | indices]; batches address it with offsets relative to its start.
struct Cell {
    int16_t gx;
    int16_t gz;
    uint32_t flags;                // CellFlags
    uint32_t blob_offset[2];       // absolute file offsets (16-byte aligned)
    uint32_t blob_size[2];
    uint32_t blob_crc32[2];
    uint32_t vertex_bytes[2];      // indices start at blob_offset + vertex_bytes
    float aabb_min[3];
    float aabb_max[3];
    uint32_t first_chunk;
    uint32_t chunk_count;
    uint32_t first_texref;
    uint32_t texref_count;
};
static_assert(sizeof(Cell) == 80, "Cell layout");

enum ChunkCategory : uint8_t { kCatMapPiece = 0, kCatObject = 1, kCatMarker = 2, kCatBackground = 3 };

struct Chunk {
    float aabb_min[3];
    float aabb_max[3];
    float dq_scale[3];             // world = q * dq_scale + dq_offset
    float dq_offset[3];
    uint32_t draw_groups[4];       // original MSB draw groups (128 bits)
    uint32_t cell;
    uint32_t first_batch;
    uint32_t batch_count;
    uint16_t part;
    uint8_t category;              // ChunkCategory
    uint8_t flags;
    uint32_t triangle_count;
    uint32_t lod1_first_batch;     // simplified batches (in blob 1) used beyond MapInfo::lod1_distance
    uint32_t lod1_batch_count;
    uint32_t lod1_triangle_count;
};
static_assert(sizeof(Chunk) == 96, "Chunk layout");

enum VertexFormat : uint8_t { kVfLightmap = 0, kVfBlend2 = 1, kVfCount = 2 };
constexpr uint32_t kVertexStride[kVfCount] = {24, 28};

struct Batch {
    uint16_t material;
    uint8_t vertex_format;         // VertexFormat
    uint8_t lod;                   // which cell blob the offsets refer to (0 or 1)
    uint32_t vertex_offset;        // bytes from the start of the cell blob (16-byte aligned)
    uint32_t vertex_count;         // <= 65535 (16-bit indices)
    uint32_t index_offset;         // bytes from the start of the cell blob (4-byte aligned)
    uint32_t index_count;          // multiple of 3
    float uv_scale[3];
};
static_assert(sizeof(Batch) == 32, "Batch layout");

enum PartKind : uint8_t { kPartMapPiece = 0, kPartObject = 1, kPartMarker = 2 };

struct Part {
    char name[32];
    uint8_t kind;                  // PartKind
    uint8_t reserved[3];
    float translate[3];            // original MSB values (game coordinates)
    float rotate_deg[3];
    int32_t entity_id;
};
static_assert(sizeof(Part) == 64, "Part layout");

enum EntityKind : uint8_t { kEntPlayerStart = 0, kEntCharacter = 1, kEntTreasure = 2, kEntSpawnPoint = 3 };

struct Entity {
    char name[32];
    uint8_t kind;                  // EntityKind
    uint8_t reserved[3];
    float pos[3];                  // runtime coordinates
    float yaw;
    int32_t entity_id;
    char model[8];
};
static_assert(sizeof(Entity) == 64, "Entity layout");

// ---------------------------------------------------------------------------------------------
// Collision file (collision.dsc)

enum CollisionSection : uint32_t {
    kSecCollInfo = fourcc('I', 'N', 'F', 'O'),
    kSecCollVertices = fourcc('C', 'V', 'T', 'X'),
    kSecCollTriangles = fourcc('C', 'T', 'R', 'I'),
    kSecCollParts = fourcc('C', 'P', 'R', 'T'),
    kSecGridOffsets = fourcc('G', 'R', 'D', 'O'),
    kSecGridIndices = fourcc('G', 'R', 'D', 'I'),
    kSecNavVertices = fourcc('N', 'V', 'T', 'X'),
    kSecNavTriangles = fourcc('N', 'T', 'R', 'I'),
};

struct CollisionInfo {
    float bounds_min[3];
    float bounds_max[3];
    float grid_origin[2];          // x, z
    float grid_cell;
    uint32_t grid_nx;
    uint32_t grid_nz;
    uint32_t reserved[5];
};
static_assert(sizeof(CollisionInfo) == 64, "CollisionInfo layout");

struct CollTriangle {
    uint32_t v[3];
    uint16_t part;
    uint8_t material;              // original HKX material index (footstep/surface type)
    uint8_t flags;                 // bit0: walkable (normal.y >= cos 50 deg)
};
static_assert(sizeof(CollTriangle) == 16, "CollTriangle layout");

struct CollPart {
    char name[16];
    uint32_t display_groups[4];    // draw groups visible while standing on this collision
    uint32_t navmesh_groups[4];
    int32_t env_index;             // index into scene ENVL, -1 = default
    float aabb_min[3];
    float aabb_max[3];
    uint32_t flags;                // kCollPart* (0 in files written before object collision existed)
};
static_assert(sizeof(CollPart) == 80, "CollPart layout");
enum : uint32_t {
    kCollPartObject = 1u,          // collision of an MSB object (converter --object-collision), not map HKX
    kCollPartDoor = 2u,            // object that moves as a whole (door, gate): CollisionWorld::setPartEnabled
    kCollPartSourceFilter = 4u,    // DSC2: original MSB hit filter in bits 8..15
    kCollPartBreakable = 8u,       // intact breakable prop (needs kCollPartObject): CollisionWorld::removePart
    kCollPartNoCamera = 16u,       // breakable whose ObjectParam.isCamHit is 0: CollisionFilter::skip_part_flags
    kCollPartZoneOnly = 32u,       // GroupSwitch plane (source filter 17): only switches visible map groups; queries
                                   // skip it unless CollisionFilter::include_zone_only (CollisionWorld::raycast sees it)
    kCollPartFilterShift = 8u,
    kCollPartFilterMask = 0xff00u,
    kCollPartKnownFlags = 63u | kCollPartFilterMask,
};

// ---------------------------------------------------------------------------------------------
// Collision BVH sidecar (maps/<map>/collision.bvh). Separate file so collision.dsc (read by older
// runtimes and tools) stays unchanged; bound to one collision.dsc by its meta CRC.

constexpr uint32_t kBvhMagic = fourcc('D', 'S', 'B', '1');
constexpr uint16_t kBvhVersion = 1;
enum : uint32_t {
    kSecBvhHeader = fourcc('B', 'V', 'H', 'H'),
    kSecBvhNodes = fourcc('B', 'V', 'H', 'N'),
    kSecBvhTriangles = fourcc('B', 'V', 'H', 'T'),
};

struct BvhHeader {
    float origin[3];               // quantisation origin (minimum of all triangle bounds)
    float step[3];                 // metres per unit of the uint16 node bounds
    uint32_t node_count;
    uint32_t triangle_count;       // must equal collision.dsc's triangle count
    uint32_t collision_meta_crc;   // collision.dsc FileHeader::meta_crc32 it was built from
    uint32_t leaf_size;            // max triangles per leaf
    uint32_t reserved[2];
};
static_assert(sizeof(BvhHeader) == 48, "BvhHeader layout");

// Depth-first layout: an inner node's left child is the next node, `data` holds the right child.
// Leaf: data = 0x80000000 | (count << 24) | first (into the BVHT triangle list). Bounds are
// conservative: min rounded down, max rounded up.
struct BvhNode {
    uint16_t mn[3];
    uint16_t mx[3];
    uint32_t data;
};
static_assert(sizeof(BvhNode) == 16, "BvhNode layout");
constexpr uint32_t kBvhLeafBit = 0x80000000u;

struct NavTriangle {
    uint16_t v[3];
    int16_t adjacent[3];           // -1 = none
    uint16_t flags;
    uint16_t navmesh;              // index of the source NVM
};
static_assert(sizeof(NavTriangle) == 16, "NavTriangle layout");

// ---------------------------------------------------------------------------------------------
// Skinned character file (maps/<map>/chars/<model>/<model>.dsa)

constexpr uint32_t kCharMagic = fourcc('D', 'S', 'A', '1');
constexpr uint16_t kCharVersion = 1;
constexpr uint16_t kCharWearableVersion = 2; // Material.reserved: 1..64 except 32; sections unchanged.
constexpr uint32_t kMaxPalette = 28;      // bone matrices per draw (3 vec4 uniforms each)

enum CharSection : uint32_t {
    kSecCharInfo = fourcc('I', 'N', 'F', 'O'),
    kSecCharBones = fourcc('B', 'O', 'N', 'E'),
    kSecCharTextures = fourcc('T', 'E', 'X', 'T'),
    kSecCharMaterials = fourcc('M', 'A', 'T', 'L'),
    kSecCharBatches = fourcc('S', 'B', 'A', 'T'),
    kSecCharVertexData = fourcc('V', 'D', 'A', 'T'),
    kSecCharAnims = fourcc('A', 'N', 'I', 'M'),
    kSecCharKeys = fourcc('K', 'E', 'Y', 'S'),
    kSecCharEvents = fourcc('E', 'V', 'N', 'T'),
    kSecCharInstances = fourcc('I', 'N', 'S', 'T'),
    // optional (files without them load; loaders that do not know them skip them):
    kSecCharRootMotionIndex = fourcc('R', 'M', 'I', 'X'),  // CharRootMotion per ANIM record
    kSecCharRootMotion = fourcc('R', 'M', 'O', 'T'),       // RootMotionSample array
    kSecCharObjAction = fourcc('O', 'A', 'C', 'T'),        // one CharObjAction (animated objects: doors)
    kSecCharHitVolumes = fourcc('H', 'I', 'T', 'V'),       // CharHitVolume array (held weapons' blades)
    // optional combat data of an NPC model (converter --char-combat). A changed layout gets a new
    // fourcc (CMB2, ...); loaders accept the versions they know.
    kSecCharCombat = fourcc('C', 'M', 'B', '1'),           // one CharCombat (the NpcParam row)
    kSecCharDummies = fourcc('D', 'M', 'Y', '1'),          // CharDummy array (points the attacks use)
    kSecCharAttacks = fourcc('A', 'T', 'K', '1'),          // CharAttack array (BehaviorParam + AtkParam_Npc)
    kSecCharBodyVolumes = fourcc('B', 'D', 'V', '1'),      // CharHitVolume array (ragdoll bodies, flags 0)
};

struct CharInfo {
    char model[8];
    uint16_t bone_count;
    uint16_t track_count;          // animated bones (keys per frame)
    float aabb_min[3];             // bind pose, model space
    float aabb_max[3];
    float dq_scale[3];             // position = q * dq_scale + dq_offset (model space)
    float dq_offset[3];
    float radius;                  // bounding sphere radius around the model origin (any pose, padded)
    uint32_t vertex_bytes;         // VDAT: vertices first, then 16-bit indices
    uint32_t reserved[4];
};
static_assert(sizeof(CharInfo) == 84, "CharInfo layout");

struct CharBone {
    int16_t parent;                // index in this file (parents precede children), -1 = root
    int16_t track;                 // animation track, -1 = static (uses local_t/local_q)
    float inv_bind[12];            // 3x4 row-major, model space -> bone space (bind pose)
    float local_t[3];              // static local transform relative to the parent
    float local_q[4];              // x, y, z, w
    char name[24];
};
static_assert(sizeof(CharBone) == 104, "CharBone layout");

struct SkinBatch {
    uint16_t material;             // index into MATL
    uint16_t palette_count;        // <= kMaxPalette
    uint32_t vertex_offset;        // bytes into VDAT (16-byte aligned)
    uint32_t vertex_count;
    uint32_t index_offset;         // bytes into VDAT
    uint32_t index_count;
    float uv_scale;
    uint16_t palette[kMaxPalette]; // bone indices; vertex bone bytes hold palette slot * 3
};
static_assert(sizeof(SkinBatch) == 80, "SkinBatch layout");

constexpr uint32_t kSkinnedStride = 24;  // short4 pos, byte4 normal, ubyte4 bone*3, ubyte4 weight, short2 uv

enum AnimFlags : uint16_t { kAnimLooping = 1, kAnimRootLocked = 2 };

struct CharAnim {
    uint32_t id;                   // original animation id (aXX_YYYY -> XXYYYY)
    uint16_t frame_count;
    uint16_t flags;                // AnimFlags
    float fps;
    float duration;                // seconds
    float trans_scale;             // translation = key.t * trans_scale
    uint32_t key_offset;           // bytes into KEYS; frame_count * track_count keys
    uint32_t first_event;
    uint32_t event_count;
    char name[16];
};
static_assert(sizeof(CharAnim) == 48, "CharAnim layout");

struct AnimKey {
    int16_t q[4];                  // rotation * 32767 (x, y, z, w)
    int16_t t[3];                  // translation / trans_scale
    int16_t reserved;
};
static_assert(sizeof(AnimKey) == 16, "AnimKey layout");

struct TaeEvent {
    uint32_t type;                 // original TAE event type id
    float start;                   // seconds
    float end;
    uint16_t param_size;           // original parameter block size (bytes)
    uint16_t reserved;
    uint8_t params[16];            // first 16 bytes of the parameter block
};
static_assert(sizeof(TaeEvent) == 32, "TaeEvent layout");

struct CharInstance {
    char name[32];
    float pos[3];
    float yaw;
    uint32_t draw_groups[4];
    int32_t entity_id;
    uint32_t reserved;
};
static_assert(sizeof(CharInstance) == 72, "CharInstance layout");

// Root motion Havok extracted from a clip (hkaDefaultAnimatedReferenceFrame): `count` samples (0 = the
// clip has none, else >= 2) evenly spaced over the clip's duration, starting at `first` in RMOT.
struct CharRootMotion {
    uint32_t first;
    uint32_t count;
};
static_assert(sizeof(CharRootMotion) == 8, "CharRootMotion layout");

// Model space, runtime coordinates (the bind pose faces +z), relative to the clip's first sample:
// translation in metres and the rotation about +y in radians.
struct RootMotionSample {
    float t[3];
    float yaw;
};
static_assert(sizeof(RootMotionSample) == 16, "RootMotionSample layout");

// How a character opens this object (ObjActParam row of the object model, e.g. 8540 for o8540): the
// player clip, the object clip it plays, the reach and the angles, and the object's dummy point the
// action is aligned to. Model space, runtime coordinates; the object swings towards dummy_forward,
// so the character pushes from the other side, facing along it.
struct CharObjAction {
    uint32_t player_anim;          // character animation id (e.g. 7110)
    uint32_t object_anim;          // this model's clip id played with it
    float valid_distance;          // metres (from the dummy)
    float player_angle_deg;        // max angle between the character's facing and the way to the dummy
    float object_angle_deg;        // max angle off the dummy's axis
    float dummy_pos[3];
    float dummy_forward[3];        // unit, horizontal
    uint32_t reserved;
};
static_assert(sizeof(CharObjAction) == 48, "CharObjAction layout");

// A capsule that moves with a bone: a held weapon's blade (the weapon's dummy points 110 -> 100, or the
// main axis of an NPC's '#NN#' weapon mesh). The segment is in runtime model space of the bind pose, so
// the bone's skin matrix places it like a vertex.
struct CharHitVolume {
    uint16_t bone;
    uint16_t flags;                // 0 = always; else 1 + the display-mask bit that shows the weapon
    float a[3], b[3];
    float radius;
    char name[16];                 // the weapon part (WP_A_0204)
};
static_assert(sizeof(CharHitVolume) == 48, "CharHitVolume layout");

// Combat data (CMB1, DMY1, ATK1, BDV1), read from the original params and files by the converter's
// combat_data.py. Positions are runtime model space of the bind pose (skin matrix places them).
struct CharCombat {                // the NpcParam row of the model's MSB instances
    uint32_t npc_param_id;
    uint32_t behavior_variation_id;
    uint32_t hp;
    uint16_t team_type;
    uint16_t weight;
    float turn_speed_deg;          // NpcParam turnVellocity (degrees per second)
    float body_radius;             // NpcParam hitRadius: the body capsule for character collision
    float body_height;             // NpcParam hitHeight
    float body_y_offset;           // NpcParam hitYOffset
    uint32_t reserved[4];
};
static_assert(sizeof(CharCombat) == 48, "CharCombat layout");

struct CharDummy {                 // a FLVER dummy point an attack names
    uint16_t ref_id;               // its reference id (AtkParam DmyPoly)
    uint16_t bone;                 // the bone it follows
    float pos[3];
};
static_assert(sizeof(CharDummy) == 16, "CharDummy layout");

struct CharAttackHit {             // one AtkParam_Npc hit slot: capsule a -> b, or a sphere at a
    int16_t dummy_a;               // index into DMY1
    int16_t dummy_b;               // index into DMY1, -1 = sphere at dummy_a
    float radius;
    uint8_t hit_type;              // AtkParam hitN_hitType
    uint8_t pad[3];
};
static_assert(sizeof(CharAttackHit) == 12, "CharAttackHit layout");

// A BehaviorParam row of the model's behaviorVariationId. TAE type 1 events (attack windows) carry
// its behaviorJudgeId in their third int32 parameter.
enum CharAttackRef : uint8_t { kAttackRefAtkParam = 0, kAttackRefBullet = 1 };
struct CharAttack {
    uint32_t behavior_judge_id;
    uint32_t behavior_param_id;
    uint32_t ref_id;               // AtkParam_Npc row (ref_type 0) or BulletParam row (1)
    uint8_t ref_type;
    uint8_t hit_count;             // used hits (ref_type 0 only)
    uint8_t dmg_level;             // AtkParam dmgLevel
    uint8_t reserved0;
    uint16_t atk_phys;             // AtkParam atkPhys
    uint16_t reserved1;
    uint32_t reserved2;
    CharAttackHit hits[4];
};
static_assert(sizeof(CharAttack) == 72, "CharAttack layout");

// ---------------------------------------------------------------------------------------------
// Sound bank (maps/<map>/sounds.dsb, converter --sound): the sounds the converted characters' and
// objects' animations play (TAE event 128: sound type + id), as FMOD's events resolved them, with
// mono DSP-ADPCM samples the 3DS DSP decodes (8-byte frames of 14 samples). All in the metadata.
constexpr uint32_t kSoundMagic = fourcc('D', 'S', 'S', '1');
constexpr uint16_t kSoundVersion = 1;
enum : uint32_t {
    kSecSoundInfo = fourcc('S', 'I', 'N', 'F'),
    kSecSoundEvents = fourcc('S', 'E', 'V', 'T'),    // sorted by (type, id, material)
    kSecSoundVariants = fourcc('S', 'V', 'A', 'R'),
    kSecSoundSamples = fourcc('S', 'S', 'M', 'P'),
    kSecSoundData = fourcc('S', 'D', 'A', 'T'),      // ADPCM frames, each sample 16-byte aligned
};
enum : uint16_t { kSoundAnyMaterial = 0xFFFF };

struct SoundInfo {
    uint32_t event_count, variant_count, sample_count, sample_rate;
    uint32_t reserved[4];
};
static_assert(sizeof(SoundInfo) == 32, "SoundInfo layout");

// One playable sound. TAE sound types: 0 ambience, 1 character, 3 object, 5 effect, 8 floor material
// (`material` = the floor's HKX material % 100, kSoundAnyMaterial = the fallback), 9 armor material
// (resolved by the converter for the player's armor).
struct SoundEvent {
    uint8_t type;
    uint8_t pad;
    uint16_t material;
    uint32_t id;
    uint16_t first_variant;        // into SVAR; one is picked at random by weight
    uint16_t variant_count;
    float volume;                  // FMOD event volume (linear)
    float min_distance;            // 3D: full volume within, inverse fall-off beyond (metres)
    float max_distance;            // not audible beyond
};
static_assert(sizeof(SoundEvent) == 24, "SoundEvent layout");

struct SoundVariant {
    uint16_t sample;
    uint16_t weight;
};
static_assert(sizeof(SoundVariant) == 4, "SoundVariant layout");

struct SoundSample {
    uint32_t offset;               // into SDAT, multiple of 8
    uint32_t bytes;                // ((samples + 13) / 14) * 8
    uint32_t samples;              // PCM samples (mono)
    uint16_t rate;                 // Hz
    uint16_t flags;
    int16_t coefs[16];             // 8 predictor pairs, 11 fractional bits
    uint16_t ps;                   // initial predictor/scale (the first frame's header byte)
    int16_t hist1, hist2;          // initial history (0)
    uint16_t pad;
    char name[24];                 // original wave name (diagnostics)
};
static_assert(sizeof(SoundSample) == 80, "SoundSample layout");

// ---------------------------------------------------------------------------------------------
// Ambience (maps/<map>/ambience.dsb, converter --sound): the MSB's ambient sound regions and the
// looping waveforms they play, streamed while playing. Metadata as usual; the streams' block data
// follows meta_end (16-byte aligned, not covered by the metadata CRC). A stream is DSP-ADPCM per
// channel in blocks of block_frames frames (channel 0's frames, then channel 1's), with each
// channel's decoder context at every block start (ACTX, block-major: first + block * channels + ch).
constexpr uint32_t kAmbienceMagic = fourcc('D', 'S', 'E', '1');
constexpr uint16_t kAmbienceVersion = 1;
enum : uint32_t {
    kSecAmbienceInfo = fourcc('A', 'I', 'N', 'F'),
    kSecAmbienceEmitters = fourcc('A', 'E', 'M', 'T'),
    kSecAmbienceStreams = fourcc('A', 'S', 'T', 'R'),
    kSecAmbienceContexts = fourcc('A', 'C', 'T', 'X'),
};
enum : uint8_t { kEmitterPoint = 0, kEmitterSphere = 1, kEmitterBox = 2 };

struct AmbienceInfo {
    uint32_t emitter_count, stream_count, block_frames, sample_rate, context_count;
    uint32_t reserved[3];
};
static_assert(sizeof(AmbienceInfo) == 32, "AmbienceInfo layout");

struct AmbientEmitter {
    uint32_t sound_id;             // the FMOD event a<sound_id>
    uint16_t stream;
    uint8_t shape;                 // kEmitter*
    uint8_t pad;
    float centre[3];               // runtime; a box's centre (MSB boxes stand on their origin)
    float half[3];                 // box half extents (local x, y, z) or sphere radius in [0]
    float rotation[9];             // runtime, row-major: world = rotation * local + centre
    float volume, min_distance, max_distance;
    char name[16];
};
static_assert(sizeof(AmbientEmitter) == 96, "AmbientEmitter layout");

struct AmbientStream {
    uint32_t offset;               // absolute file offset of block 0
    uint32_t bytes;                // frames * 8 * channels
    uint32_t samples;              // per channel
    uint32_t block_count;
    uint16_t channels;             // 1 or 2
    uint16_t rate;
    uint32_t loop_start;           // sample (0: the whole stream loops)
    uint32_t first_context;
    int16_t coefs[2][16];          // per channel
    char name[24];
    uint32_t pad;
};
static_assert(sizeof(AmbientStream) == 120, "AmbientStream layout");

struct AmbientContext {
    uint16_t ps;
    int16_t hist1, hist2;
    uint16_t pad;
};
static_assert(sizeof(AmbientContext) == 8, "AmbientContext layout");

}  // namespace dsf
