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

// Material.reserved of a scene: the wind of a plant (renderer/foliage_sway.h), 0 = it stands still. The low bits are the
// level axis, in eighths of half a turn from +x towards +z; the amount is the fourth byte of each vertex normal.
constexpr uint16_t kSwayMoves = 0x10, kSwayVertical = 0x20;
// Its high byte: 1 + the row of kTextureFlows a moving first texture has (renderer/texture_flow.h), 0 = it stands still. Turns
// a second along the runtime's u and v; the rows of tools/asset_converter/dsconv/texture_flow.py.
constexpr int kFlowShift = 8;
constexpr float kTextureFlows[][2] = {
    {-0.5f, -1.15f}, {-0.02f, 0.015f}, {-0.01f, 0.04f}, {-0.01f, 0.007f}, {-0.01f, 0.005f}, {0, 1.7f}, {0, 1},
    {0, 0.8f}, {0, 0.65f}, {0, 0.5f}, {0, 0.4f}, {0, 0.16f}, {0, 0.1f}, {0, 0.09f}, {0, 0.05f}, {0, 0.03f},
    {0, 0.02f}, {0, 0.009f}, {0, -0.004f}, {0, -0.005f}, {0, -0.02f}, {0, -0.03f}, {0, -0.06f}, {0, -0.15f},
    {0, -0.4f}, {0, -2.02f}, {0.002f, 0}, {0.003f, 0.3f}, {0.003f, -0.001f}, {0.004f, 0}, {0.004f, -0.001f},
    {0.01f, 0.01f}, {0.01f, -0.01f}, {0.02f, 0.009f}, {0.03f, 0}, {0.03f, -0.02f}, {0.04f, 0.01f}, {0.04f, 0},
    {0.05f, 0.03f}, {0.05f, 0.02f}, {0.05f, -0.15f}, {0.07f, 0.05f}, {0.07f, 0}, {0.1f, 0.05f}, {0.1f, 0},
    {0.18f, -0.11f}, {0.3f, -0.3f}};

struct Material {
    uint16_t tex[3];               // diffuse, lightmap, diffuse2 (kNoTexture if unused)
    uint8_t type;                  // MaterialType
    uint8_t blend;                 // BlendMode
    uint8_t cull;                  // 0 = cull back faces, 1 = two-sided
    uint8_t pass;                  // RenderPass
    uint16_t reserved;             // DSM: kSway*, flow; DSA: display-mask bit + 1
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
    kCollPartNeighbour = 64u,      // copied from the neighbour map around a border (converter map_seams.py): solid like
                                   // the rest, but no floor of this map and no visual zone
    kCollPartOtherZone = 128u,     // the floor of the map's other zone, which loads by itself (converter map_zones.py)
    kCollPartKnownFlags = 255u | kCollPartFilterMask,
};
// The MSB hit filter stored in CollPart.flags; 0 for object parts and files without source filters.
constexpr unsigned collPartSourceFilter(uint32_t flags) {
    return flags & kCollPartSourceFilter ? (flags & kCollPartFilterMask) >> kCollPartFilterShift : 0u;
}

// ---------------------------------------------------------------------------------------------
// Collision BVH sidecar (maps/<map>/collision.bvh). Separate file so collision.dsc (read by older
// runtimes and tools) stays unchanged; bound to one collision.dsc by its meta CRC.

