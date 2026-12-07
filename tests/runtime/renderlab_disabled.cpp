// CPU gameplay regressions acquire no graphics/UI backend. The actual RenderLab
// renderer and UI are covered in tests/renderlab and native/Azahar validation.
#include "runtime/game_runtime.h"
#include <cstdlib>
namespace ds::runtime {
bool GameRuntime::initializeRenderLab(){if(cfg.renderlab)std::abort();return true;}
void GameRuntime::pollRenderLab(Frame&){if(cfg.renderlab)std::abort();}
void GameRuntime::prepareRenderLabCamera(Frame&){if(cfg.renderlab)std::abort();}
bool GameRuntime::renderLabOpen()const{return false;}
bool GameRuntime::renderLabFrozen()const{return false;}
void GameRuntime::shutdownRenderLab(){if(renderlab_)std::abort();}
}
