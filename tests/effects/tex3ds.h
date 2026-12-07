#pragma once
#include <citro3d.h>
#include <cstdio>
using Tex3DS_Texture=void*;
// GPU allocation boundary only: tests provide tiny dimension/format records.
// This deliberately does not claim T3X decoding or PICA rasterization coverage.
inline Tex3DS_Texture Tex3DS_TextureImportStdio(FILE* f,C3D_Tex* t,void*,bool) {
    unsigned v[3]{};
    return fread(v,sizeof(v),1,f)==1 && C3D_TexInit(t,v[0],v[1],v[2])?t:nullptr;
}
inline void Tex3DS_TextureFree(Tex3DS_Texture){}