// Enemy placements of a map without a hand-written module (maps/<map>/encounters.dse): MSB characters with
// their NpcParam and NpcThinkParam values, the attacks, Bullets and item lots they use. Python writer:
// tools/asset_converter/dsconv/gameplay/map_encounters.py. Positions stay in the characters' INST sections.
constexpr uint32_t kEncounterMagic = fourcc('D', 'S', 'N', '1');
constexpr uint16_t kEncounterVersion = 1;
constexpr uint32_t kSecEncounterNpcs = fourcc('N', 'P', 'C', 'S');
constexpr uint32_t kSecEncounterAttacks = fourcc('A', 'T', 'K', 'N');
constexpr uint32_t kSecEncounterShots = fourcc('S', 'H', 'O', 'T');
constexpr uint32_t kSecEncounterLots = fourcc('L', 'O', 'T', 'S');
constexpr uint32_t kSecEncounterSlots = fourcc('S', 'L', 'O', 'T');
constexpr uint32_t kSecEncounterStances = fourcc('S', 'T', 'N', 'C');  // optional
constexpr uint32_t kSecEncounterBosses = fourcc('B', 'O', 'S', 'S');   // optional
constexpr uint32_t kSecEncounterHumans = fourcc('H', 'U', 'M', 'N');   // optional
constexpr uint32_t kSecEncounterSpeakers = fourcc('S', 'P', 'K', 'R'); // optional
constexpr uint32_t kSecEncounterAnchors = fourcc('A', 'N', 'C', 'H');  // optional
constexpr uint32_t kSecEncounterSpawners = fourcc('S', 'P', 'W', 'N'); // optional
constexpr uint32_t kSecEncounterMutes = fourcc('M', 'U', 'T', 'E');    // optional
constexpr uint32_t kSecEncounterRates = fourcc('R', 'A', 'T', 'E');    // optional
constexpr uint32_t kSecEncounterHeals = fourcc('H', 'E', 'A', 'L');    // optional
constexpr uint32_t kSecEncounterBehaviors = fourcc('B', 'H', 'V', 'R'); // optional
constexpr uint32_t kMaxEncounterAttacks = 15;
// EncounterNpc.flags: what the map's event script leaves of the character at the first visit, and NpcParam bits.
constexpr uint32_t kEncounterHidden = 1;    // disabled: its event places it
constexpr uint32_t kEncounterHeld = 2;      // no gravity or collision: hangs in place until its event
constexpr uint32_t kEncounterWaits = 4;     // AI off until a region, distance or attack event
constexpr uint32_t kEncounterNoRespawn = 8; // NpcParam.disableRespawn
constexpr uint32_t kEncounterAdmirer = 16;  // NpcThinkParam.thinkAttr_doAdmirer
constexpr uint32_t kEncounterShoots = 32;   // an attack clip fires a Bullet
constexpr uint32_t kEncounterEvented = 64;  // hidden, but an event of the map can make it appear: placed out of sight
constexpr uint32_t kEncounterBoss = 128;    // a boss (its row in BOSS), or a character of its fight
constexpr uint32_t kEncounterProp = 256;    // ... that has no AI: the script alone moves it
constexpr uint32_t kEncounterHuman = 512;   // an assembled human (its row in HUMN)
constexpr uint32_t kEncounterSpeaker = 1024; // has a talk script (its row in SPKR)
constexpr uint32_t kEncounterFriendly = 2048; // fights nobody until an event of the map makes it hostile
constexpr uint32_t kEncounterHelper = 4096; // called by a white summon sign: hidden until then, fights beside the player
constexpr uint32_t kEncounterFlies = 8192;  // no gravity (NpcParam.moveType 5, 6, 7, 8 or 10): its clips alone carry it
constexpr uint32_t kEncounterDrops = 16384; // walks off ledges of the navmesh: its falling clips 7060-7062 are here
// NpcThinkParam.enableNaviFlg_*: the navmesh polygons it may take (native 0x606B90); Wall ones are anybody's.
constexpr uint32_t kEncounterNavEdge = 1u<<15, kEncounterNavLargeSpace = 1u<<16, kEncounterNavHole = 1u<<17,
                   kEncounterNavInSideWall = 1u<<18;
