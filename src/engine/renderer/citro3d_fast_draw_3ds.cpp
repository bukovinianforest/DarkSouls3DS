// Citro3dFastDraw: the command words citro3d 1.7.1-2 writes for a draw that changes only texture
// units, the attribute buffer and vertex float uniforms, written without citro3d's generic path.
//
// Reference: the disassembly of the archive pinned in cmake/VerifyCitro3DUniformABI.cmake
// (libcitro3d.a) and libctru 2.6.2 GPUCMD_Add. Recheck every item below on any SDK update.
//
// GPUCMD_Add(header, param, n) writes param[0], header | (n-1) << 20, param[1..n-1], and a zero word
// when n-1 is odd, so every command keeps 8-byte alignment.
//
// C3D_DrawElements(GPU_TRIANGLES, count, C3D_UNSIGNED_SHORT, indices):
//   pa = osConvertVirtToPhys(indices); no draw at all if pa < bufInfo.base_paddr (0x18000000 after
//   BufInfo_Init); C3Di_UpdateContext(); then the 15 single-word writes that end drawTriangles.
// C3Di_UpdateContext, for the dirty state this path handles, in this order:
//   BufInfo: C3Di_BufInfoBind: 0x200 <- base_paddr >> 3; 0x203.. incremental <- 36 words of buffers[12].
//   Textures: for unit 0..2 with a bound texture and a dirty flag, C3Di_SetTex: 5 incremental words
//   (border, dim, param, lodParam, phys(data) >> 3) at 0x81/0x91/0x99, then the format at
//   0x8E/0x96/0x9E. Then texConfig = (texConfig & ~7) | bound units | BIT(16); TEXUNIT_CONFIG (0x80)
//   mask 0xB <- texConfig; texConfig &= ~BIT(16); 0x80 mask 0x4 <- BIT(16); 0x8B <- texShadow.
//   Uniforms (C3D_UpdateUniforms, vertex stage): for each run [i, j) of consecutive dirty float
//   registers, 0x2C0 <- 0x80000000 | i, then 0x2C1 (not incremental) <- C3D_FVUnif[0][i..j) as words.
//
// Why the caller's staging is all citro3d would have pending: the first draw of each pass goes
// through citro3d (the renderer switches pass state there), which consumes everything pending
// before the pass, including program, framebuffer and fixed-attribute state and the program's
// shader constants. From then on a draw takes this path only if nothing but textures, the buffer
// and these uniforms changed since the previous draw, and every one of those changes is staged
// here instead of being given to citro3d. Hence citro3d's dirty flags stay clear between such
// draws, exactly as after the previous C3D_DrawElements.
//
// Private state this path reads: texConfig and texShadow (context +0x110/+0x114), written by C3D_Init,
// C3D_ProcTexBind, C3D_TexShadowParams and C3Di_UpdateContext, and which texture slots are non-null
// (+0x118, the units citro3d enables). It writes back texConfig as C3Di_UpdateContext leaves it.
// Private state left behind: citro3d still records the textures and buffer layout of its own last
// draw. Units bound at that draw stay bound (non-null) and C3Di_SetTex reads a unit only after
// C3D_TexBind set it again; C3Di_BufInfoBind reads the layout only after C3D_GetBufInfo, after which
// every user (renderer, surface effects, citro2d) rebuilds it with BufInfo_Init/BufInfo_Add; the
// base address DrawElements subtracts is BufInfo_Init's constant 0x18000000. After an APT restore
// (HOME menu, sleep) citro3d writes its recorded textures and layout again at the next draw; the
// first world draw of every frame goes through citro3d and binds all three units and the buffer.
// Like C3D_DrawElements, a draw sets the context's draw-used flag, which makes the next frame split
// or frame end flush the framebuffer.
#include "citro3d_fast_draw_3ds.h"

#include <3ds.h>

#include <cstring>

extern "C" {
// citro3d's private context and update function (internal.h). Only the offsets below are used.
extern uint8_t __C3D_Context[];
void C3Di_UpdateContext(void);
}

