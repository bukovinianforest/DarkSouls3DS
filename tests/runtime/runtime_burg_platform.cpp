// M7.5 CPU world host boundary: GPU/DSP/APT/physical I/O are not modeled.
// All actor, AI, event, damage and movement code is linked from production sources.
#include "runtime/game_runtime.h"
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>
namespace host_graphics {static std::unordered_map<void*,uint32_t> blobs;static size_t live=0,peak=0;size_t liveBytes(){return live;}size_t peakBytes(){return peak;}}
namespace { [[noreturn]] void unexpected(const char* name){std::fprintf(stderr,"unexpected host service: %s\n",name);std::abort();} }
// A fixture that drives a source cinematic opts in: its fade frames and streaming preloads become no-ops
// (CPU only: no geometry is reloaded). Every other fixture keeps them as unexpected services.
namespace runtime_host { bool allow_cinematic_frames = false; }
// Character uploads that hold a CharacterData (live: not yet freed), for the GPU lifetime tests.
namespace runtime_host { int character_gpu_live = 0; int character_gpu_uploads = 0; }
// The CPU vertex bytes of the last character upload (copied at the call: the caller may free them after).
namespace runtime_host { std::vector<uint8_t> last_character_vdat; }
// Vertex blocks from allocCharacterVertices: live ones, and the last one an upload adopted.
namespace runtime_host { int character_vertices_live = 0; const uint8_t* last_adopted_vertices = nullptr; bool adopting = false; }
// Textures of characters imported one by one from memory.
namespace runtime_host { int character_textures_from_memory = 0; }
// A model name whose character upload fails as out of GPU memory (null: none fails).
namespace runtime_host { const char* fail_character_upload = nullptr; int character_upload_refusals = 0; }
// No linear block for a character's vertices: allocCharacterVertices fails.
namespace runtime_host { bool no_character_vertices = false; }
namespace ds::app {
// Normalized HOST HID edges; no emulated physical input-device service.
DeviceInput InputDevices::scan(){return {hidKeysHeld(),hidKeysDown(),hidKeysUp(),{},false};}

#ifndef DS_GAMEAPP_STARTUP_HOST
void GameApp::shutdown() {}
#endif
void* allocateRemoBytes(size_t bytes){return std::malloc(bytes);}
void releaseRemoBytes(void* p){std::free(p);}
#ifndef DS_GAMEAPP_STARTUP_HOST
void logf(const char* fmt,...){va_list ap;va_start(ap,fmt);std::vprintf(fmt,ap);std::putchar('\n');va_end(ap);}
void AppLog::stop(uint32_t,uint32_t){if(started_)unexpected("AppLog initialized in input test");}
#endif
}
namespace ds {
void* Renderer::allocGeometry(uint32_t bytes){void* p=nullptr;if(posix_memalign(&p,16,bytes))return nullptr;host_graphics::blobs[p]=bytes;host_graphics::live+=bytes;host_graphics::peak=std::max(host_graphics::peak,host_graphics::live);return p;}
void Renderer::freeGeometry(void* p){if(!p)return;auto it=host_graphics::blobs.find(p);if(it==host_graphics::blobs.end())unexpected("unowned geometry free");host_graphics::live-=it->second;host_graphics::blobs.erase(it);std::free(p);}
void Renderer::geometryWritten(void*,uint32_t){} // CPU surrogate: no PICA200 execution or cache flush.
void Renderer::geometryEvent(ResourceOp,uint32_t,int,void*,uint32_t){}
bool TextureCache::acquire(uint32_t){return true;} // Texture pixel upload is outside CPU acceptance.
void TextureCache::release(uint32_t){}
bool TextureCache::importPending(uint32_t)const{return false;} // acquire never refuses here
bool TextureCache::ready(uint32_t)const{return true;} // acquire completes at once here
bool TextureCache::hold(uint32_t){return true;}
bool TextureCache::beginBackgroundRead(uint32_t,TextureRead*){return false;}
void TextureCache::finishBackgroundRead(uint32_t,bool,uint32_t){}
void Ndsp3dsBackend::shutdown(){if(ready_)unexpected("DSP acquired");}
void Ndsp3dsBackend::streamFrom(const char*,uint32_t,uint32_t){unexpected("DSP stream");}
bool Ndsp3dsBackend::resident(uint32_t)const{unexpected("DSP resident");}
void Ndsp3dsBackend::want(uint32_t){unexpected("DSP want");}
// The streamed bank is not opened by these suites: only its destructor runs.
void SlotReader::stop(){}
SlotReader::Stats SlotReader::stats()const{return {};}
void Ndsp3dsBackend::update(){unexpected("DSP update");}
bool Ndsp3dsSampleReader::request(uint32_t,uint32_t,uint32_t,uint8_t*){unexpected("sample read");}
SampleReader::State Ndsp3dsSampleReader::state(uint32_t){unexpected("sample read state");}
bool Ndsp3dsBackend::upload(const SoundBankData&){unexpected("DSP upload");}
void Ndsp3dsBackend::release(){unexpected("DSP release");}
bool Ndsp3dsBackend::start(uint32_t,uint32_t,float,float){unexpected("DSP start");}
bool Ndsp3dsBackend::startLoop(uint32_t,uint32_t,float,float){unexpected("DSP loop start");}
void Ndsp3dsBackend::setGains(uint32_t,float,float){unexpected("DSP gains");}
void Ndsp3dsBackend::stop(uint32_t){unexpected("DSP stop");}
bool Ndsp3dsBackend::playing(uint32_t)const{unexpected("DSP playing");}
bool Ndsp3dsBackend::overlayReserve(uint32_t){unexpected("DSP overlay reserve");}
bool Ndsp3dsBackend::overlayCommit(const SoundBankData&){unexpected("DSP overlay commit");}
bool Ndsp3dsBackend::overlayRelease(){unexpected("DSP overlay release");}
void Ndsp3dsStreamer::shutdown(){if(ready_)unexpected("streamer acquired");}
bool Ndsp3dsStreamer::start(uint32_t,uint32_t,uint32_t){unexpected("stream start");}
bool Ndsp3dsStreamer::startIntroLoop(uint32_t,uint32_t,uint32_t){unexpected("stream intro");}
bool Ndsp3dsStreamer::startOneShot(uint32_t,uint32_t){unexpected("stream oneshot");}
void Ndsp3dsStreamer::stop(uint32_t){unexpected("stream stop");}
void Ndsp3dsStreamer::setGains(uint32_t,const float[4]){unexpected("stream gains");}
void Ndsp3dsStreamer::pump(){unexpected("stream pump");}
void ThreadedBlobReader::stop(){if(thread_)unexpected("reader acquired");}
bool ThreadedBlobReader::submit(const SceneData*,uint32_t,int,uint8_t*,bool){unexpected("reader submit");}
bool ThreadedBlobReader::submitFile(const TextureRead&){unexpected("reader file");}
ThreadedBlobReader::FileStats ThreadedBlobReader::fileStats()const{if(thread_)unexpected("reader stats after acquisition");return {};}
int ThreadedBlobReader::poll(){unexpected("reader poll");}
void ThreadedBlobReader::wait(){unexpected("reader wait");}
bool ThreadedBlobReader::enqueue(const SceneData*,uint32_t,int,uint8_t*,bool){unexpected("reader enqueue");}
int ThreadedBlobReader::pollQueued(uint32_t){unexpected("reader queue poll");}
}

