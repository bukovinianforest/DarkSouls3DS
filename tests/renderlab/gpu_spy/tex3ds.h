#pragma once
#include "citro3d.h"
#include <cstdio>
#include <vector>
using Tex3DS_Texture=void*;
// Source metadata/geometry are real. Texture decode is a GPU boundary stand-in.
namespace texture_mock { inline bool accept_import=false; }
// t3x_files: the size comes from a converted .t3x header (u16 subtextures, u8 log2 width/height,
// u8 format, u8 mip levels), and a VRAM import takes tex3ds' path (Tex3DSi_ImportCommon): a linear
// staging buffer, C3D_TexLoadImage -> C3D_SyncTextureCopy from it, then linearFree at once.
// fail_memory: the memory importer (a background read's import) fails inside the SDK.
// imported: the destination of every successful import, in order (a slot's C3D_Tex in TextureCache).
namespace texture_mock { inline bool t3x_files=false,fail_memory=false;inline unsigned stdio_imports=0,memory_imports=0;
inline std::vector<const C3D_Tex*> imported; }
inline Tex3DS_Texture importT3xHeader(const uint8_t* h,C3D_Tex* t,bool vram){
    if(!C3D_TexInit(t,1u<<((h[2]&7)+3),1u<<(((h[2]>>3)&7)+3),GPU_RGBA8))return nullptr;
    if(vram){void* staging=linearAlloc(t->size);if(!staging){C3D_TexDelete(t);return nullptr;}spy::syncTextureCopy(staging);linearFree(staging);}
    texture_mock::imported.push_back(t);
    return t;
}
// Opt-in successful GPU allocation stand-in. Does not decode T3X pixels.
inline Tex3DS_Texture Tex3DS_TextureImportStdio(FILE* f,C3D_Tex* t,void*,bool vram){
    if(!texture_mock::t3x_files)return texture_mock::accept_import && C3D_TexInit(t,8,8,GPU_RGBA8)?t:nullptr;
    ++texture_mock::stdio_imports;uint8_t h[5];
    return texture_mock::accept_import && std::fread(h,5,1,f)==1?importT3xHeader(h,t,vram):nullptr;
}
inline Tex3DS_Texture Tex3DS_TextureImport(const void* data,size_t size,C3D_Tex* t,void*,bool vram){
    if(!texture_mock::t3x_files || !texture_mock::accept_import || size<5)return nullptr;
    ++texture_mock::memory_imports;
    return texture_mock::fail_memory?nullptr:importT3xHeader(static_cast<const uint8_t*>(data),t,vram);
}
inline void Tex3DS_TextureFree(Tex3DS_Texture){}
