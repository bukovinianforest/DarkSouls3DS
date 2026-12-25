#pragma once
// Renderer-internal shortcut for world and character draw calls (citro3d_fast_draw_3ds.cpp; config
// fast_submit).
//
// For every draw citro3d 1.7.1-2 walks its whole context, scans 96 uniform dirty flags and writes
// every command word through a GPUCMD_Add call: about 2000 ARM11 instructions for 30-100 command
// words, and more for the bones of a character. Citro3dFastDraw writes the same words directly into
// the command buffer, in the same order, as C3Di_UpdateContext followed by C3D_DrawElements would.
// The caller stages the texture units, the vertex attribute buffer and the vertex-shader float
// uniforms that change, then calls drawTriangles. Attribute layout, fixed attributes, texture combiner,
// fog and alpha/blend/depth/cull changes are given to citro3d as usual; drawTriangles writes them from
// its context at their place in the stream. Anything else citro3d has pending (program, framebuffer,
// shader constants) needs an ordinary C3D_DrawElements: ask covers() before staging.
//
// State kept coherent with citro3d: uniform values are written into citro3d's own storage
// (C3D_FVUnif) without dirty flags, as if citro3d had just uploaded them; only palette() goes past
// it. citro3d's private copies
// of the bound textures and of the buffer layout are not updated; they are only read again after a
// fresh C3D_TexBind or BufInfo_Init/Add (see the .cpp for the argument), which every drawing path
// in this executable performs before it relies on them.
//
// Available only in the 3DS executable, after verifyLayout() accepted the pinned citro3d archive.
// Host builds (the citro3d spy has no command buffer) get the inline stand-ins at the end of this
// file: verifyLayout() is false there, so the renderer stays on citro3d.
#include <citro3d.h>

#include <cstdint>

namespace ds {

struct Mat34;

class Citro3dFastDraw {
public:
    static constexpr int kUnits = 3;
    // Command words a draw may need besides its uniforms: attributes 12, buffer 40, alpha/blend/depth/cull 34,
    // textures 3*8+6, combiner and fog 6+132+36, fixed attributes 12*6, draw 30.
    static constexpr uint32_t kFixedWords = 400;
    static constexpr uint32_t kBufferBase = 0x18000000;  // BufInfo_Init's attribute buffer base

    // Once, right after C3D_Init: checks citro3d's private context against the reviewed layout.
    static bool verifyLayout();
    // Physical address the GPU reads for a linear/VRAM pointer (0 if none).
    static uint32_t physical(const void* p);
    // True when a texture's unit setup is the one this path writes (2D, as C3D_TexBind accepts).
    static bool plainTexture(const C3D_Tex* t);

    bool hasRoom() const;  // room for a draw with every vertex uniform changed
    // True when citro3d has nothing pending that only its own draw would write.
    static bool covers();
    // `p` is citro3d's current program. Binding it once more would only load its constants again, and
    // covers() is false until they are uploaded.
    static bool programBound(const shaderProgram_s* p);

    // Staging for the next drawTriangles.
    void vec(int id, float x, float y, float z, float w);
    void mtx4x4(int id, const C3D_Mtx& m);
    // Registers `id` on: the three rows of skin[bones[0]], skin[bones[1]], ... for the next
    // drawTriangles only, which reads both arrays. citro3d's storage does not get them.
    void palette(int id, const Mat34* skin, const uint16_t* bones, uint32_t count);
    void texture(int unit, C3D_Tex* t);
    void buffer(const void* data, uint32_t stride, uint32_t attributes, uint64_t permutation);
    // Writes the staged state and a GPU_TRIANGLES draw of `count` 16-bit indices at physical address
    // `indices_pa` (>= 0x18000000, the attribute buffer base). Clears the staging.
    void drawTriangles(uint32_t count, uint32_t indices_pa);

    // fast_submit=2: run a pass through citro3d, then the same pass with this path, compare the words
    // and citro3d's state. flushPending() makes citro3d write everything it has pending
    // (C3Di_UpdateContext), so no dirty state outside the snapshot (citro3d's static shader-constant
    // flag) differs between the runs.
    struct Snapshot;
    static Snapshot* snapshotStorage(int index);  // two snapshots: 0 and 1
    static void flushPending();
    static void capture(Snapshot* s);
    static void restore(const Snapshot* s);
    // -1 if citro3d's state equals `s` except for the records this path does not update (bound
    // textures, buffer layout, the `palette_count` uniform registers from `palette` on); otherwise the
    // first differing byte: context offset, or 0x1000 + offset in the float uniforms, 0x2000 + offset
    // in their dirty flags, 0x3000 for the rest.
    static int compareState(const Snapshot* s, uint32_t palette, uint32_t palette_count);
    static uint32_t commandOffset(uint32_t* size);  // current write position and capacity, in words
    static const uint32_t* commandWords();
    static void moveCommands(uint32_t from, uint32_t to, uint32_t count);  // to < from; ends the buffer there

private:
    void stage(uint32_t id, uint32_t count);
    void writeRegisters(uint32_t* out, uint32_t from, uint32_t to) const;

    uint32_t uniforms_[3] = {};  // staged float-uniform registers, one bit each
    uint32_t palette_first_ = 0, palette_end_ = 0;  // of them, those that come from skin_
    const Mat34* skin_ = nullptr;
    const uint16_t* bones_ = nullptr;
    C3D_Tex* tex_[kUnits] = {};
    uint32_t units_ = 0;         // staged texture units, one bit each
    uint32_t buf_offset_ = 0, buf_flags_[2] = {};
    bool buf_ = false;
};

#ifndef __3DS__
inline bool Citro3dFastDraw::verifyLayout() { return false; }
inline uint32_t Citro3dFastDraw::physical(const void*) { return 0; }
inline bool Citro3dFastDraw::plainTexture(const C3D_Tex*) { return false; }
inline bool Citro3dFastDraw::hasRoom() const { return false; }
inline bool Citro3dFastDraw::covers() { return false; }
inline bool Citro3dFastDraw::programBound(const shaderProgram_s*) { return false; }
inline void Citro3dFastDraw::vec(int, float, float, float, float) {}
inline void Citro3dFastDraw::mtx4x4(int, const C3D_Mtx&) {}
inline void Citro3dFastDraw::palette(int, const Mat34*, const uint16_t*, uint32_t) {}
inline void Citro3dFastDraw::texture(int, C3D_Tex*) {}
inline void Citro3dFastDraw::buffer(const void*, uint32_t, uint32_t, uint64_t) {}
inline void Citro3dFastDraw::drawTriangles(uint32_t, uint32_t) {}
struct Citro3dFastDraw::Snapshot {};
inline Citro3dFastDraw::Snapshot* Citro3dFastDraw::snapshotStorage(int) { return nullptr; }
inline void Citro3dFastDraw::flushPending() {}
inline void Citro3dFastDraw::capture(Snapshot*) {}
inline void Citro3dFastDraw::restore(const Snapshot*) {}
inline int Citro3dFastDraw::compareState(const Snapshot*, uint32_t, uint32_t) { return -1; }
inline uint32_t Citro3dFastDraw::commandOffset(uint32_t* size) { *size = 0; return 0; }
inline const uint32_t* Citro3dFastDraw::commandWords() { return nullptr; }
inline void Citro3dFastDraw::moveCommands(uint32_t, uint32_t, uint32_t) {}
#endif

}  // namespace ds