constexpr uint32_t kEncounterSoftFall = 1u<<19;  // NpcParam.fallDamageDump 75: a quarter of the damage of a fall
constexpr uint32_t kEncounterNoFall = 1u<<20;    // ... 100: none below 20 m
constexpr uint32_t kEncounterWays = 1u<<21;      // the five above are filled in (files made before them lack this one)
constexpr uint32_t kEncounterBodiless = 1u<<23;  // its model has no mesh: the body is an effect, gone with its death
constexpr uint32_t kEncounterSettles = 1u<<22;   // a place above the floor is where it falls from (it neither flies nor clings to a wall)
struct EncounterNpc {
    char part[16];
    char model[8];
    int32_t entity;       // MSB entity id, -1: none
    uint32_t key;         // entity id, else the converter's save key of map and part; ascending
    uint32_t mask, souls, npc, think, goal, offset, idle_clip, flags, attack_count;
    uint32_t clips[kMaxEncounterAttacks];
    float hp, defense[7], eye, fov, stamina, stamina_regen, guard, guard_stability, poise, poise_recovery;
    float radius, height, guard_start, guard_end;
};
static_assert(sizeof(EncounterNpc) == 208, "EncounterNpc layout");
struct EncounterAttack {  // AtkParam_Npc
    uint32_t id;
    float physical, stamina, magic, fire, lightning, poise;
    uint8_t unblockable, attribute, damage_level;
    uint8_t undodged;     // reaches a player who rolls (isDisableNoDamage)
};
static_assert(sizeof(EncounterAttack) == 32, "EncounterAttack layout");
struct EncounterShot {    // BulletParam; the impact child's sphere is the blast
    uint32_t bullet, attack, child;
    float speed, acceleration, max_speed, gravity, range, far_acceleration, far_gravity, lifetime, radius;
    float launch_pitch;   // degrees
    float blast_radius, blast_max_radius, blast_spread, blast_lifetime;
    float homing;         // degrees per second towards the target; its other ranges: enemy_bullet_tables.h
    uint32_t penetrate;
};
static_assert(sizeof(EncounterShot) == 76, "EncounterShot layout");
struct EncounterLot { uint32_t key, lot, flag, first, count, rarity; };
struct EncounterSlot { uint32_t category, item, count, weight, flag; };
// One animation set an enemy can switch to: SpEffectParam.animIdOffset of an effect of the exclusive group 100, which
// its clips (TAE 66) or the event script give it. `offset`: the set's clip offset, the NpcParam one when the effect has
// none. Ascending keys; an enemy without rows keeps its NpcParam offset for good.
struct EncounterStance { uint32_t key, effect, offset, flags; };
constexpr uint32_t kStanceInitial = 1;      // of NpcParam: on from the start
constexpr uint32_t kStanceWet = 2;          // of NpcParam, for good, but asleep unless its character stands in a water or a swamp
// `flag`: set for good when the fight is won (0: none known), `souls`: GameAreaParam bonus of that moment, `name`:
// NPC_name text (events.dsq holds it as kEventNameText + name), -1: no health bar. Ascending keys.
struct EncounterBoss { uint32_t key, flag, souls; int32_t name; float turn; };  // turn: NpcParam, degrees per second
// CharaInitParam of a human: the runtime computes health, stamina, defence and attacks from it (combat/people_source.h).
struct EncounterHuman {
    uint32_t key;
    uint8_t stats[8];     // Attribute order: Vitality, Attunement, Endurance, Strength, Dexterity, Resistance, Intelligence, Faith
    uint16_t level;
    uint8_t humanity, reserved;
    float stamina_regen;  // a second, added by the NpcParam effects
    uint32_t weapons[4];  // right, second right, left, second left; 0: none
    uint32_t armor[4];    // head, chest, hands, legs
    uint32_t spells[5];   // as the player's: the rows of the game's own characters (id + 10000) are copies
};
static_assert(sizeof(EncounterHuman) == 72, "EncounterHuman layout");
struct EncounterSpeaker { uint32_t key, talk; char name[32]; };  // talk: script of the map's talk.dtk
// An MSB spawner event: brings its dead or absent characters back, one place after the other, while a script leaves it on.
struct EncounterSpawner {
    int32_t entity;               // 0: no script names it
    int32_t limit;                // revivals until the characters are reset, -1: no end
    uint32_t most;                // alive at once
    uint32_t least_new, most_new; // at one time
    float least_wait, most_wait;  // seconds from the moment one is missing
    uint32_t initial;             // the first ones, which stand at their placements from the start; the rest are away
    uint32_t place_count, key_count;
    float places[4][6];           // position, yaw, and the cylinder nobody of the pool may stand in: radius, height (0: none)
    uint32_t keys[32];
};
static_assert(sizeof(EncounterSpawner) == 264, "EncounterSpawner layout");
// SpEffectParam.addBehaviorJudgeId_condition of an effect the script gives a boss: the attacks of this group (the
// hundreds of their behaviour judge) never happen again. Ascending keys.
struct EncounterMute { uint32_t key, effect, group; };
// What the effects an NpcParam row wears for good multiply: the strength of the area, a black phantom, a summoned helper.
// Health, stamina and defence of the NPCS rows hold it already, but for an assembled human, whose row the runtime
// computes. The attacks do not: enemies of one kind and unlike strength share them. Ascending `npc`; no row: nothing.
struct EncounterRates {
    uint32_t npc;
    float health;                 // also of the body parts the event script gives health of their own
    float stamina;
    float attack[4], attack_stamina;    // physical, magic, fire, lightning
    float defense[4];
    float taken[3];               // of magic, fire and lightning damage, after the defence
};
static_assert(sizeof(EncounterRates) == 60, "EncounterRates layout");
// An effect that clips of the map's characters give (TAE 66) and that mends the one it is on. Ascending effects.
struct EncounterHeal {
    uint32_t effect;
    float share;                  // of the maximum health, at one time
    float interval, seconds;      // from one time to the next; and how long the effect lasts
};
// A BehaviorParam row the event script itself hurts with: a dangerous object (its AtkParam_Npc row) or a shot nobody
// fires (its Bullet row). Ascending ids.
struct EncounterBehavior { uint32_t id, attack, bullet, both; };  // both: enemies are hurt too
// A place without a character that speaks: an altar, a voice behind a wall.
struct EncounterAnchor { uint32_t talk; float position[3], yaw; char name[32]; };

