// System/graphics boundary only. Config, GameApp, log lifecycle and GameRuntime
// are production code. This is not GPU/title rendering or physical APT evidence.
#include "runtime/game_runtime.h"
#include "ui/title_screen_3ds.h"
#include "ui/donation_exit_3ds.h"
#include "app/input_devices_3ds.h"
#include <filesystem>
#include <cstdlib>
namespace ds {
bool Renderer::init(bool,bool,const picascale::UpscaleConfig*){return true;}
void Renderer::shutdown(){}
bool Renderer::setFrameRate(float,bool catch_up){return catch_up;}
float Renderer::beginFrame(){std::abort();}
void Renderer::drawFade(float){std::abort();}
void Renderer::endFrame(){std::abort();}
bool Ndsp3dsBackend::init(){std::abort();}
bool Ndsp3dsStreamer::init(const AmbienceData*,uint32_t,uint32_t){std::abort();}
}
namespace ds::visuals {
bool SurfaceEffects::init(const char*,bool,bool,bool){std::abort();}
uint32_t SurfaceEffects::gpuBytes()const{return 0;}
}
namespace ds::app {
void makeDirs(const char* path){std::error_code error;std::filesystem::create_directories(path,error);}
void InputDevices::initialize(){}
void InputDevices::shutdown(){}
}
namespace ds::ui {
bool UiRenderer3ds::initialize(uint32_t){std::abort();}
bool UiRenderer3ds::setSkin(const UiSkin*){std::abort();}
void UiRenderer3ds::shutdown(){if(ready())std::abort();}
TitleAction runTitleScreen3ds(Renderer&,UiRenderer3ds&,const char*,const char*,TitleOptions*,float,char*,size_t,gameplay::CharacterDraft*,app::InputDevices*){std::abort();}
void showDonationExit3ds(){}
void showCredits3ds(const char*,bool){std::abort();}
}