namespace ds {
bool Renderer::bindScene(const SceneData*,const char*,const RenderSettings& settings){settings_=settings;return true;}
void Renderer::setViewRange(float zfar,float fog_far,float clear){settings_.zfar=zfar;settings_.fog_far=fog_far;settings_.fog_wall_clear=clear;}
void Renderer::unbindScene(){}
bool Renderer::setDiagnostics(const RenderDebugSettings&){return false;}
bool Renderer::setSubmitSplit(uint32_t draws){return !draws;} // no GX queue on the host
int Renderer::setFastSubmit(int){return 0;} // no citro3d command buffer on the host
// No upload without CPU vertices (released upload data).
bool Renderer::beginCharacterUpload(const CharacterData& data,CharacterGpu* gpu,bool adopt){*gpu={};
    if(!data.vdat || !data.vdat_size){if(adopt)freeCharacterVertices(const_cast<uint8_t*>(data.vdat));return false;}
    if(::runtime_host::linear_heap) { // as the renderer's: the vertices' block, and the bytes the upload holds
        if(!adopt && !(gpu->vdat=allocCharacterVertices(data.vdat_size)))return false;
        gpu->gpu_bytes=data.vdat_size;
    }
    if(adopt){gpu->vdat=const_cast<uint8_t*>(data.vdat);::runtime_host::last_adopted_vertices=data.vdat;}
    gpu->data=&data;
    ::runtime_host::last_character_vdat.assign(data.vdat,data.vdat+data.vdat_size);++::runtime_host::character_gpu_live;++::runtime_host::character_gpu_uploads;return true;}
// One texture of the upload: its bytes on the console, no pixels. Those read into memory are counted.
bool Renderer::importCharacterTexture(const CharacterData& data,uint32_t i,FILE* file,const uint8_t* memory,uint32_t bytes,CharacterGpu* gpu){
    if(!file && !(memory && bytes))unexpected("texture without a source");
    if(memory)++::runtime_host::character_textures_from_memory;
    if(::runtime_host::linear_heap)gpu->gpu_bytes+=data.textures[i].gpu_bytes;
    return true;}
bool Renderer::loadCharacter(const CharacterData& data,const char* dir,CharacterGpu* gpu,const CharacterGpu*,const char*){*gpu={};
    if(!data.vdat || !data.vdat_size)return false;
    if(const char* fail=::runtime_host::fail_character_upload) {
        const size_t n=std::strlen(dir),f=std::strlen(fail);
        if(n>=f+1 && dir[n-f-1]=='/' && !std::strcmp(dir+n-f,fail)){++::runtime_host::character_upload_refusals;return false;}
    }
    if(!beginCharacterUpload(data,gpu,::runtime_host::adopting))return false;
    if(::runtime_host::linear_heap)for(uint32_t t=0;t<data.texture_count;++t)gpu->gpu_bytes+=data.textures[t].gpu_bytes;
    return true;}
uint8_t* Renderer::allocCharacterVertices(uint32_t bytes){
    if(::runtime_host::no_character_vertices)return nullptr;
    auto* p=static_cast<uint8_t*>(::runtime_host::linear_heap?::runtime_host::linear_heap->allocate(bytes,16)
                                                            :std::aligned_alloc(16,(size_t(bytes)+15)&~size_t(15)));
    if(p)++::runtime_host::character_vertices_live;
    return p;}
void Renderer::freeCharacterVertices(uint8_t* vertices){if(vertices)--::runtime_host::character_vertices_live;linearFree(vertices);}
bool Renderer::loadCharacterAdopting(const CharacterData& data,const char* dir,CharacterGpu* gpu){
    ::runtime_host::adopting=true;const bool ok=loadCharacter(data,dir,gpu);::runtime_host::adopting=false;
    if(!ok)freeCharacterVertices(const_cast<uint8_t*>(data.vdat));
    return ok;}
void Renderer::freeCharacter(CharacterGpu* gpu){if(gpu->data)--::runtime_host::character_gpu_live;freeCharacterVertices(gpu->vdat);*gpu={};}
void Renderer::waitIdle(){}
bool Renderer::setWorldLighting(const LightingSystem*){return true;}
void Renderer::setFogOverride(const FogOverride*,const FogOverride*){}
bool ThreadedBlobReader::start(const char*){unexpected("background geometry reads");}
}
namespace runtime_host {
// Burg music: a CPU model of the music streamer's one intro+loop slot in place of the DSP (no samples).
struct MusicStream final : ds::StreamBackend {
    bool on = false;
    uint32_t slotCount() const override { return 1; }
    bool start(uint32_t, uint32_t, uint32_t) override { return false; }
    bool startIntroLoop(uint32_t slot, uint32_t, uint32_t) override { on = slot == 0; return on; }
    bool active(uint32_t slot) const override { return slot == 0 && on; }
    void stop(uint32_t) override { on = false; }
    void setGains(uint32_t, const float[4]) override {}
    void pump() override {}
};
MusicStream music;
uint32_t music_sound = 0, music_opens = 0;  // the source sound BossMusic was last opened on, opens so far
}
namespace ds::runtime {
#ifndef DS_GAMEAPP_STARTUP_HOST
// Burg music track open (production: runtime_map_audio.cpp re-opens the DSP streamer): BossMusic on the CPU
// model, with the production source-data checks of BossMusic::init.
bool GameRuntime::openMusicTrack(const AmbienceData& data, uint32_t sound) {
    map_.boss_music.shutdown();
    runtime_host::music.on = false;
    ++runtime_host::music_opens;
    const bool ok = map_.boss_music.init(&runtime_host::music, data, sound);
    runtime_host::music_sound = ok ? sound : 0;
    return ok;
}
// Map modules reference the crow transfer through virtual hooks (Firelink
// activation, first Asylum departure). These CPU fixtures never call activate()
// or run(), so its GPU fade and streaming preload are not modeled.
void GameRuntime::preloadMap(){if(!runtime_host::allow_cinematic_frames)unexpected("streaming preload");}
#endif
}
#ifndef DS_GAMEAPP_STARTUP_HOST
namespace ds {
float Renderer::beginFrame(){if(!runtime_host::allow_cinematic_frames)unexpected("GPU frame");return 0;}
void Renderer::drawFade(float){if(!runtime_host::allow_cinematic_frames)unexpected("GPU fade");}
void Renderer::endFrame(){if(!runtime_host::allow_cinematic_frames)unexpected("GPU frame");}
}
#endif

