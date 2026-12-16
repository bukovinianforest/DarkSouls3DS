// The part of citro3d that citro3d_uniforms_3ds.cpp reads: the public uniform dirty flags.
#pragma once
enum GPU_SHADER_TYPE { GPU_VERTEX_SHADER = 0, GPU_GEOMETRY_SHADER = 1 };
#define C3D_FVUNIF_COUNT 96
#define C3D_IVUNIF_COUNT 4
extern "C" {
extern bool C3D_FVUnifDirty[2][C3D_FVUNIF_COUNT];
extern bool C3D_IVUnifDirty[2][C3D_IVUNIF_COUNT];
extern bool C3D_BoolUnifsDirty[2];
}
