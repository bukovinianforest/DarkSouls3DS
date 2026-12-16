// The renderer host suites use gpu_spy, which has no ScreenDither/tone pass either: PicaScale's GPU pass
// is unavailable here (init fails, the renderer stays native). PicaScale's own contracts are tested in
// tests/render_style with mock_gpu.
#include "engine/renderer/picascale/picascale_3ds.h"
namespace ds::picascale {
void configureSharpenTev(float) {}
bool ReconstructionPass::init() { return false; }
void ReconstructionPass::shutdown() {}
unsigned ReconstructionPass::draw(const C3D_Tex&, Viewport, UpscaleMode, float, SharpenAxis, const SourceTone*, bool*) {
    return 0;
}
}  // namespace ds::picascale
