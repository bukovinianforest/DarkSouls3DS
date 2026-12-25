// 3DS backend of the dual-screen UI: replays UiDrawLists with citro2d on top of the game's citro3d
// context. One texture (glyphs from libctru's console font, built-in icons, a white block) uploaded
// once at initialize(); every quad samples it, so a screen is one draw call. The lower screen has
// its own render target (RGB565, no depth buffer) and is drawn only when its content changed:
// the screen keeps showing the last image in frames where nothing is drawn to it.
//
// With a skin (setSkin) its pages are uploaded as further textures: the original-style views draw
// sprites and text from them, and rectangles from the skin's white sprite so that a screen stays on
// as few textures as possible. Lists are replayed in order; each texture change or additive sprite
// starts a new citro2d batch (counted in UiRenderStats::*_batches).
#pragma once

#include <3ds.h>
#include <citro3d.h>

#include "ui_system.h"

namespace ds::ui {

enum class LowerPolicy : uint8_t { OnChange, EveryFrame };

class UiSkin;

struct UiRenderStats {
    uint32_t lower_renders = 0, lower_skipped = 0, upper_renders = 0;
    uint32_t lower_quads = 0, upper_quads = 0;  // last pass
    uint32_t lower_batches = 0, upper_batches = 0;  // last pass: texture or blend changes + 1 (draw calls)
    uint32_t dropped_quads = 0;                 // citro2d's vertex buffer was full
    uint32_t atlas_uploads = 0;
    uint32_t linear_bytes = 0;                  // citro2d buffers + atlas
    uint32_t vram_bytes = 0;                    // lower render target
    bool font = false;                          // false: text drawn as placeholder boxes
    uint32_t skin_pages = 0, skin_uploads = 0;  // setSkin
    uint32_t skin_linear_bytes = 0;             // the skin's textures (linear heap)
    float skin_upload_ms = 0;
    float lower_submit_ms = 0, upper_submit_ms = 0;  // CPU time of the last pass
};

class UiRenderer3ds {
public:
    // After C3D_Init (Renderer::init). max_quads: citro2d objects per frame for both screens.
    bool initialize(uint32_t max_quads = 1024);
    // After the GPU finished (Renderer::waitIdle), before C3D_Fini. Safe to call repeatedly.
    void shutdown();
    bool ready() const { return ready_; }

    // Uploads the pages of a loaded skin (nullptr: frees them; the generic views need none). The
    // skin must stay loaded while it is set (its page texels may be dropped after this returns:
    // UiSkin::releasePageData), and lists built with it are replayed only with it. On
    // failure (unsupported page, out of linear memory) nothing stays uploaded and Sprite/SkinText
    // commands draw nothing. Marks the lower screen for a redraw.
    bool setSkin(const UiSkin* skin);
    const UiSkin* skin() const { return skin_; }

    // Between C3D_FrameBegin and C3D_FrameEnd, after the 3D scene while the top target is bound:
    // the HUD is drawn over it. The 3D renderer sets all of its GPU state again in drawScene.
    void renderUpperHud(DualScreenUI& ui);
    // Between C3D_FrameBegin and C3D_FrameEnd. OnChange: only when ui.lowerRevision() differs
    // from the last drawn one (or after invalidateLower()). Returns true when it drew.
    bool renderLowerScreen(DualScreenUI& ui, LowerPolicy policy = LowerPolicy::OnChange);
    void invalidateLower() { lower_valid_ = false; }  // e.g. something else wrote the framebuffer
    // Any other list (e.g. a debug or help overlay) on the target currently bound, like the HUD.
    void renderOverlay(const UiDrawList& list, bool top = true);
    // Standalone title/menu list, using this backend's existing lower target.
    void renderLowerOverlay(const UiDrawList& list);

    const UiRenderStats& stats() const { return stats_; }

private:
    void beginPass();
    void endPass();
    // skinned: the list was built with skin_ (rectangles then come from its white sprite).
    uint32_t replay(const UiDrawList& list, bool skinned);
    void quad(float x, float y, float w, float h, int tx, int ty, int tw, int th, uint32_t color);
    void texQuad(C3D_Tex* tex, float x, float y, float w, float h, int tx, int ty, int tw, int th, uint32_t color);
    void setAdditive(bool on);
    void releaseSkin();
    int itemCell(uint16_t picture);  // the cell of item_tex_ that holds it, -1: not available

    static constexpr uint32_t kMaxSkinPages = 4;

    C3D_RenderTarget* lower_ = nullptr;
    C3D_Tex atlas_{};
    bool atlas_ok_ = false, c2d_ok_ = false, ready_ = false, font_ = false;
    uint64_t icons_present_ = 0;
    bool lower_valid_ = false;
    uint32_t lower_drawn_rev_ = 0;
    uint32_t clear_ = 0;
    uint32_t quads_ = 0, batches_ = 0;
    const C3D_Tex* last_tex_ = nullptr;
    bool additive_ = false;
    const UiSkin* skin_ = nullptr;
    C3D_Tex skin_tex_[kMaxSkinPages] = {};
    uint32_t skin_tex_count_ = 0;
    int white_page_ = -1, white_x_ = 0, white_y_ = 0;  // a 2x2 texel patch inside util.white
    // Item pictures of the game's catalogue, read when first drawn; the least recently drawn one makes room.
    static constexpr int kItemColumns = 4, kItemCells = 16;
    C3D_Tex item_tex_{};
    bool item_ok_ = false;
    struct ItemCell { int picture = -1; uint32_t pass = 0; } item_cells_[kItemCells];
    uint32_t pass_ = 0;
    UiRenderStats stats_;
};

}  // namespace ds::ui
