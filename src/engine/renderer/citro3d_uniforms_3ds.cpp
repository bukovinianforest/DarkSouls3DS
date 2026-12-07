// Skips citro3d's uniform upload when no uniform changed since the previous draw call.
//
// C3D_DrawElements and C3D_DrawArrays update the context first, and that calls
// C3D_UpdateUniforms for the vertex stage and for the geometry stage on every draw.
// C3D_UpdateUniforms then tests each of the 96 float-vector dirty flags one byte at a time:
// about 600 instructions per stage when nothing is dirty, which is always the case for the
// geometry stage here and often for the vertex stage. This executable wraps the function
// (-Wl,--wrap=C3D_UpdateUniforms): the wrapper reads the same public flags a word at a time
// and calls citro3d only if one is set, so the GPU command stream is unchanged.
//
// Why "no public flag set" means citro3d would do nothing (citro3d 1.7.1, uniforms.c): besides
// the public flags it only consults a private "shader constants dirty" flag. That flag is set
// in C3Di_LoadShaderUniforms and C3Di_DirtyUniforms, which set C3D_BoolUnifsDirty in the same
// call, and both flags are cleared by the same C3D_UpdateUniforms call. Recheck this on any
// citro3d update.
#include <citro3d.h>

#include <cstdint>
#include <cstring>

static_assert(sizeof(bool) == 1 && C3D_FVUNIF_COUNT == 96 && C3D_IVUNIF_COUNT == 4,
              "reviewed citro3d 1.7.1 byte flags must fit whole word reads");
static_assert(GPU_VERTEX_SHADER == 0 && GPU_GEOMETRY_SHADER == 1,
              "uniform flag arrays have exactly two shader stages");

// Four flags at once; the flag arrays need not be word aligned.
static inline uint32_t flagWord(const bool* flags) {
    uint32_t word;
    std::memcpy(&word, flags, sizeof(word));
    return word;
}

extern "C" void __real_C3D_UpdateUniforms(GPU_SHADER_TYPE type);
extern "C" void __wrap_C3D_UpdateUniforms(GPU_SHADER_TYPE type) {
    const bool* flags = C3D_FVUnifDirty[type];
    const bool* const end = flags + C3D_FVUNIF_COUNT;
    uint32_t dirty = flagWord(C3D_IVUnifDirty[type]) | C3D_BoolUnifsDirty[type];
    for (; !dirty; flags += 16) {
        if (flags == end) return;  // nothing to upload
        dirty = flagWord(flags) | flagWord(flags + 4) | flagWord(flags + 8) | flagWord(flags + 12);
    }
    __real_C3D_UpdateUniforms(type);
}
