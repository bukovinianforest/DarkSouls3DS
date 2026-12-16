#pragma once
// CPU API-contract mock, not a PICA renderer/emulator. Compile the real colour pass
// to check lifetimes, frame order and citro3d's non-null texture-unit contract.
#include <cassert>
#include <cstdlib>
#include <cstdint>
#include <utility>
#include <vector>
using u32=uint32_t;
struct C3D_Tex {void* data=nullptr;int filter=0;};
struct C3D_RenderTarget {C3D_Tex* color=nullptr;};
struct DVLE_s {};
struct DVLB_s {DVLE_s DVLE[1];};
struct shaderProgram_s {void* vertexShader=nullptr;};
struct C3D_AttrInfo {};
struct C3D_BufInfo {};
struct C3D_TexEnv {int src[3]{},op[3]{},func=0,scale=1;uint32_t color=0;};
enum {GPU_RGBA8,GPU_L8,GPU_NEAREST,GPU_CLAMP_TO_EDGE,GPU_TEXFACE_2D,
      GPU_RB_DEPTH24_STENCIL8,GPU_REPEAT,C3D_CLEAR_ALL,GPU_FLOAT,
      GPU_SCISSOR_DISABLE,GPU_ALWAYS,GPU_WRITE_COLOR,GPU_CULL_NONE,
      GPU_NO_FOG,GPU_PLAIN_DENSITY,GPU_BLEND_ADD,GPU_ONE,GPU_ZERO,
      C3D_RGB,C3D_Alpha,GPU_TEXTURE0,GPU_TEXTURE1,GPU_ADD_SIGNED,
      GPU_CONSTANT,GPU_REPLACE,GPU_TRIANGLE_STRIP,GPU_PREVIOUS,GPU_MULTIPLY_ADD,GPU_DOT3_RGB,GPU_INTERPOLATE,GPU_MODULATE,GPU_TEVSCALE_2,GPU_SUBTRACT,GPU_TEVOP_RGB_SRC_COLOR,GPU_TEVOP_RGB_SRC_R,GPU_TEVOP_RGB_SRC_G,GPU_TEVOP_RGB_SRC_B,
      GPU_LINEAR,GPU_TEXTURE2,GPU_TEVOP_RGB_ONE_MINUS_SRC_COLOR,GPU_TRIANGLES,C3D_UNSIGNED_BYTE,GPU_VERTEX_SHADER};
namespace mock_gpu {
inline unsigned allocs=0,live=0,fail=0,splits=0,draws=0,viewport_w=0,viewport_h=0,element_draws=0,element_count=0;
inline float uniform[8][4]{};
inline bool fail_uniform=false;
inline C3D_RenderTarget* target=nullptr;
inline std::vector<std::pair<int,C3D_Tex*>> binds;
inline void* alloc(size_t n) {if(++allocs==fail)return nullptr;auto* p=std::calloc(1,n);assert(p);++live;return p;}
inline void free(void* p){if(p){assert(live);--live;std::free(p);}}
inline void reset(unsigned fail_at=0){assert(!live);allocs=splits=draws=viewport_w=viewport_h=element_draws=element_count=0;fail=fail_at;fail_uniform=false;target=nullptr;binds.clear();}
}
inline bool C3D_TexInitVRAM(C3D_Tex* t,int w,int h,int){t->data=mock_gpu::alloc(w*h*4);return t->data;}
inline bool C3D_TexInit(C3D_Tex* t,int w,int h,int){t->data=mock_gpu::alloc(w*h);return t->data;}
inline void C3D_TexDelete(C3D_Tex* t){mock_gpu::free(t->data);t->data=nullptr;}
inline C3D_RenderTarget* C3D_RenderTargetCreateFromTex(C3D_Tex* t,int,int,int){
    assert(t && t->data);auto* r=static_cast<C3D_RenderTarget*>(mock_gpu::alloc(sizeof(C3D_RenderTarget)));
    if(r)r->color=t;
    return r;
}
inline void C3D_RenderTargetDelete(C3D_RenderTarget* t){mock_gpu::free(t);}
inline DVLB_s* DVLB_ParseFile(u32*,unsigned){return static_cast<DVLB_s*>(mock_gpu::alloc(sizeof(DVLB_s)));}
inline void DVLB_Free(DVLB_s* p){mock_gpu::free(p);}
inline void* linearAlloc(size_t n){return mock_gpu::alloc(n);}
inline void linearFree(void* p){mock_gpu::free(p);}
inline void shaderProgramInit(shaderProgram_s*){}
inline void shaderProgramSetVsh(shaderProgram_s*,DVLE_s*){}
inline void shaderProgramFree(shaderProgram_s*){}
inline void C3D_TexBind(int unit,C3D_Tex* texture){
    assert(texture && texture->data); // NULL on unit 1/2 crashes in real citro3d 1.7.1.
    assert(mock_gpu::splits);mock_gpu::binds.emplace_back(unit,texture);
}
inline void C3D_FrameSplit(int){++mock_gpu::splits;}
inline void C3D_FrameDrawOn(C3D_RenderTarget* t){assert(t);mock_gpu::target=t;}
inline void C3D_SetViewport(unsigned,unsigned,unsigned w,unsigned h){mock_gpu::viewport_w=w;mock_gpu::viewport_h=h;}
inline void C3D_DrawArrays(int,int,unsigned count){assert(count==4 && mock_gpu::binds.size()==3);++mock_gpu::draws;}
inline void C3D_DrawElements(int,unsigned count,int,const void* indices){
    assert(indices && mock_gpu::binds.size()==3);++mock_gpu::element_draws;mock_gpu::element_count=count;}