// Places where the floor of a neighbouring map continues this map's floor (maps/<map>/seams.dsw). All maps share
// one coordinate system. Python writer: tools/asset_converter/dsconv/map_seams.py; reader: runtime/map_seams.h.
constexpr uint32_t kSeamMagic = fourcc('D', 'S', 'W', '1');
constexpr uint16_t kSeamVersion = 1;
constexpr uint32_t kSecSeams = fourcc('S', 'E', 'A', 'M');
constexpr uint32_t kSecSeamTriangles = fourcc('T', 'R', 'I', 'S');
struct MapSeam {
    uint32_t map;                  // the neighbour's stable identity, area * 100 + block
    float lo[3], hi[3];            // feet positions this seam covers
    uint32_t first, count;         // the neighbour's walkable triangles there
};
static_assert(sizeof(MapSeam) == 36, "MapSeam layout");
struct SeamTriangle { float a[3], b[3], c[3]; };
static_assert(sizeof(SeamTriangle) == 36, "SeamTriangle layout");

// Event script of a map without a hand-written module (maps/<map>/events.dsq): the EMEVD tables of the original with
// their raw argument bytes, every event start the script can reach, and the placed things its instructions name.
// Python writer: tools/asset_converter/dsconv/gameplay/map_events.py; reader: gameplay/events/event_data.h.
constexpr uint32_t kEventMagic = fourcc('D', 'S', 'Q', '1');
constexpr uint16_t kEventVersion = 1;
constexpr int32_t kEventNameText = 1 << 28;  // EventText.id of a boss name: its NPC_name id plus this
constexpr uint32_t kSecEventInfo = fourcc('I', 'N', 'F', 'O');
constexpr uint32_t kSecEventRows = fourcc('E', 'V', 'N', 'T');
constexpr uint32_t kSecEventInstructions = fourcc('E', 'I', 'N', 'S');
constexpr uint32_t kSecEventParameters = fourcc('E', 'P', 'A', 'R');
constexpr uint32_t kSecEventArguments = fourcc('E', 'A', 'R', 'G');
constexpr uint32_t kSecEventStarts = fourcc('S', 'T', 'R', 'T');
constexpr uint32_t kSecEventRegions = fourcc('R', 'E', 'G', 'N');
constexpr uint32_t kSecEventObjects = fourcc('O', 'B', 'J', 'C');
constexpr uint32_t kSecEventDummies = fourcc('D', 'U', 'M', 'Y');
constexpr uint32_t kSecEventClips = fourcc('O', 'C', 'L', 'P');
constexpr uint32_t kSecEventObjActs = fourcc('O', 'A', 'C', 'T');
constexpr uint32_t kSecEventLadders = fourcc('L', 'A', 'D', 'R');
constexpr uint32_t kSecEventSwitches = fourcc('C', 'O', 'L', 'S');
constexpr uint32_t kSecEventVfx = fourcc('V', 'F', 'X', 'E');
constexpr uint32_t kSecEventTexts = fourcc('T', 'E', 'X', 'T');
constexpr uint32_t kSecEventTextData = fourcc('T', 'X', 'T', 'D');
constexpr uint32_t kSecEventBreakables = fourcc('O', 'B', 'R', 'K');
constexpr uint32_t kSecEventLifts = fourcc('L', 'I', 'F', 'T');
constexpr uint32_t kSecEventTravels = fourcc('T', 'R', 'V', 'L');
constexpr uint32_t kSecEventRiders = fourcc('D', 'B', 'O', 'N'); // may be missing: no point of an object rides a bone
constexpr uint32_t kSecEventTreasures = fourcc('T', 'R', 'S', 'R'); // may be missing: no treasures
constexpr uint32_t kSecEventFlags = fourcc('T', 'F', 'L', 'G'); // uint32, ascending: flags forgotten with the map
constexpr uint32_t kMaxEventArguments = 32;    // of one event start
constexpr uint32_t kMaxInstructionArguments = 40; // RunEvent: slot, id and the start arguments
struct EventInfo { uint32_t map, reserved[3]; };
struct EventRow {
    uint32_t id, first;            // ascending ids; instructions [first, first + count)
    uint16_t count;
    uint8_t rest;                  // 0 continue on rest, 1 restart, 2 end
    uint8_t conditions;            // most condition slots one run of it can hold
};
struct EventInstruction {
    uint16_t category;
    uint8_t index, size;           // EMEVD kind category[index]; argument bytes
    uint32_t arguments;            // offset in EARG, 4-byte aligned
    uint16_t first_parameter;
    uint8_t parameters, reserved;
};
struct EventParameter { uint8_t write, read, size, reserved; }; // copies start arguments over instruction arguments
struct EventStart {                // ascending (event id, slot)
    uint16_t row;
    uint8_t size;                  // argument bytes
    uint8_t initial;               // started by the game itself on every load (events 0 and 50)
    int32_t slot;
    uint32_t arguments;
};
enum : uint32_t { kEventRegionPoint, kEventRegionSphere, kEventRegionCylinder, kEventRegionBox };
struct EventRegion {               // base-centred box and cylinder, like the original
    int32_t entity;
    uint32_t shape;
    float position[3], axis_x[2], axis_z[2]; // world XZ of its local axes
    float size[3];                 // box: width, height, depth; cylinder: radius, height; sphere: radius
};
constexpr uint16_t kEventObjectActor = 1, kEventObjectChest = 2;
struct EventObject {
    int32_t entity;                // -1: named by an ObjAct only
    char part[16];                 // name of its objs/ instance and of its collision part
    float position[3], rotation[4];
    int16_t clip;                  // MSB default animation, -1: none
    int16_t model;                 // its rows in OCLP, -1: none
    uint16_t first_dummy, dummies, flags, reserved;
};
struct EventDummy { int32_t id; float position[3], forward[3]; int32_t lift; }; // object-local; LIFT row it rides, -1
struct EventRider { char bone[24]; }; // one a DUMY row: the bone of the object whose pose moves the point, empty: none
// A part of an object that its clips carry straight up or down (tools/asset_converter/dsconv/lifts.py): a collision
// part of its own, stored in the bind pose, that stands as high above it as its bone. Gate: the bone also slides or
// turns, and the part blocks only while the bone is in its bind place. Belt: the bone travels a loop, and the part is a
// floor only while it is level, on the side where the bone stands upright or (Turned) hangs upside down. Spins: the part
// turns with its bone about the upright axis through it too (CollisionWorld::setPartTurn).
constexpr uint32_t kEventLiftGate = 1;
constexpr uint32_t kEventLiftBelt = 2, kEventLiftTurned = 4, kEventLiftSpins = 8;
struct EventLift { uint32_t object; float low, high; uint32_t flags; char part[16], bone[24]; };
constexpr uint32_t kEventClipOpens = 1;
struct EventClip { uint16_t model, id; float seconds; uint32_t flags; };
// The state class of an ObjAct (DarkSoulsRemastered.exe 0x315CE0: ObjActOneState, ObjActDoorState,
// ObjActOneLoopState). Once: always on offer, only a script takes it away. Door: on offer until map_flag is set, from
// both sides: dummy + 1 with player_clip, the player moved to dummy + 21; dummy with player_clip + 2, moved to
// dummy + 20. Loop: always on offer, every use turns map_flag over.
enum EventActKind : uint8_t { kEventActOnce, kEventActDoor, kEventActLoop, kEventActKindMask = 3, kEventActMoves = 4 };
struct EventObjAct {
    int32_t id;                    // EMEVD ObjAct id, 0: none
    uint32_t object;               // OBJC row
    uint32_t map_flag;             // MSB flag: performed; the object loads in its end pose
    uint32_t pass_flag;            // qualification not asked for while set
    int32_t requirement, alternate;// goods id, or SpEffect id by type
    float distance, player_angle, object_angle; // metres; cosines, -2: any
    int32_t prompt, failed;        // message ids
    int16_t object_clip, player_clip, dummy;
    uint8_t types;                 // requirement type | alternate type << 4: 0 none, 1 goods, 2 SpEffect
    uint8_t flags;                 // bits 0-1: EventActKind, bit 2: the player moves to the dummy
    int32_t param;                 // ObjActParam row: how 2005[05], [06] and [14] tell the ObjActs of an object apart
};
struct EventBreakable {            // an instance the player can break (ObjectParam); box: its intact body, object-local
    uint32_t object;               // OBJC row
    int16_t hp;
    uint8_t defense, flags;        // BreakableFlags
    float box_center[3], box_half[3];
};
struct EventLadder { int32_t entity; float foot[3]; };
struct EventSwitch { int32_t entity; char part[16]; }; // a map collision part or map piece an event turns on and off
struct EventVfx { int32_t entity; uint32_t effect; float position[3], forward[2]; };
struct EventTravel { int32_t entity; uint32_t map; float position[3], yaw; }; // where a cutscene leaves the player
constexpr uint32_t kEventTreasureHidden = 1, kEventTreasureChest = 2; // off until 2005[04]; in a chest
struct EventTreasure {             // MSB treasure on a corpse or in a chest
    int32_t entity;                // of its part, -1: no script reaches it
    int32_t object;                // OBJC row of its part, -1
    uint32_t lots[2];              // ItemLotParam rows, 0: none
    float position[3];             // its part: where the player takes it
    float shine[3];                // dummy 90 of the part
    uint32_t flags;
};
struct EventText { int32_t id; uint32_t offset; };
static_assert(sizeof(EventRow) == 12 && sizeof(EventInstruction) == 12 && sizeof(EventStart) == 12, "event tables layout");
static_assert(sizeof(EventRegion) == 48 && sizeof(EventObject) == 60 && sizeof(EventDummy) == 32 && sizeof(EventLift) == 56, "event places layout");
static_assert(sizeof(EventClip) == 12 && sizeof(EventObjAct) == 56 && sizeof(EventVfx) == 28 && sizeof(EventBreakable) == 32 && sizeof(EventTravel) == 24 && sizeof(EventTreasure) == 44, "event objects layout");