namespace ds::visuals {void SurfaceEffects::shutdown(){if(ready()||waterReady()||flameReady())unexpected("surface GPU owner acquired");}}

namespace ds::app {
void fatalScreen(Renderer*,bool,const Config&,const char* message,const char* detail){std::fprintf(stderr,"HOST fatal: %s %s\n",message,detail);std::abort();}
bool writeSnapshotPpm(const char*,const u8*,u16,u16,GSPGPU_FramebufferFormat){unexpected("framebuffer write");}
void releaseSnapshotScreens(ScreenSnapshot* s){if(s->top||s->bottom)unexpected("framebuffer owner acquired");}
}
namespace ds {
StreamReadStats Ndsp3dsStreamer::readStats()const{if(ready_)unexpected("stream stats after DSP acquisition");return {};}
float Ndsp3dsStreamer::starvedMs()const{if(ready_)unexpected("stream stats after DSP acquisition");return 0;}
ThreadedBlobReader::ReadStats ThreadedBlobReader::readStats()const{if(thread_)unexpected("reader stats after acquisition");return {};}
}

// Frozen Opus E API boundary for CPU-only runtime tests.
namespace ds {
bool ThreadedBlobReader::resume(const SceneData*,uint32_t,int,uint8_t*,bool,uint32_t){unexpected("reader resume");}
TextureCache::ImportStats TextureCache::importStats()const{return {};}
}
