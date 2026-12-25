// Citro3dFastDraw: the command words citro3d 1.7.1-2 writes for a draw, written without citro3d's
// generic path where they are texture units, the attribute buffer and vertex float uniforms.
//
// Reference: the disassembly of the archive pinned in cmake/VerifyCitro3DUniformABI.cmake
// (libcitro3d.a) and libctru 2.6.2 GPUCMD_Add. Recheck every item below on any SDK update.
//
// GPUCMD_Add(header, param, n) writes param[0], header | (n-1) << 20, param[1..n-1], and a zero word
// when n-1 is odd, so every command keeps 8-byte alignment. More than 256 words become several such
// commands with the same header (64 uniform registers each: a palette of 22 bones and more).
//
// C3D_DrawElements(GPU_TRIANGLES, count, C3D_UNSIGNED_SHORT, indices):
//   pa = osConvertVirtToPhys(indices); no draw at all if pa < bufInfo.base_paddr (0x18000000 after
//   BufInfo_Init); C3Di_UpdateContext(); then the 15 single-word writes that end drawTriangles.
// C3Di_UpdateContext, for the dirty state this path handles, in this order:
//   AttrInfo: C3Di_AttrInfoBind(context + 0x28): putAttributes below.
//   BufInfo: C3Di_BufInfoBind: 0x200 <- base_paddr >> 3; 0x203.. incremental <- 36 words of buffers[12].
//   Effect (depth map, alpha test, stencil, depth test, blending, culling): C3Di_EffectBind(context +
//   0xD8): putEffect below.
//   Textures: for unit 0..2 with a bound texture and a dirty flag, C3Di_SetTex: 5 incremental words
//   (border, dim, param, lodParam, phys(data) >> 3) at 0x81/0x91/0x99, then the format at
//   0x8E/0x96/0x9E. Then texConfig = (texConfig & ~7) | bound units | BIT(16); TEXUNIT_CONFIG (0x80)
//   mask 0xB <- texConfig; texConfig &= ~BIT(16); 0x80 mask 0x4 <- BIT(16); 0x8B <- texShadow.
//   Combiner buffer and fog mode/colour (+0x19C, 3 words), fog table (+0x1A8, only written and marked
//   clean while the fog mode is not 0), combiner stages (+0x124, C3Di_TexEnvBind, 5 words each).
//   Fixed attributes (+0x20C, x y z w stored backwards): 0x232 <- index, then C3D_ImmSendAttrib.
//   Uniforms (C3D_UpdateUniforms, vertex stage): for each run [i, j) of consecutive dirty float
//   registers, 0x2C0 <- 0x80000000 | i, then 0x2C1 (not incremental) <- C3D_FVUnif[0][i..j) as words.
//
// Why the caller's staging and the state above are all citro3d would have pending: covers() is false
// while a program, framebuffer, viewport, scissor, light or procedural texture is pending (or gas fog,
// written before every draw), or the program's shader constants and bool uniforms (one public flag says
// both, see citro3d_uniforms_3ds.cpp), so such a draw goes through citro3d, which consumes all of it. The first
// draw after a program change is always one. Texture, buffer and uniform changes of a draw that takes
// this path are staged here instead of being given to citro3d. Float uniforms some earlier code gave to
// citro3d without drawing stay flagged there; citro3d uploads them later from the storage this path
// also writes, so never an outdated value. The exception is a character's palette, which goes from the
// skin matrices straight into the command buffer: the storage keeps an older one. Nobody reads it, as
// every draw of a character brings its own palette, here or through citro3d.
//
// Private state this path reads: the dirty flags (context +0x20), the current program (+0x24), the
// records above, the dirty fixed attributes (+0x208), texConfig and texShadow (+0x110/+0x114), written by
// C3D_Init, C3D_ProcTexBind, C3D_TexShadowParams and C3Di_UpdateContext, and which texture slots are
// non-null (+0x118, the units citro3d enables). It writes back the flags and texConfig as
// C3Di_UpdateContext leaves them.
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

#include "../anim/character.h"

extern "C" {
// citro3d's private context and functions (internal.h). Only the offsets below are used.
extern uint8_t __C3D_Context[];
void C3Di_UpdateContext(void);
}

