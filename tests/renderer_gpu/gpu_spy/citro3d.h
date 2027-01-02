#pragma once
// Calls/ownership spy only. No rasterizer, no emulated PICA, no GPU timing claims.
#include "3ds.h"
#include <array>
#include <vector>
#include <string>
#include <unordered_set>
#include <cassert>
enum {
GPU_RGBA8,GPU_NEAREST,GPU_LINEAR,GPU_REPEAT,GPU_CLAMP_TO_EDGE,
GPU_ADD_MULTIPLY,GPU_ALWAYS,GPU_BLEND_ADD,GPU_BYTE,GPU_CONSTANT,GPU_CULL_BACK_CCW,GPU_CULL_NONE,
GPU_FOG,GPU_GREATER,GPU_INTERPOLATE,GPU_MODULATE,GPU_NO_FOG,GPU_ONE,GPU_ONE_MINUS_SRC_ALPHA,
GPU_PLAIN_DENSITY,GPU_PREVIOUS,GPU_PRIMARY_COLOR,GPU_RB_DEPTH24_STENCIL8,GPU_RB_RGB565,GPU_RB_RGBA5551,
GPU_RB_RGBA8,GPU_REPLACE,GPU_SHORT,GPU_SRC_ALPHA,GPU_TEVOP_RGB_SRC_ALPHA,GPU_TEVOP_RGB_SRC_COLOR,
GPU_TEVSCALE_1=40,GPU_TEVSCALE_2,GPU_TEVSCALE_4,GPU_TEXTURE0,GPU_TEXTURE1,GPU_TEXTURE2,GPU_TRIANGLES,
GPU_TRIANGLE_STRIP,GPU_UNSIGNED_BYTE,GPU_VERTEX_SHADER,GPU_WRITE_ALL,GPU_WRITE_COLOR,GPU_ZERO,
C3D_RGB,C3D_Alpha,C3D_Both,C3D_CLEAR_ALL,C3D_DEFAULT_CMDBUF_SIZE,C3D_FRAME_SYNCDRAW,C3D_UNSIGNED_SHORT,
GPU_ETC1A4,GPU_FLOAT,GPU_DOT3_RGB,GPU_ADD,
GPU_CONSTANT_ALPHA,GPU_ONE_MINUS_CONSTANT_ALPHA,GPU_GEQUAL,GPU_WRITE_DEPTH
};
using C3D_DEPTHTYPE=int;constexpr float C3D_AspectRatioTop=400.f/240;
struct C3D_Tex {void* data=nullptr;uint16_t width=0,height=0;uint32_t size=0;uint8_t maxLevel=0;int filter=GPU_LINEAR,fmt=GPU_RGBA8;};
struct C3D_FrameBuf{};
struct C3D_RenderTarget{C3D_FrameBuf frameBuf;int side=GFX_LEFT;u32 transferFlags=0;bool used=false;};struct C3D_AttrInfo{};struct C3D_BufInfo{};
struct C3D_FVec {float x=0,y=0,z=0,w=0;};struct C3D_Mtx {C3D_FVec r[4];};
struct C3D_FogLut {float data[256]{};};
struct DVLB_s {int DVLE[1];};struct shaderProgram_s {void* vertexShader=nullptr;};
struct C3D_TexEnv {int src[2][3]{{GPU_PREVIOUS,GPU_PREVIOUS,GPU_PREVIOUS},{GPU_PREVIOUS,GPU_PREVIOUS,GPU_PREVIOUS}};int func[2]{GPU_REPLACE,GPU_REPLACE};int scale=GPU_TEVSCALE_1;uint32_t color=0;};
namespace texture_mock {inline std::unordered_set<void*> live;inline unsigned calls=0,fail_at=0;}
namespace spy {
struct State {
    C3D_TexEnv env[6];float uniform[32][4]{};C3D_FogLut fog;
    uint32_t fog_color=0;int fog_mode=GPU_NO_FOG,cutoff=127,cull=GPU_CULL_BACK_CCW;
    bool alpha=false;int filter[3]{GPU_LINEAR,GPU_LINEAR,GPU_LINEAR};
    int blend[6]{};uint32_t blend_color=0;
    bool depth=false;int depth_function=0,depth_write=0;
    bool z_buffer=true;float depth_scale=0,depth_offset=0;
};
inline State state;inline C3D_Tex* bound[3]{};inline std::vector<State> draws;
struct ArrayDraw {State state;int first,count;};
inline std::vector<ArrayDraw> array_draws;
// Opt-in for effect controls: GetTexEnv marks dirty, draw consumes that bit.
// A retained CPU pointer alone does not upload edits made after a draw.
inline bool model_texenv_flush=false,texenv_dirty[6]{};
inline C3D_TexEnv uploaded_env[6];
inline State drawState(){State s=state;if(model_texenv_flush)for(int i=0;i<6;++i){
    if(texenv_dirty[i])uploaded_env[i]=state.env[i];texenv_dirty[i]=false;s.env[i]=uploaded_env[i];}return s;}
inline int location(const char* s){static const char* names[]={"mvp","uvScale","shR","shG","shB","keyDirection","keyColor","dqScale","dqOffset","bones","flow","sway","lampAt","lampScale","lampColor"};for(int i=0;i<15;++i)if(!std::strcmp(s,names[i]))return i;return -1;}
}
inline bool C3D_TexInit(C3D_Tex* t,unsigned w,unsigned h,int fmt){if(++texture_mock::calls==texture_mock::fail_at)return false;t->fmt=fmt;t->size=w*h*(fmt==GPU_ETC1A4?1:4);t->data=std::calloc(t->size,1);if(!t->data)return false;t->width=w;t->height=h;texture_mock::live.insert(t->data);return true;}
inline void C3D_TexDelete(C3D_Tex* t){if(t->data){assert(texture_mock::live.erase(t->data)==1);std::free(t->data);t->data=nullptr;}}
inline u32 C3D_TexCalcTotalSize(u32 n,int level){u32 total=0;for(int i=0;i<=level;++i)total+=n>>(2*i);return total;}
inline void C3D_TexFlush(C3D_Tex*){}
inline void C3D_TexSetFilter(C3D_Tex* t,int filter,int){t->filter=filter;}
inline void C3D_TexSetFilterMipmap(C3D_Tex*,int){}
inline void C3D_TexSetWrap(C3D_Tex*,int,int){}
inline void C3D_TexBind(int u,C3D_Tex* t){spy::bound[u]=t;}
inline bool C3D_Init(int){return true;}inline void C3D_Fini(){}
inline C3D_RenderTarget* C3D_RenderTargetCreate(int,int,int,int){return new C3D_RenderTarget;}
inline void C3D_RenderTargetDelete(C3D_RenderTarget* t){delete t;}
template<class... T>inline void C3D_RenderTargetSetOutput(T...){}
template<class... T>inline void C3D_RenderTargetDetachOutput(T...){}
template<class... T>inline void C3D_FrameBufTransfer(T...){spy::events.push_back({'T',0});}
template<class... T>inline void C3D_RenderTargetClear(T...){}
// libctru's command buffer (words) as citro3d leaves it: C3D_FrameBegin points it at the whole
// buffer, a split moves the base past its list (GPUCMD_Split: a finalize pair, padded to 16 bytes).
// Spy draws write no words; a test adds gpuCmdBufOffset to model a list's size.
namespace spy {constexpr u32 kCmdBufWords=0x40000;inline u32 cmdbuf[kCmdBufWords];}
inline u32* gpuCmdBuf=nullptr;inline u32 gpuCmdBufSize=0,gpuCmdBufOffset=0;
// The renderer's own register writes (the clip plane of the lift): not recorded.
enum {GPUREG_FRAGOP_CLIP=0x47};
inline u32 f32tof24(float){return 0;}
inline void GPUCMD_AddIncrementalWrites(u32,const u32*,u32){}
inline void GPUCMD_AddWrite(u32,u32){}
inline float C3D_GetCmdBufUsage(){return gpuCmdBufSize?float(gpuCmdBufOffset)/float(gpuCmdBufSize):0.0f;}
inline void C3D_FrameBegin(int){++spy::frames;spy::in_frame=true;gpuCmdBuf=spy::cmdbuf;gpuCmdBufSize=spy::kCmdBufWords;gpuCmdBufOffset=0;}
inline void C3D_FrameEnd(int flags){spy::events.push_back({'E',flags});spy::in_frame=false;spy::runCopies();}
inline void C3D_FrameSplit(int flags){
    spy::events.push_back({'S',flags});
    if(!gpuCmdBufOffset)return;  // nothing to split: citro3d queues no list
    const u32 words=(gpuCmdBufOffset+2+3)&~3u;gpuCmdBuf+=words;gpuCmdBufSize-=words;gpuCmdBufOffset=0;
}
inline void C3D_FrameDrawOn(C3D_RenderTarget*){}
// The clock of the screens, for Renderer's frame pacing: these suites leave it off (Renderer::setFrameRate is not called).
inline unsigned C3D_FrameCounter(int){return 0;}
inline void C3D_FrameSync(){}
inline void C3D_FrameRate(float){}
inline float C3D_GetDrawingTime(){return 0;}
inline DVLB_s* DVLB_ParseFile(u32*,size_t){return new DVLB_s;}
inline void DVLB_Free(DVLB_s* p){delete p;}
inline void shaderProgramInit(shaderProgram_s* p){p->vertexShader=p;}
inline void shaderProgramSetVsh(shaderProgram_s*,void*){}
inline void shaderProgramFree(shaderProgram_s*){}
inline int shaderInstanceGetUniformLocation(void*,const char* s){return spy::location(s);}
inline void C3D_BindProgram(shaderProgram_s*){}
inline C3D_TexEnv* C3D_GetTexEnv(int i){spy::texenv_dirty[i]=true;return &spy::state.env[i];}
inline void C3D_TexEnvInit(C3D_TexEnv* e){*e=C3D_TexEnv();}
inline void C3D_TexEnvSrc(C3D_TexEnv* e,int mode,int a,int b,int c){for(int m=0;m<2;++m)if(mode==C3D_Both||mode==(m?C3D_Alpha:C3D_RGB)){e->src[m][0]=a;e->src[m][1]=b;e->src[m][2]=c;}}
inline void C3D_TexEnvFunc(C3D_TexEnv* e,int mode,int f){for(int m=0;m<2;++m)if(mode==C3D_Both||mode==(m?C3D_Alpha:C3D_RGB))e->func[m]=f;}
inline void C3D_TexEnvScale(C3D_TexEnv* e,int,int s){e->scale=s;}
inline void C3D_TexEnvColor(C3D_TexEnv* e,u32 c){e->color=c;}
template<class... T>inline void C3D_TexEnvOpRgb(T...){}
namespace spy {inline unsigned uniform_writes[32]{};inline bool log_uniforms=false;}
inline void C3D_FVUnifSet(int,int loc,float x,float y,float z,float w){if(loc>=0){float a[]={x,y,z,w};++spy::uniform_writes[loc];if(spy::log_uniforms)std::printf("%zu %d %a %a %a %a\n",spy::draws.size(),loc,double(x),double(y),double(z),double(w));std::memcpy(spy::state.uniform[loc],a,sizeof(a));}}
inline void C3D_FVUnifMtx4x4(int,int,const C3D_Mtx*){}
inline C3D_FVec* C3D_FVUnifWritePtr(int,int,int){static C3D_FVec rows[256];return rows;}
inline C3D_AttrInfo* C3D_GetAttrInfo(){static C3D_AttrInfo i;return &i;}
inline C3D_BufInfo* C3D_GetBufInfo(){static C3D_BufInfo i;return &i;}
template<class... T>inline void AttrInfo_Init(T...){}
template<class... T>inline void AttrInfo_AddLoader(T...){}
template<class... T>inline void AttrInfo_AddFixed(T...){}
template<class... T>inline void BufInfo_Init(T...){}
template<class... T>inline void BufInfo_Add(T...){}
template<class... T>inline void C3D_FixedAttribSet(T...){}
inline void C3D_DepthTest(bool enabled,int function,int write){spy::state.depth=enabled;spy::state.depth_function=function;spy::state.depth_write=write;}
namespace spy {inline unsigned depth_maps=0;}
inline void C3D_DepthMap(bool z_buffer,float scale,float offset){++spy::depth_maps;spy::state.z_buffer=z_buffer;spy::state.depth_scale=scale;spy::state.depth_offset=offset;}
inline void C3D_AlphaBlend(int a,int b,int c,int d,int e,int f){const int v[]={a,b,c,d,e,f};std::memcpy(spy::state.blend,v,sizeof(v));}
inline void C3D_BlendingColor(u32 c){spy::state.blend_color=c;}
inline void C3D_AlphaTest(bool on,int,int cutoff){spy::state.alpha=on;spy::state.cutoff=cutoff;}
inline void C3D_CullFace(int c){spy::state.cull=c;}
inline void C3D_FogGasMode(int f,int,bool){spy::state.fog_mode=f;}
inline void C3D_FogColor(u32 c){spy::state.fog_color=c;}
inline void C3D_FogLutBind(C3D_FogLut* lut){spy::state.fog=*lut;}
inline void FogLut_FromArray(C3D_FogLut* lut,const float* f){std::memcpy(lut->data,f,sizeof(lut->data));}
inline float FogLut_CalcZ(float x,float n,float f){return n+(f-n)*x;}
inline void Mtx_Identity(C3D_Mtx* p){*p={};p->r[0].x=p->r[1].y=p->r[2].z=p->r[3].w=1;}
template<class... T>inline void Mtx_PerspTilt(C3D_Mtx* m,T...){Mtx_Identity(m);}
inline void Mtx_Multiply(C3D_Mtx* o,const C3D_Mtx* a,const C3D_Mtx*){*o=*a;}
inline void C3D_DrawElements(int,int,int,const void*){for(int u=0;u<3;++u)spy::state.filter[u]=spy::bound[u]?spy::bound[u]->filter:GPU_LINEAR;spy::draws.push_back(spy::drawState());}
template<class... T>inline void C3D_SetViewport(T...){}
inline void C3D_DrawArrays(int,int first,int count){spy::array_draws.push_back({spy::drawState(),first,count});}