// Every item and item lot of the game (items/catalog.dsi), and what only a menu shows of an item
// (items/details.dsi: read one at a time).
constexpr uint32_t kItemMagic = fourcc('D', 'S', 'I', '1');
constexpr uint32_t kItemDetailMagic = fourcc('D', 'S', 'I', '2');
constexpr uint16_t kItemVersion = 1;
enum : uint32_t {
    kSecItems = fourcc('I', 'T', 'E', 'M'),
    kSecItemNames = fourcc('N', 'A', 'M', 'E'),
    kSecItemLots = fourcc('L', 'O', 'T', 'R'),
    kSecItemLotSlots = fourcc('L', 'O', 'T', 'S'),
    kSecItemPrices = fourcc('S', 'E', 'L', 'L'),      // optional
    kSecItemCaptions = fourcc('C', 'A', 'P', 'T'),
    kSecItemIcons = fourcc('I', 'C', 'O', 'N'),
};
// EquipParamGoods.goodsType and EquipParamWeapon.weaponCategory in the words of a menu.
enum ItemRowCategory : uint8_t {
    kItemConsumable, kItemKey, kItemMaterial, kItemWeapon, kItemShield, kItemArmor, kItemRing, kItemSpell, kItemAmmo,
    kItemCategoryCount
};
struct ItemRow {                   // ascending key
    uint32_t key;                  // gameplay::inventoryKey of the unimproved item
    uint32_t name;                 // offset in NAME
    uint16_t icon;                 // row of ICON
    uint16_t stack;                // EquipParamGoods.maxNum, 1 for equipment
    uint8_t category, kind;        // kind: weaponCategory, equipment slot of armour, goodsUseAnim
    uint16_t sort;
};
struct ItemLot { uint32_t id, flag; uint16_t first; uint8_t count, rarity; }; // ascending ItemLotParam id
struct ItemLotSlot {
    uint32_t key;                  // 0: this share of the lot gives nothing
    uint32_t flag;                 // taken once: used instead of the row's
    uint16_t weight;
    uint8_t count, luck;           // luck: the weight grows with item discovery
};
struct ItemPrice { uint32_t key, souls; };             // sellValue, ascending; improved: only where the base differs
constexpr uint32_t kItemCaptionBytes = 128;
constexpr uint32_t kItemIconSize = 32;
constexpr uint32_t kItemIconWidth = 27, kItemIconHeight = 30;
static_assert(sizeof(ItemRow) == 16 && sizeof(ItemLot) == 12 && sizeof(ItemLotSlot) == 12, "item catalogue layout");