namespace ds {

namespace {

constexpr uint32_t kContextSize = 0x2D0;  // `nm -S` of the pinned archive's executable
constexpr uint32_t kFlags = 0x20, kProgram = 0x24, kAttrInfo = 0x28, kEffect = 0xD8, kTexConfig = 0x110, kTexShadow = 0x114,
                   kTex = 0x118, kStages = 0x124, kFogMode = 0x19C, kBufferColor = 0x1A0, kFogColor = 0x1A4, kFogTable = 0x1A8,
                   kFixedDirty = 0x208, kFixed = 0x20C;
// C3DiF_*: dirty flags of the context.
constexpr uint32_t kActive = 1u << 0, kDrawUsed = 1u << 1, kAttrInfoDirty = 1u << 2, kEffectDirty = 1u << 4,
                   kFogModeDirty = 1u << 9, kFogTableDirty = 1u << 17, kStageDirty = 1u << 26, kStagesDirty = 0x3Fu << 26;
constexpr uint32_t kCovered = kActive | kDrawUsed | kAttrInfoDirty | kEffectDirty | kFogModeDirty | kFogTableDirty | kStagesDirty;
constexpr uint32_t kGasFog = 7;
constexpr int kStageCount = 6;
constexpr uint32_t kBufInfo = 0x40, kBufInfoSize = sizeof(C3D_BufInfo);
constexpr uint32_t kBufferBase = Citro3dFastDraw::kBufferBase;

inline uint32_t contextWord(uint32_t offset) {
    uint32_t v;
    std::memcpy(&v, __C3D_Context + offset, sizeof(v));
    return v;
}

inline void setContextWord(uint32_t offset, uint32_t v) { std::memcpy(__C3D_Context + offset, &v, sizeof(v)); }

inline uint16_t fixedDirty() {
    uint16_t v;
    std::memcpy(&v, __C3D_Context + kFixedDirty, sizeof(v));
    return v;
}

constexpr uint32_t header(uint32_t reg, uint32_t mask) { return (mask << 16) | reg; }
constexpr uint32_t incremental(uint32_t reg, uint32_t params) { return header(reg, 0xF) | 0x80000000u | ((params - 1) << 20); }

// One GPUCMD_Add with a single parameter, and with two for consecutive registers.
inline uint32_t* put1(uint32_t* p, uint32_t hdr, uint32_t value) {
    p[0] = value;
    p[1] = hdr;
    return p + 2;
}
inline uint32_t* put2(uint32_t* p, uint32_t reg, uint32_t first, uint32_t second) {
    p[0] = first;
    p[1] = incremental(reg, 2);
    p[2] = second;
    p[3] = 0;
    return p + 4;
}

// Newlib's memcpy is a C loop here, 13 instructions for four words.
inline void copyWords(uint32_t* to, const void* source, uint32_t n) {
    const uint32_t* from = static_cast<const uint32_t*>(source);
    for (; n >= 8; n -= 8)
        __asm__ volatile("ldmia %0!, {r3-r10}\n\tstmia %1!, {r3-r10}" : "+r"(from), "+r"(to) :
                         : "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "memory");
    if (n & 4)
        __asm__ volatile("ldmia %0!, {r3-r6}\n\tstmia %1!, {r3-r6}" : "+r"(from), "+r"(to) : : "r3", "r4", "r5", "r6", "memory");
    for (n &= 3; n; --n) *to++ = *from++;
}

// The three rows of one bone, each as w z y x.
inline void copyBone(uint32_t* to, const void* bone) {
    __asm__ volatile(
        "ldmia %0!, {r3-r6}\n\tstr r6, [%1]\n\tstr r5, [%1, #4]\n\tstr r4, [%1, #8]\n\tstr r3, [%1, #12]\n\t"
        "ldmia %0!, {r3-r6}\n\tstr r6, [%1, #16]\n\tstr r5, [%1, #20]\n\tstr r4, [%1, #24]\n\tstr r3, [%1, #28]\n\t"
        "ldmia %0!, {r3-r6}\n\tstr r6, [%1, #32]\n\tstr r5, [%1, #36]\n\tstr r4, [%1, #40]\n\tstr r3, [%1, #44]"
        : "+r"(bone) : "r"(to) : "r3", "r4", "r5", "r6", "memory");
}

// C3Di_BufInfoBind of a layout with one buffer: 0x200, then the 36 words of buffers[12]. The offset and
// the two layout words of buffer 0 are filled in per draw.
constexpr uint32_t kBufferWords[40] = {kBufferBase >> 3, header(0x200, 0xF), 0, incremental(0x203, 36)};
constexpr uint32_t kBufferOffset = 2, kBufferFlags = 4;
// C3D_DrawElements after C3Di_UpdateContext. The index address and count are filled in per draw.
constexpr uint32_t kDrawWords[30] = {
    0x300, header(0x25E, 0x2),  // PRIMITIVE_CONFIG: GPU_GEOMETRY_PRIM
    1,     header(0x25F, 0xF),  // RESTART_PRIMITIVE
    0,     header(0x227, 0xF),  // index address, 16-bit indices
    0,     header(0x228, 0xF),  // NUMVERTICES
    0,     header(0x22A, 0xF),  // VERTEX_OFFSET
    0x100, header(0x229, 0x2),  // GEOSTAGE_CONFIG
    0x100, header(0x253, 0x2),  // GEOSTAGE_CONFIG2
    0,     header(0x245, 0x1),  // START_DRAW_FUNC0: drawing
    1,     header(0x22F, 0xF),  // DRAWELEMENTS
    1,     header(0x245, 0x1),  // START_DRAW_FUNC0: configuration
    0,     header(0x229, 0x2),
    0,     header(0x253, 0x2),
    1,     header(0x231, 0xF),  // VTX_FUNC: clear the post-vertex cache
    0,     header(0x25E, 0x8),
    0,     header(0x25E, 0x8)};
constexpr uint32_t kDrawIndices = 4, kDrawCount = 6;

constexpr uint32_t kTexRegs[Citro3dFastDraw::kUnits] = {0x81, 0x91, 0x99};
constexpr uint32_t kTexType[Citro3dFastDraw::kUnits] = {0x8E, 0x96, 0x9E};
constexpr uint32_t kStageRegs[kStageCount] = {0xC0, 0xC8, 0xD0, 0xD8, 0xF0, 0xF8};

// C3Di_AttrInfoBind.
uint32_t* putAttributes(uint32_t* p) {
    const uint32_t last = contextWord(kAttrInfo + 16) - 1;
    p = put2(p, 0x201, contextWord(kAttrInfo), contextWord(kAttrInfo + 4));
    p = put1(p, header(0x2B9, 0xB), last | 0xA0000000u);
    p = put1(p, header(0x242, 0xF), last);
    return put2(p, 0x2BB, contextWord(kAttrInfo + 8), contextWord(kAttrInfo + 12));
}

// C3Di_EffectBind.
uint32_t* putEffect(uint32_t* p) {
    const uint8_t* e = __C3D_Context + kEffect;
    const uint32_t depth = contextWord(kEffect + 36);
    p = put1(p, header(0x6D, 0xF), e[17]);
    p = put1(p, header(0x40, 0xF), e[16] & 3u);
    p = put2(p, 0x4D, contextWord(kEffect + 8), contextWord(kEffect + 12));
    p[0] = contextWord(kEffect + 24);
    p[1] = incremental(0x104, 4);
    p[2] = contextWord(kEffect + 28);
    p[3] = contextWord(kEffect + 32);
    p[4] = depth;
    p[5] = 0;
    p = put1(p + 6, header(0x126, 0x8), ((0xAF02u >> (depth >> 3 & 14)) & 3) << 24);
    p = put1(p, header(0x103, 0xF), contextWord(kEffect + 40));
    p = put1(p, header(0x101, 0xF), contextWord(kEffect + 44));
    p = put1(p, header(0x102, 0xF), e[48]);
    p = put1(p, header(0x100, 0x7), contextWord(kEffect));
    p = put1(p, header(0x130, 0xF), contextWord(kEffect + 4));
    p = put1(p, header(0x62, 0x1), e[18]);
    p = put1(p, header(0x118, 0xF), e[18]);
    p = put1(p, header(0x61, 0x1), e[19]);
    return put1(p, header(0x6A, 0x7), contextWord(kEffect + 20));
}

// The combiner's part of C3Di_UpdateContext; returns the flags it leaves.
uint32_t putCombiner(uint32_t*& p, uint32_t pending) {
    const uint32_t mode = contextWord(kFogMode);
    if (pending & kFogModeDirty) {
        p = put1(p, header(0xE0, 0x7), mode);
        p = put1(p, header(0xFD, 0xF), contextWord(kBufferColor));
        p = put1(p, header(0xE1, 0xF), contextWord(kFogColor));
        pending &= ~kFogModeDirty;
    }
    if (pending & kFogTableDirty && mode & 7) {
        if (const uint32_t table = contextWord(kFogTable)) {
            const uint32_t* words = reinterpret_cast<const uint32_t*>(uintptr_t(table));
            p = put1(p, header(0xE6, 0xF), 0);
            p[0] = words[0];
            p[1] = header(0xE8, 0xF) | (127u << 20);
            copyWords(p + 2, words + 1, 127);
            p[129] = 0;
            p += 130;
        }
        pending &= ~kFogTableDirty;
    }
    for (int i = 0; i < kStageCount; i++) {
        if (!(pending & kStageDirty << i)) continue;
        const uint32_t stage = kStages + 20 * uint32_t(i);
        p[0] = contextWord(stage);
        p[1] = incremental(kStageRegs[i], 5);
        p[2] = contextWord(stage + 4);
        p[3] = contextWord(stage + 8);
        p[4] = contextWord(stage + 12);
        p[5] = contextWord(stage + 16);
        p += 6;
    }
    return pending & ~kStagesDirty;
}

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

bool Citro3dFastDraw::covers() {
    return !(contextWord(kFlags) & ~kCovered) && !C3D_BoolUnifsDirty[GPU_VERTEX_SHADER] &&
           !C3D_BoolUnifsDirty[GPU_GEOMETRY_SHADER] && (contextWord(kFogMode) & 7) != kGasFog;
}

bool Citro3dFastDraw::programBound(const shaderProgram_s* p) { return contextWord(kProgram) == uint32_t(uintptr_t(p)); }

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

void Citro3dFastDraw::stage(uint32_t id, uint32_t count) {
    for (uint32_t end = id + count; id < end;) {
        const uint32_t bit = id & 31, n = end - id < 32 - bit ? end - id : 32 - bit;
        uniforms_[id >> 5] |= (0xFFFFFFFFu >> (32 - n)) << bit;
        id += n;
    }
}

void Citro3dFastDraw::mtx4x4(int id, const C3D_Mtx& m) {
    stage(uint32_t(id), 4);
    copyWords(reinterpret_cast<uint32_t*>(&C3D_FVUnif[GPU_VERTEX_SHADER][id]), m.r, 16);
}

void Citro3dFastDraw::palette(int id, const Mat34* skin, const uint16_t* bones, uint32_t count) {
    stage(uint32_t(id), count * 3);
    palette_first_ = uint32_t(id);
    palette_end_ = uint32_t(id) + count * 3;
    skin_ = skin;
    bones_ = bones;
}

// Registers from..to as C3D_FVUnif would hold them: w z y x of each, the palette's from the skin matrices.
void Citro3dFastDraw::writeRegisters(uint32_t* out, uint32_t from, uint32_t to) const {
    using Word = uint32_t __attribute__((may_alias));
    const uint32_t first = palette_first_ < from ? from : palette_first_ > to ? to : palette_first_,
                   last = palette_end_ < first ? first : palette_end_ > to ? to : palette_end_;
    copyWords(out, &C3D_FVUnif[GPU_VERTEX_SHADER][from], (first - from) * 4);
    out += (first - from) * 4;
    if (uint32_t left = last - first) {
        const uint16_t* bone = bones_ + (first - palette_first_) / 3;
        for (uint32_t row = (first - palette_first_) % 3; left;) {
            if (!row && left >= 3) {
                copyBone(out, &skin_[*bone++]);
                out += 12;
                left -= 3;
                continue;
            }
            // A command's 64 registers can begin or end inside a bone.
            const Word* v = reinterpret_cast<const Word*>(skin_[*bone].m[row]);
            out[0] = v[3];
            out[1] = v[2];
            out[2] = v[1];
            out[3] = v[0];
            out += 4;
            --left;
            if (++row == 3) {
                row = 0;
                ++bone;
            }
        }
    }
    copyWords(out, &C3D_FVUnif[GPU_VERTEX_SHADER][last], (to - last) * 4);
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
    uint32_t pending = contextWord(kFlags);
    uint32_t* p = gpuCmdBuf + gpuCmdBufOffset;
    if (pending & kAttrInfoDirty) p = putAttributes(p);
    if (buf_) {
        copyWords(p, kBufferWords, 40);
        p[kBufferOffset] = buf_offset_;
        p[kBufferFlags] = buf_flags_[0];
        p[kBufferFlags + 1] = buf_flags_[1];
        p += 40;
        buf_ = false;
    }
    if (pending & kEffectDirty) p = putEffect(p);
    pending &= ~(kAttrInfoDirty | kEffectDirty);
    if (units_) {
        for (int u = 0; u < kUnits; u++) {
            if (!(units_ & (1u << u))) continue;
            const C3D_Tex* t = tex_[u];
            p[0] = t->border;
            p[1] = incremental(kTexRegs[u], 5);
            p[2] = t->dim;
            p[3] = t->param;
            p[4] = t->lodParam;
            p[5] = osConvertVirtToPhys(t->data) >> 3;
            p = put1(p + 6, header(kTexType[u], 0xF), uint32_t(t->fmt) & 0xF);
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
    if (pending & (kFogModeDirty | kFogTableDirty | kStagesDirty)) pending = putCombiner(p, pending);
    if (uint32_t fixed = fixedDirty()) {
        for (; fixed; fixed &= fixed - 1) {
            const uint32_t i = uint32_t(__builtin_ctz(fixed));
            float v[4];
            std::memcpy(v, __C3D_Context + kFixed + 16 * i, sizeof(v));
            p = put1(p, header(0x232, 0xF), i);
            gpuCmdBufOffset = uint32_t(p - gpuCmdBuf);
            C3D_ImmSendAttrib(v[3], v[2], v[1], v[0]);
            p = gpuCmdBuf + gpuCmdBufOffset;
        }
        std::memset(__C3D_Context + kFixedDirty, 0, 2);
    }
    // Runs of consecutive staged registers in ascending order, as C3D_UpdateUniforms finds them.
    for (uint32_t id = 0; id < C3D_FVUNIF_COUNT;) {
        const uint32_t bits = uniforms_[id >> 5] >> (id & 31);
        if (!bits) {
            id = ((id >> 5) + 1) << 5;
            continue;
        }
        id += uint32_t(__builtin_ctz(bits));
        uint32_t end = id;
        do {  // to the first register not staged; shifted-in zeros mean the run goes on in the next word
            const uint32_t clear = ~uniforms_[end >> 5] >> (end & 31);
            if (clear) {
                end += uint32_t(__builtin_ctz(clear));
                break;
            }
            end = ((end >> 5) + 1) << 5;
        } while (end < C3D_FVUNIF_COUNT);
        p = put1(p, header(0x2C0, 0xF), 0x80000000u | id);
        while (id < end) {
            const uint32_t n = end - id < 64 ? end - id : 64;
            uint32_t* words = p + 1;  // in one piece; then the first word trades places with the header
            writeRegisters(words, id, id + n);
            p[0] = words[0];
            p[1] = header(0x2C1, 0xF) | ((n * 4 - 1) << 20);
            p = words + n * 4;
            *p++ = 0;
            id += n;
        }
    }
    uniforms_[0] = uniforms_[1] = uniforms_[2] = 0;
    palette_first_ = palette_end_ = 0;
    copyWords(p, kDrawWords, 30);
    p[kDrawIndices] = (indices_pa - kBufferBase) | 0x80000000u;
    p[kDrawCount] = count;
    p += 30;
    gpuCmdBufOffset = uint32_t(p - gpuCmdBuf);
    setContextWord(kFlags, pending | kDrawUsed);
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

int Citro3dFastDraw::compareState(const Snapshot* s, uint32_t palette, uint32_t palette_count) {
    for (uint32_t i = 0; i < kContextSize; i++) {
        if ((i >= kBufInfo && i < kBufInfo + kBufInfoSize) || (i >= kTex && i < kTex + 4 * kUnits)) continue;
        if (__C3D_Context[i] != s->context[i]) return int(i);
    }
    const uint8_t* fv = reinterpret_cast<const uint8_t*>(C3D_FVUnif);
    const uint8_t* fv_ref = reinterpret_cast<const uint8_t*>(s->fv);
    for (uint32_t i = 0; i < sizeof(s->fv); i++)
        if (fv[i] != fv_ref[i] && i / sizeof(C3D_FVec) - palette >= palette_count) return int(0x1000 + i);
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