inline int shaderInstanceGetUniformLocation(void*,const char* name){
    if(mock_gpu::fail_uniform)return -1;
    return name[0]=='g'?0:name[1]=='c'?1:2;}  // geo, tcm, tap
inline void C3D_FVUnifSet(int,int loc,float x,float y,float z,float w){
    assert(loc>=0 && loc<8);mock_gpu::uniform[loc][0]=x;mock_gpu::uniform[loc][1]=y;mock_gpu::uniform[loc][2]=z;mock_gpu::uniform[loc][3]=w;}
inline C3D_AttrInfo* C3D_GetAttrInfo(){static C3D_AttrInfo a;return &a;}
inline C3D_BufInfo* C3D_GetBufInfo(){static C3D_BufInfo b;return &b;}
inline C3D_TexEnv* C3D_GetTexEnv(int i){static C3D_TexEnv e[6];assert(i>=0 && i<6);return &e[i];}
inline void C3D_TexSetFilter(C3D_Tex* t,int mag,int){t->filter=mag;}
template<class... T> void C3D_TexSetWrap(T...){}
template<class... T> void C3D_TexFlush(T...){}
template<class... T> void GSPGPU_FlushDataCache(T...){}
template<class... T> void C3D_RenderTargetClear(T...){}
template<class... T> void C3D_BindProgram(T...){}
template<class... T> void AttrInfo_Init(T...){}
template<class... T> void AttrInfo_AddLoader(T...){}
template<class... T> void BufInfo_Init(T...){}
template<class... T> void BufInfo_Add(T...){}
template<class... T> void C3D_SetScissor(T...){}
template<class... T> void C3D_DepthTest(T...){}
template<class... T> void C3D_AlphaTest(T...){}
template<class... T> void C3D_CullFace(T...){}
template<class... T> void C3D_FogGasMode(T...){}
template<class... T> void C3D_AlphaBlend(T...){}
inline void C3D_TexEnvInit(C3D_TexEnv* e){*e={};e->src[0]=GPU_PREVIOUS;e->func=GPU_REPLACE;for(auto& o:e->op)o=GPU_TEVOP_RGB_SRC_COLOR;}
inline void C3D_TexEnvSrc(C3D_TexEnv* e,int mode,int a,int b=0,int c=0){if(mode==C3D_RGB){e->src[0]=a;e->src[1]=b;e->src[2]=c;}}
inline void C3D_TexEnvFunc(C3D_TexEnv* e,int mode,int f){if(mode==C3D_RGB)e->func=f;}
inline void C3D_TexEnvColor(C3D_TexEnv* e,uint32_t c){e->color=c;}
inline void C3D_TexEnvScale(C3D_TexEnv* e,int mode,int s){assert(mode==C3D_RGB && s==GPU_TEVSCALE_2);e->scale=2;}

inline void C3D_TexEnvOpRgb(C3D_TexEnv* e,int a,int b=GPU_TEVOP_RGB_SRC_COLOR,int c=GPU_TEVOP_RGB_SRC_COLOR){e->op[0]=a;e->op[1]=b;e->op[2]=c;}