// Talk scripts of the characters of a map (maps/<map>/talk.dtk): the original's talk ESDs with their conditions as
// postfix code, the lines they speak, the texts of their lists and the shop rows they open.
// Python writer: tools/asset_converter/dsconv/gameplay/talk_scripts.py; reader: gameplay/events/talk_script.h.
constexpr uint32_t kTalkMagic = fourcc('D', 'T', 'K', '1');
constexpr uint16_t kTalkVersion = 2;
enum : uint32_t {
    kSecTalkScripts = fourcc('T', 'A', 'L', 'K'),
    kSecTalkStates = fourcc('S', 'T', 'A', 'T'),
    kSecTalkCommands = fourcc('C', 'M', 'D', 'S'),
    kSecTalkArguments = fourcc('A', 'R', 'G', 'S'),   // int32, of commands
    kSecTalkTransitions = fourcc('T', 'R', 'N', 'S'),
    kSecTalkCode = fourcc('C', 'O', 'D', 'E'),        // uint16: TalkCode << 12 | operand
    kSecTalkConstants = fourcc('C', 'N', 'S', 'T'),   // int32, of conditions
    kSecTalkLines = fourcc('L', 'I', 'N', 'E'),
    kSecTalkTexts = fourcc('T', 'E', 'X', 'T'),
    kSecTalkTextData = fourcc('T', 'X', 'T', 'D'),
    kSecTalkShop = fourcc('S', 'H', 'O', 'P'),
};
struct TalkScript { uint32_t id; uint16_t first_state, states, start, reserved; };   // ascending; states are rows
struct TalkState { uint16_t id, first_command, first_transition; uint8_t enter, exit, transitions, reserved; };
struct TalkCommand { uint8_t op, arguments; uint16_t first; };                       // TalkOp
struct TalkTransition { uint16_t next, code_size; uint32_t code; };                  // no code: always
struct TalkLine { uint32_t row; int32_t voice; uint32_t text; };                     // ascending TalkParam rows
struct TalkText { int32_t id; uint32_t offset; };                                    // ascending
struct TalkShopRow {               // ShopLineupParam, ascending
    uint32_t row, key;             // gameplay::inventoryKey of what is sold
    uint32_t price, flag;          // flag: its stock is gone
    uint32_t trade;                // goods paid besides the souls, 0: none
    int16_t quantity;              // -1: any number
    uint8_t trade_count, reserved;
};
// A call: arguments << 8 | TalkFunction. Thousandths: a constant that is not whole, times 1000.
enum TalkCode : uint8_t { kTalkConstant, kTalkCall, kTalkOperator, kTalkThousandths };
enum TalkOperator : uint8_t { kTalkEqual, kTalkNotEqual, kTalkLess, kTalkLessEqual, kTalkGreater, kTalkGreaterEqual,
                              kTalkAnd, kTalkOr, kTalkNot, kTalkAdd, kTalkOperatorCount };
