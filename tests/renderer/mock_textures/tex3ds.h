#pragma once
#include <citro3d.h>
#include <cstdio>
#include <cstring>
using Tex3DS_Texture=void*;
namespace texture_mock {inline bool fail_vram=false,fail_stdio=false,fail_memory=false;inline unsigned vram_attempts=0,memory_attempts=0;}
namespace texture_mock {inline bool real_t3x=false;}  // files are converted .t3x, not 4-byte fixtures
// The header of a converted .t3x as citro3d's importer reads it: u16 subtextures, u8 log2 sizes
// (3 + 3 bits) and type, u8 GPU format, u8 mip levels; 12 bytes per subtexture; then a 4-byte
// compression header (type 0: stored) and the texels. Stored files must hold the whole mip chain.
inline Tex3DS_Texture importConverted(FILE* file,C3D_Tex* t) {
 uint8_t h[5];if(std::fread(h,5,1,file)!=1)return nullptr;
 static const uint8_t bits[14]={32,24,16,16,16,16,16,8,8,8,4,4,4,8};if(h[3]>13)return nullptr;
 const unsigned w=1u<<((h[2]&7)+3),hh=1u<<(((h[2]>>3)&7)+3),subs=h[0]|h[1]<<8;
 uint32_t bytes=0;for(unsigned l=0;l<=h[4];++l)bytes+=(uint32_t(w)*hh*bits[h[3]]/8)>>(2*l);
 if(std::fseek(file,long(subs*12),SEEK_CUR))return nullptr;
 uint8_t c[4];if(std::fread(c,4,1,file)!=1)return nullptr;
 if(c[0]==0 && uint32_t(c[1]|c[2]<<8|c[3]<<16)!=bytes)return nullptr;
 if(!C3D_TexInitSized(t,w,hh,bytes,h[4]))return nullptr;
 if(c[0]==0 && std::fread(t->data,1,bytes,file)!=bytes){C3D_TexDelete(t);return nullptr;}
 return reinterpret_cast<void*>(1);
}
inline Tex3DS_Texture Tex3DS_TextureImportStdio(FILE* file,C3D_Tex* t,void*,bool vram) {
 if(vram)++texture_mock::vram_attempts;
 if(texture_mock::real_t3x)return importConverted(file,t);
 uint16_t dims[2];if(std::fread(dims,sizeof(dims),1,file)!=1||!C3D_TexInit(t,dims[0],dims[1],GPU_RGBA8))return nullptr;
 if(vram && texture_mock::fail_vram){C3D_TexDelete(t);return nullptr;}
 if(texture_mock::fail_stdio){C3D_TexDelete(t);return nullptr;}
 return reinterpret_cast<void*>(1);
}
inline Tex3DS_Texture Tex3DS_TextureImport(const void* data,size_t size,C3D_Tex* t,void*,bool vram) {
 ++texture_mock::memory_attempts;if(size!=4)return nullptr;uint16_t dims[2];std::memcpy(dims,data,4);
 if(!C3D_TexInit(t,dims[0],dims[1],GPU_RGBA8))return nullptr;
 if(texture_mock::fail_memory || (vram && texture_mock::fail_vram)){C3D_TexDelete(t);return nullptr;}
 return reinterpret_cast<void*>(1);
}
inline void Tex3DS_TextureFree(Tex3DS_Texture){}
