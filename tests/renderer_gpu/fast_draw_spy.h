#pragma once
// Forced into every file of a target: a recording Citro3dFastDraw instead of the host's empty stand-in, so the renderer's
// two submission branches can be compared draw by draw. It writes no command words: those are compared on the console
// (fast_submit=2).
#include "citro3d.h"
#define __3DS__
#include "../../src/engine/renderer/citro3d_fast_draw_3ds.h"
#undef __3DS__
namespace fast_spy {
inline unsigned draws=0;
}
namespace ds {
struct Citro3dFastDraw::Snapshot {};
inline bool Citro3dFastDraw::verifyLayout() { return true; }
inline uint32_t Citro3dFastDraw::physical(const void*) { return kBufferBase; }
inline bool Citro3dFastDraw::plainTexture(const C3D_Tex*) { return true; }
inline bool Citro3dFastDraw::hasRoom() const { return true; }
inline bool Citro3dFastDraw::covers() { return true; }
inline bool Citro3dFastDraw::programBound(const shaderProgram_s*) { return false; }
inline void Citro3dFastDraw::vec(int id, float x, float y, float z, float w) { C3D_FVUnifSet(GPU_VERTEX_SHADER, id, x, y, z, w); }
inline void Citro3dFastDraw::mtx4x4(int id, const C3D_Mtx& m) { C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, id, &m); }
inline void Citro3dFastDraw::palette(int, const Mat34*, const uint16_t*, uint32_t) {}
inline void Citro3dFastDraw::texture(int unit, C3D_Tex* t) { C3D_TexBind(unit, t); }
inline void Citro3dFastDraw::buffer(const void*, uint32_t, uint32_t, uint64_t) {}
inline void Citro3dFastDraw::drawTriangles(uint32_t, uint32_t) { ++fast_spy::draws; C3D_DrawElements(0, 0, 0, nullptr); }
inline Citro3dFastDraw::Snapshot* Citro3dFastDraw::snapshotStorage(int) { return nullptr; }
inline void Citro3dFastDraw::flushPending() {}
inline void Citro3dFastDraw::capture(Snapshot*) {}
inline void Citro3dFastDraw::restore(const Snapshot*) {}
inline int Citro3dFastDraw::compareState(const Snapshot*, uint32_t, uint32_t) { return -1; }
inline uint32_t Citro3dFastDraw::commandOffset(uint32_t* size) { *size = 0; return 0; }
inline const uint32_t* Citro3dFastDraw::commandWords() { return nullptr; }
inline void Citro3dFastDraw::moveCommands(uint32_t, uint32_t, uint32_t) {}
}  // namespace ds