// The commands and functions a script may use, in the order of talk_scripts.py. A command the port has no use for is
// left out of the file; a function it does not know reads 0.
enum TalkOp : uint8_t {
    kTalkSetFlag, kTalkToPlayer, kTalkOneLineHelp, kTalkForceEnd, kTalkAddList, kTalkClearList, kTalkShowList,
    kTalkCloseList, kTalkOpenDialog, kTalkCloseDialog, kTalkCloseMenu, kTalkRegularShop, kTalkEnhanceShop,
    kTalkCombineMenuFlag, kTalkChangeShop, kTalkRepairShop, kTalkGiveGoods, kTalkChangeQuantity, kTalkForgive,
    kTalkChangeStatus, kTalkBreakCovenant, kTalkReplaceGoods, kTalkPriceTag, kTalkPayPrice, kTalkSellShop, kTalkOpCount
};
enum TalkFunction : uint8_t {
    kTalkZero, kTalkDistance, kTalkAngle, kTalkHeight, kTalkSelfDead, kTalkSelfDisabled, kTalkFlag, kTalkDialogResult,
    kTalkDialogOpen, kTalkMenuOpen, kTalkEnded, kTalkAttacked, kTalkHelpShown, kTalkListResult, kTalkPlayerDead,
    kTalkPressed, kTalkMayTalk, kTalkHasItem, kTalkPlayerAttacks, kTalkPlayerMoves, kTalkMenuUsed, kTalkSelfHealth,
    kTalkOtherTalks, kTalkCompareStatus, kTalkStatus, kTalkRankReached, kTalkComparePrice, kTalkPlayerForm, kTalkEquipped,
    kTalkCompareGoods, kTalkPlayerHealth, kTalkSideAngle, kTalkFunctionCount
};
constexpr uint32_t kTalkMaxArguments = 5, kTalkStack = 24;
static_assert(sizeof(TalkScript) == 12 && sizeof(TalkState) == 10 && sizeof(TalkCommand) == 4 && sizeof(TalkTransition) == 8 &&
              sizeof(TalkLine) == 12 && sizeof(TalkText) == 8 && sizeof(TalkShopRow) == 24, "talk tables layout");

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
// Version bit of a file whose clips lie in KEYS as the runtime keeps them, without their constant tracks
// (dsconv.compact_keys): kAnimCompactKeys on such a clip, its sizes in CKYS.
constexpr uint16_t kCharCompactKeys = 0x100;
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
    // optional, what of the model a frame needs (converter character_levels.py):
    kSecCharLevels = fourcc('L', 'O', 'D', '1'),           // CharLevel per SkinBatch, once per lighter surface
    kSecCharBoneSpheres = fourcc('B', 'S', 'P', '1'),      // CharBoneSphere per bone
    kSecCharClipChannels = fourcc('C', 'K', 'Y', 'S'),     // CharClipChannels per clip (kCharCompactKeys)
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