namespace ds {

namespace {

constexpr uint32_t kContextSize = 0x2D0;  // `nm -S` of the pinned archive's executable
constexpr uint32_t kFlags = 0x20, kTexConfig = 0x110, kTexShadow = 0x114, kTex = 0x118;
constexpr uint32_t kDrawUsed = 1u << 1;  // C3DiF_DrawUsed
constexpr uint32_t kBufInfo = 0x40, kBufInfoSize = sizeof(C3D_BufInfo);
constexpr uint32_t kBufferBase = Citro3dFastDraw::kBufferBase;

inline uint32_t contextWord(uint32_t offset) {
    uint32_t v;
    std::memcpy(&v, __C3D_Context + offset, sizeof(v));
    return v;
}

inline void setContextWord(uint32_t offset, uint32_t v) { std::memcpy(__C3D_Context + offset, &v, sizeof(v)); }

constexpr uint32_t header(uint32_t reg, uint32_t mask) { return (mask << 16) | reg; }

// One GPUCMD_Add with a single parameter.
inline uint32_t* put1(uint32_t* p, uint32_t hdr, uint32_t value) {
    p[0] = value;
    p[1] = hdr;
    return p + 2;
}

// GPUCMD_Add with n >= 2 parameters.
inline uint32_t* putN(uint32_t* p, uint32_t hdr, const uint32_t* v, uint32_t n) {
    p[0] = v[0];
    p[1] = hdr | ((n - 1) << 20);
    std::memcpy(p + 2, v + 1, (n - 1) * sizeof(uint32_t));
    p += n + 1;
    if ((n - 1) & 1) *p++ = 0;
    return p;
}

constexpr uint32_t kTexRegs[Citro3dFastDraw::kUnits] = {0x81, 0x91, 0x99};
constexpr uint32_t kTexType[Citro3dFastDraw::kUnits] = {0x8E, 0x96, 0x9E};

}  // namespace

struct Citro3dFastDraw::Snapshot {
    uint8_t context[kContextSize];
    C3D_FVec fv[2][C3D_FVUNIF_COUNT];
    C3D_IVec iv[2][C3D_IVUNIF_COUNT];
    bool fv_dirty[2][C3D_FVUNIF_COUNT];
    bool iv_dirty[2][C3D_IVUNIF_COUNT];
    u16 bools[2];
    bool bools_dirty[2];
};

bool Citro3dFastDraw::verifyLayout() {
    // Right after C3D_Init: active context, texConfig BIT(12), texShadow 1, no texture bound.
    return (contextWord(kFlags) & 1) && contextWord(kTexConfig) == 0x1000 && contextWord(kTexShadow) == 1 &&
           contextWord(kTex) == 0 && contextWord(kTex + 4) == 0 && contextWord(kTex + 8) == 0;
}

uint32_t Citro3dFastDraw::physical(const void* p) { return osConvertVirtToPhys(p); }

bool Citro3dFastDraw::plainTexture(const C3D_Tex* t) { return ((t->param >> 28) & 7) == 0; }

bool Citro3dFastDraw::hasRoom() const {
    return gpuCmdBuf && gpuCmdBufOffset + kFixedWords + C3D_FVUNIF_COUNT * 6 <= gpuCmdBufSize;
}

void Citro3dFastDraw::vec(int id, float x, float y, float z, float w) {
    C3D_FVec* v = &C3D_FVUnif[GPU_VERTEX_SHADER][id];
    v->x = x;
    v->y = y;
    v->z = z;
    v->w = w;
    uniforms_[id >> 5] |= 1u << (id & 31);
}

void Citro3dFastDraw::mtx4x4(int id, const C3D_Mtx& m) {
    for (int i = 0; i < 4; i++) {
        C3D_FVUnif[GPU_VERTEX_SHADER][id + i] = m.r[i];
        uniforms_[(id + i) >> 5] |= 1u << ((id + i) & 31);
    }
}

void Citro3dFastDraw::texture(int unit, C3D_Tex* t) {
    tex_[unit] = t;
    units_ |= 1u << unit;
}

void Citro3dFastDraw::buffer(const void* data, uint32_t stride, uint32_t attributes, uint64_t permutation) {
    // BufInfo_Add: offset from the base, then the permutation's low word and
    // attribute count << 28 | stride << 16 | the permutation's high bits.
    buf_offset_ = osConvertVirtToPhys(data) - kBufferBase;
    buf_flags_[0] = uint32_t(permutation);
    buf_flags_[1] = (attributes << 28) | (stride << 16) | uint32_t(permutation >> 32);
    buf_ = true;
}

void Citro3dFastDraw::drawTriangles(uint32_t count, uint32_t indices_pa) {
    uint32_t* p = gpuCmdBuf + gpuCmdBufOffset;
    if (buf_) {
        p = put1(p, header(0x200, 0xF), kBufferBase >> 3);
        uint32_t words[36] = {buf_offset_, buf_flags_[0], buf_flags_[1]};
        p = putN(p, header(0x203, 0xF) | 0x80000000u, words, 36);
        buf_ = false;
    }
    if (units_) {
        for (int u = 0; u < kUnits; u++) {
            if (!(units_ & (1u << u))) continue;
            const C3D_Tex* t = tex_[u];
            const uint32_t regs[5] = {t->border, t->dim, t->param, t->lodParam, osConvertVirtToPhys(t->data) >> 3};
            p = putN(p, header(kTexRegs[u], 0xF) | 0x80000000u, regs, 5);
            p = put1(p, header(kTexType[u], 0xF), uint32_t(t->fmt) & 0xF);
        }
        // Enabled units: every slot citro3d holds a texture for, which after its C3D_TexBind would
        // include the staged ones.
        uint32_t enabled = units_;
        for (int u = 0; u < kUnits; u++)
            if (contextWord(kTex + 4 * u)) enabled |= 1u << u;
        units_ = 0;
        const uint32_t config = (contextWord(kTexConfig) & ~7u) | enabled;
        p = put1(p, header(0x80, 0xB), config | 0x10000u);
        p = put1(p, header(0x80, 0x4), 0x10000u);
        p = put1(p, header(0x8B, 0xF), contextWord(kTexShadow));
        setContextWord(kTexConfig, config);
    }
    // Runs of consecutive staged registers in ascending order, as C3D_UpdateUniforms finds them.
    for (uint32_t id = 0; id < C3D_FVUNIF_COUNT;) {
        const uint32_t bits = uniforms_[id >> 5] >> (id & 31);
        if (!bits) {
            id = ((id >> 5) + 1) << 5;
            continue;
        }
        id += uint32_t(__builtin_ctz(bits));
        uint32_t end = id + 1;
        while (end < C3D_FVUNIF_COUNT && ((uniforms_[end >> 5] >> (end & 31)) & 1u)) ++end;
        p = put1(p, header(0x2C0, 0xF), 0x80000000u | id);
        p = putN(p, header(0x2C1, 0xF), reinterpret_cast<const uint32_t*>(&C3D_FVUnif[GPU_VERTEX_SHADER][id]),
                 (end - id) * 4);
        id = end;
    }
    uniforms_[0] = uniforms_[1] = uniforms_[2] = 0;
    p = put1(p, header(0x25E, 0x2), 0x300);                      // PRIMITIVE_CONFIG: GPU_GEOMETRY_PRIM
    p = put1(p, header(0x25F, 0xF), 1);                          // RESTART_PRIMITIVE
    p = put1(p, header(0x227, 0xF), (indices_pa - kBufferBase) | 0x80000000u);  // 16-bit indices
    p = put1(p, header(0x228, 0xF), count);                      // NUMVERTICES
    p = put1(p, header(0x22A, 0xF), 0);                          // VERTEX_OFFSET
    p = put1(p, header(0x229, 0x2), 0x100);                      // GEOSTAGE_CONFIG
    p = put1(p, header(0x253, 0x2), 0x100);                      // GEOSTAGE_CONFIG2
    p = put1(p, header(0x245, 0x1), 0);                          // START_DRAW_FUNC0: drawing
    p = put1(p, header(0x22F, 0xF), 1);                          // DRAWELEMENTS
    p = put1(p, header(0x245, 0x1), 1);                          // START_DRAW_FUNC0: configuration
    p = put1(p, header(0x229, 0x2), 0);
    p = put1(p, header(0x253, 0x2), 0);
    p = put1(p, header(0x231, 0xF), 1);                          // VTX_FUNC: clear the post-vertex cache
    p = put1(p, header(0x25E, 0x8), 0);
    p = put1(p, header(0x25E, 0x8), 0);
    gpuCmdBufOffset = uint32_t(p - gpuCmdBuf);
    setContextWord(kFlags, contextWord(kFlags) | kDrawUsed);
}

Citro3dFastDraw::Snapshot* Citro3dFastDraw::snapshotStorage(int index) {
    static Snapshot s[2];
    return &s[index & 1];
}

void Citro3dFastDraw::flushPending() { C3Di_UpdateContext(); }

uint32_t Citro3dFastDraw::commandOffset(uint32_t* size) {
    *size = gpuCmdBuf ? gpuCmdBufSize : 0;
    return gpuCmdBufOffset;
}

const uint32_t* Citro3dFastDraw::commandWords() { return gpuCmdBuf; }

void Citro3dFastDraw::moveCommands(uint32_t from, uint32_t to, uint32_t count) {
    std::memmove(gpuCmdBuf + to, gpuCmdBuf + from, count * sizeof(uint32_t));
    gpuCmdBufOffset = to + count;
}

void Citro3dFastDraw::capture(Snapshot* s) {
    std::memcpy(s->context, __C3D_Context, kContextSize);
    std::memcpy(s->fv, C3D_FVUnif, sizeof(s->fv));
    std::memcpy(s->iv, C3D_IVUnif, sizeof(s->iv));
    std::memcpy(s->fv_dirty, C3D_FVUnifDirty, sizeof(s->fv_dirty));
    std::memcpy(s->iv_dirty, C3D_IVUnifDirty, sizeof(s->iv_dirty));
    std::memcpy(s->bools, C3D_BoolUnifs, sizeof(s->bools));
    std::memcpy(s->bools_dirty, C3D_BoolUnifsDirty, sizeof(s->bools_dirty));
}

int Citro3dFastDraw::compareState(const Snapshot* s) {
    for (uint32_t i = 0; i < kContextSize; i++) {
        if ((i >= kBufInfo && i < kBufInfo + kBufInfoSize) || (i >= kTex && i < kTex + 4 * kUnits)) continue;
        if (__C3D_Context[i] != s->context[i]) return int(i);
    }
    const uint8_t* fv = reinterpret_cast<const uint8_t*>(C3D_FVUnif);
    const uint8_t* fv_ref = reinterpret_cast<const uint8_t*>(s->fv);
    for (uint32_t i = 0; i < sizeof(s->fv); i++)
        if (fv[i] != fv_ref[i]) return int(0x1000 + i);
    const uint8_t* dirty = reinterpret_cast<const uint8_t*>(C3D_FVUnifDirty);
    const uint8_t* dirty_ref = reinterpret_cast<const uint8_t*>(s->fv_dirty);
    for (uint32_t i = 0; i < sizeof(s->fv_dirty); i++)
        if (dirty[i] != dirty_ref[i]) return int(0x2000 + i);
    if (std::memcmp(C3D_IVUnif, s->iv, sizeof(s->iv)) || std::memcmp(C3D_IVUnifDirty, s->iv_dirty, sizeof(s->iv_dirty)) ||
        std::memcmp(C3D_BoolUnifs, s->bools, sizeof(s->bools)) ||
        std::memcmp(C3D_BoolUnifsDirty, s->bools_dirty, sizeof(s->bools_dirty)))
        return 0x3000;
    return -1;
}

void Citro3dFastDraw::restore(const Snapshot* s) {
    std::memcpy(__C3D_Context, s->context, kContextSize);
    std::memcpy(C3D_FVUnif, s->fv, sizeof(s->fv));
    std::memcpy(C3D_IVUnif, s->iv, sizeof(s->iv));
    std::memcpy(C3D_FVUnifDirty, s->fv_dirty, sizeof(s->fv_dirty));
    std::memcpy(C3D_IVUnifDirty, s->iv_dirty, sizeof(s->iv_dirty));
    std::memcpy(C3D_BoolUnifs, s->bools, sizeof(s->bools));
    std::memcpy(C3D_BoolUnifsDirty, s->bools_dirty, sizeof(s->bools_dirty));
}

}  // namespace ds
