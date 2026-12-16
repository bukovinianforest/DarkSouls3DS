// HOST: Renderer::loadCharacter from memory (the debris pack path) against the file overload, on the real
// Renderer with gpu_spy's texture model.
//  A. memory upload: one memory import per texture, no stdio import, tex_ok 1, same GPU byte count as the file path.
//  B. refused import, a null / empty texture and a failing allocation leave the texture unloaded (tex_ok 0) or the
//     load false, with nothing leaked (spy::linear and texture_mock::live empty after free).
//  C. a texture count that differs from the model's is refused.
//  D. loadCharacterAdopting keeps the allocCharacterVertices block as the upload's vertices (no second
//     linear block, freed by freeCharacter) and frees it when the upload fails.
// usage: character_memory_tests <character.dsa> (a character with one texture; tests/converter/dsa_fixture.py)
#include "engine/renderer/renderer.h"
#include "engine/scene/scene.h"
#include "engine/platform/linear_memory_observer.h"
#include <tex3ds.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
extern "C" {u32 __ctru_linear_heap=0x30000000u,__ctru_linear_heap_size=0x01000000u;}
namespace ds {bool ScreenDither::init(){return false;} void ScreenDither::shutdown(){} void ScreenDither::begin(uint32_t,unsigned,unsigned){} bool ScreenDither::beginResolve(C3D_RenderTarget*,uint8_t){return false;} bool ScreenDither::present(C3D_RenderTarget*,const SourceTone*,uint8_t){return false;}}
namespace ds {
bool ScreenImage::init(){return false;} void ScreenImage::shutdown(){} bool ScreenImage::draw(const C3D_Tex&){return false;}
LinearMemorySnapshot observeLinearMemory(uint32_t){return {};}
bool observeLinearReleaseBlocks(const void* const*,uint32_t,uint32_t*,uint32_t){return false;}
MallocFailureSnapshot observeMallocFailure(){return {};}
LinearAllocationStats observeLinearAllocationStats(){return {};}
LinearPhaseStats markLinearPhase(uint32_t){return {};}
uint32_t observeLinearLive(LinearCallerUse*,uint32_t,LinearCallerUse* other){if(other)*other={};return 0;}
void paintMainStack(){}
StackWatermark observeMainStack(){return {};}
}
using namespace ds;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);}}while(0)
int main(int argc,char** argv){
    if(argc!=2){std::fprintf(stderr,"usage: character_memory_tests <character.dsa>\n");return 2;}
    Renderer renderer;CHECK(renderer.init());
    CharacterData c;CHECK(loadCharacter(argv[1],&c)==LoadError::None);CHECK(c.texture_count==1);
    texture_mock::t3x_files=true;texture_mock::accept_import=true;
    // T3X header the mock reads: u16 subtextures, u8 log2 sizes (width 256 = 5, height 128 = 4), u8 format, u8 mips.
    const uint8_t t3x[16]={0,0,uint8_t(5|(4<<3)),0,1};
    const uint8_t* data[1]={t3x};const uint32_t bytes[1]={sizeof(t3x)};
    // A. from memory
    CharacterGpu mem;texture_mock::memory_imports=texture_mock::stdio_imports=0;
    CHECK(renderer.loadCharacter(c,data,bytes,1,&mem));
    CHECK(mem.tex_ok&&mem.tex_ok[0]==1&&texture_mock::memory_imports==1&&texture_mock::stdio_imports==0);
    CHECK(mem.vdat&&mem.gpu_bytes==c.vdat_size+c.textures[0].gpu_bytes&&mem.data==&c);
    // the file overload reaches the same state from a file with the same bytes
    const std::string dir="build/char-mem/files";std::string cmd="mkdir -p "+dir;CHECK(!std::system(cmd.c_str()));
    {FILE* f=std::fopen((dir+"/"+c.textures[0].file+".t3x").c_str(),"wb");CHECK(f);if(f){std::fwrite(t3x,1,sizeof(t3x),f);std::fclose(f);}}
    CharacterGpu file;CHECK(renderer.loadCharacter(c,dir.c_str(),&file));
    CHECK(file.tex_ok[0]==1&&file.gpu_bytes==mem.gpu_bytes&&texture_mock::stdio_imports==1);
    renderer.freeCharacter(&file);
    // B. refused import: loaded without the texture
    CharacterGpu refused;texture_mock::accept_import=false;
    CHECK(renderer.loadCharacter(c,data,bytes,1,&refused));CHECK(refused.tex_ok[0]==0&&refused.gpu_bytes==c.vdat_size);
    renderer.freeCharacter(&refused);texture_mock::accept_import=true;
    // a null pointer or zero bytes leave the texture unloaded without an import
    const uint8_t* none[1]={nullptr};const uint32_t zero[1]={0};CharacterGpu missing;texture_mock::memory_imports=0;
    CHECK(renderer.loadCharacter(c,none,bytes,1,&missing)&&missing.tex_ok[0]==0);renderer.freeCharacter(&missing);
    CHECK(renderer.loadCharacter(c,data,zero,1,&missing)&&missing.tex_ok[0]==0);renderer.freeCharacter(&missing);
    CHECK(texture_mock::memory_imports==0);
    // vertex allocation failure: false, nothing left behind
    CharacterGpu failed;spy::linear_calls=0;spy::linear_fail_at=1;
    CHECK(!renderer.loadCharacter(c,data,bytes,1,&failed));CHECK(!failed.vdat&&!failed.textures);spy::linear_fail_at=0;
    // C. wrong texture count
    CharacterGpu wrong;CHECK(!renderer.loadCharacter(c,data,bytes,2,&wrong));CHECK(!wrong.vdat&&!wrong.textures);
    CHECK(!renderer.loadCharacter(c,nullptr,bytes,1,&wrong));
    // D. adopted vertices: the same linear block (no second one), freed with the upload or on failure
    {
        uint8_t* block=renderer.allocCharacterVertices(c.vdat_size);CHECK(block&&reinterpret_cast<uintptr_t>(block)%16==0);
        if(block)std::memcpy(block,c.vdat,c.vdat_size);
        const size_t linear_after_alloc=spy::linear.size();
        CharacterData copy=c;copy.vdat=block;
        CharacterGpu adopted;CHECK(renderer.loadCharacterAdopting(copy,dir.c_str(),&adopted));
        CHECK(adopted.vdat==block&&adopted.tex_ok&&adopted.tex_ok[0]==1&&adopted.gpu_bytes==mem.gpu_bytes);
        CHECK(spy::linear.size()==linear_after_alloc);  // the texture's staging comes and goes; no vertex copy
        renderer.freeCharacter(&adopted);CHECK(spy::linear.size()==linear_after_alloc-1);
        // an upload refused before it starts (no vertex bytes) still frees the block it was handed
        CharacterData empty=c;empty.vdat=renderer.allocCharacterVertices(c.vdat_size);empty.vdat_size=0;
        CharacterGpu refused_upload;CHECK(!renderer.loadCharacterAdopting(empty,dir.c_str(),&refused_upload)&&!refused_upload.vdat);
        CHECK(spy::linear.size()==linear_after_alloc-1);
        CHECK(!renderer.allocCharacterVertices(0));renderer.freeCharacterVertices(nullptr);
    }
    renderer.freeCharacter(&mem);freeCharacter(&c);renderer.shutdown();
    CHECK(spy::linear.empty());CHECK(texture_mock::live.empty());
    std::printf("%u checks, %u failures\n",checks,failures);
    return failures?1:0;
}