// A lighter surface of a SkinBatch for farther off: other triangles of the same vertices and palette.
struct CharLevel {
    uint32_t index_offset;         // bytes into VDAT
    uint32_t index_count;          // 0: the draw is left out at this level
    float stray;                   // metres the level strays from the full surface; one value per level, growing
};
static_assert(sizeof(CharLevel) == 12, "CharLevel layout");

// Where the vertices that follow a bone are: a sphere in the bind pose (model space), carried by its skin matrix.
struct CharBoneSphere {
    float center[3];
    float radius;                  // -1: the bone moves no vertex
};
static_assert(sizeof(CharBoneSphere) == 16, "CharBoneSphere layout");

constexpr uint32_t kSkinnedStride = 24;  // short4 pos, byte4 normal, ubyte4 bone*3, ubyte4 weight, short2 uv

enum AnimFlags : uint16_t {
    kAnimLooping = 1, kAnimRootLocked = 2,
    kAnimExternal = 4,             // no keys in this file: the loader binds those of another character's clip of this id
    kAnimCompactKeys = 8,          // key_offset is a compact block (CharClipChannels), not rows of AnimKey
};

struct CharAnim {
    uint32_t id;                   // original animation id (aXX_YYYY -> XXYYYY)
    uint16_t frame_count;
    uint16_t flags;                // AnimFlags
    float fps;
    float duration;                // seconds
    float trans_scale;             // translation = key.t * trans_scale
    uint32_t key_offset;           // bytes into KEYS; frame_count * track_count keys. kAnimExternal: their CRC-32
    uint32_t first_event;
    uint32_t event_count;
    char name[16];
};
static_assert(sizeof(CharAnim) == 48, "CharAnim layout");

// A compact clip's block: u16 slots of each track's rotation, then of its translation (0x8000 | n: constant n,
// else animated n), padded to 8 bytes; the constant rotations (4 int16), frame_count rows of the animated ones; the
// constant translations (3 int16), frame_count rows of the animated ones.
struct CharClipChannels {
    uint16_t rot_animated, pos_animated;
};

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
    uint16_t flags;                // HITV: 0 = always, else 1 + the display-mask bit that shows the weapon
                                   // BDV1: the character's breakable part | RagdollParam.partsHitMaskNo << 8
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

constexpr uint16_t kDummyAhead = 0x8000;  // ref_id bit: one metre ahead of the dummy, along its forward (script anchors, muzzles)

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
    uint32_t flags;                // kSoundBankStreamed
    uint32_t reserved[3];
};
static_assert(sizeof(SoundInfo) == 32, "SoundInfo layout");
constexpr uint32_t kSoundBankStreamed = 1;  // too large for linear memory: samples are read when they are played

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
constexpr uint16_t kSoundSampleKeep = 1;    // of a streamed bank: read ahead (the player's own actions)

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
    kSecAmbienceEntities = fourcc('A', 'E', 'N', 'T'),  // optional: an int32_t per emitter, its MSB entity (-1: none)
    kSecAmbiencePlaces = fourcc('A', 'P', 'L', 'C'),    // optional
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

// A place that sounds by itself with a short looping wave of the map's sound bank (MSB sound type 3).
struct AmbientPlace {
    uint32_t sound_id;             // the bank's event (type 3, sound_id)
    int32_t entity;                // MSB entity, -1: none
    float centre[3];               // runtime
    float radius;                  // of a sphere; 0: a point
    float stop_distance;           // from the region: the game stops the sound there
    float gain;                    // of the event's sound definition, on top of the bank's volume
};
static_assert(sizeof(AmbientPlace) == 32, "AmbientPlace layout");

}  // namespace dsf
