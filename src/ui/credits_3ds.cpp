#include "credits_3ds.h"
#include "credits_roll.h"
#include "app/input_devices.h"
#include "engine/assets/scene_file.h"
#include "engine/platform/audio_3ds.h"
#include <3ds.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>

namespace ds::ui {
namespace {
constexpr uint32_t kButtons=KEY_A|KEY_B|KEY_X|KEY_Y|KEY_START|KEY_SELECT|KEY_TOUCH;
constexpr float kLeastSeconds=1;                        // a press meant for the scene before does not skip them
constexpr float kGain=.8f;

struct Free { void operator()(void* p) const { std::free(p); } };
using File=std::unique_ptr<void,Free>;
File readFile(const char* path,size_t* size) {
    FILE* f=std::fopen(path,"rb");
    if(!f)return {};
    File data;
    if(!std::fseek(f,0,SEEK_END)) {
        const long end=std::ftell(f);
        if(end>0 && !std::fseek(f,0,SEEK_SET)) {
            data.reset(std::malloc(size_t(end)));
            if(data && std::fread(data.get(),1,size_t(end),f)!=size_t(end))data.reset();
            *size=size_t(end);
        }
    }
    std::fclose(f);
    return data;
}
struct Music {
    AmbienceData data{};
    Ndsp3dsStreamer streamer;
    ~Music() { streamer.shutdown();if(streamer.workerJoined())freeAmbience(&data); }
    void start(const char* path) {
        if(loadAmbience(path,&data)!=LoadError::None || !streamer.init(&data,22,1))return;
        ndspSetOutputMode(NDSP_OUTPUT_STEREO);
        const float gains[4]={kGain,0,0,kGain};
        if(streamer.startOneShot(0,0))streamer.setGains(0,gains);
    }
};
}
void showCredits3ds(const char* data_root,bool sound) {
    if(aptShouldClose())return;
    char path[160];
    int n=std::snprintf(path,sizeof(path),"%s/ui/credits/credits.cst",data_root);
    if(n<0 || n>=int(sizeof(path)))return;
    size_t size=0;
    const File file=readFile(path,&size);
    CreditsRoll roll;
    if(!roll.open(file.get(),size))return;
    gfxSet3D(false);gfxSetWide(false);
    gfxSetScreenFormat(GFX_TOP,GSP_RGB565_OES);gfxSetScreenFormat(GFX_BOTTOM,GSP_RGB565_OES);
    gfxSetDoubleBuffering(GFX_TOP,true);gfxSetDoubleBuffering(GFX_BOTTOM,true);
    const std::unique_ptr<Music> music(sound?new(std::nothrow) Music:nullptr);
    if(music) {
        n=std::snprintf(path,sizeof(path),"%s/ui/credits/credits.dsb",data_root);
        if(n>0 && n<int(sizeof(path)))music->start(path);
    }
    app::InputEdges edges;
    hidScanInput();edges.update(hidKeysHeld()&kButtons,0,{});
    aptCheckHomePressRejected();
    const u64 start=svcGetSystemTick();
    while(aptMainLoop()) {
        const float time=float(double(svcGetSystemTick()-start)/SYSCLOCK_ARM11);
        if(time>=roll.seconds())break;
        hidScanInput();
        const bool pressed=edges.update(hidKeysHeld()&kButtons,0,{}).down!=0;
        if((pressed && time>kLeastSeconds) || aptCheckHomePressRejected())break;
        u16 width=0,height=0;
        roll.draw(time,reinterpret_cast<uint16_t*>(gfxGetFramebuffer(GFX_TOP,GFX_LEFT,&width,&height)));
        u8* lower=gfxGetFramebuffer(GFX_BOTTOM,GFX_LEFT,&width,&height);
        std::memset(lower,0,size_t(width)*height*2);
        if(music)music->streamer.pump();
        gfxFlushBuffers();gfxSwapBuffers();
        gspWaitForVBlank();gspWaitForVBlank();          // 30 pictures a second, as the film
    }
}
} // namespace ds::ui
