#include "ui_renderer_3ds.h"

#include <citro2d.h>

#include <cstdlib>
#include <cstring>
#include <new>

#include "ui_icons.h"
#include "ui_input.h"
#include "ui_layout.h"
#include "ui_skin.h"
#include "gameplay/progression/item_catalog.h"

namespace ds::ui {

static_assert(hid::kA == KEY_A && hid::kB == KEY_B && hid::kSelect == KEY_SELECT && hid::kStart == KEY_START, "HID bits");
static_assert(hid::kDRight == KEY_DRIGHT && hid::kDLeft == KEY_DLEFT && hid::kDUp == KEY_DUP && hid::kDDown == KEY_DDOWN,
              "HID bits");
static_assert(hid::kR == KEY_R && hid::kL == KEY_L && hid::kX == KEY_X && hid::kY == KEY_Y && hid::kTouch == KEY_TOUCH,
              "HID bits");
static_assert(hid::kZL == KEY_ZL && hid::kZR == KEY_ZR, "HID bits");
static_assert(rgba(1, 2, 3, 4) == C2D_Color32(1, 2, 3, 4), "colour packing");

namespace {


float msSince(u64 t0) { return float(svcGetSystemTick() - t0) / float(SYSCLOCK_ARM11 / 1000); }

u32 transferOutFormat(GSPGPU_FramebufferFormat f) {
    switch (f) {
        case GSP_RGBA8_OES: return GX_TRANSFER_FMT_RGBA8;
        case GSP_RGB565_OES: return GX_TRANSFER_FMT_RGB565;
        case GSP_RGB5_A1_OES: return GX_TRANSFER_FMT_RGB5A1;
        case GSP_RGBA4_OES: return GX_TRANSFER_FMT_RGBA4;
        default: return GX_TRANSFER_FMT_RGB8;  // GSP_BGR8_OES, gfxInitDefault()
    }
}

}  // namespace

bool UiRenderer3ds::initialize(uint32_t max_quads) {
    shutdown();
    const size_t linear_before = linearSpaceFree();
    const size_t vram_before = vramSpaceFree();
    if (!C2D_Init(max_quads)) return false;
    c2d_ok_ = true;

    // Lower screen: RGB565 colour, no depth buffer; the transfer converts to the screen's format
    // (BGR8 after gfxInitDefault, RGB565 after consoleInit).
    lower_ = C3D_RenderTargetCreate(240, 320, GPU_RB_RGB565, -1);
    if (!lower_) return shutdown(), false;
    const u32 flags = GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) |
                      GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGB565) |
                      GX_TRANSFER_OUT_FORMAT(transferOutFormat(gfxGetScreenFormat(GFX_BOTTOM))) |
                      GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO);
    C3D_RenderTargetSetOutput(lower_, GFX_BOTTOM, GFX_LEFT, flags);
    const uint32_t bg = layout::kBackground;  // packed for the 16-bit buffer (written raw)
    clear_ = ((bg & 0xF8) << 8) | ((bg >> 5) & 0x7E0) | ((bg >> 19) & 0x1F);

    // The atlas, built on the CPU and tiled straight into the texture: one upload, ever.
    if (!C3D_TexInit(&atlas_, UiAtlasLayout::kWidth, UiAtlasLayout::kHeight, GPU_LA4)) return shutdown(), false;
    atlas_ok_ = true;
    UiAtlasImage* image = static_cast<UiAtlasImage*>(std::malloc(sizeof(UiAtlasImage)));
    if (!image) return shutdown(), false;
    new (image) UiAtlasImage();
    const PrintConsole* console = consoleGetDefault();
    const ConsoleFont* font = console ? &console->font : nullptr;
    const bool have_font = font && font->gfx && font->asciiOffset == 0 && font->numChars > 0 && font->numChars <= 256;
    font_ = image->build(have_font ? font->gfx : nullptr, have_font ? font->numChars : 0) && have_font;
    if (!font_) image->build(nullptr, 0);  // icons and the white block without glyphs
    icons_present_ = 0;
    for (uint16_t icon = 1; icon <= UiAtlasLayout::kMaxIcons && icon < 64; ++icon)
        if (image->iconPresent(icon)) icons_present_ |= uint64_t(1) << icon;
    tileTexture8(image->linear(), UiAtlasLayout::kWidth, UiAtlasLayout::kHeight, static_cast<uint8_t*>(atlas_.data));
    image->~UiAtlasImage();
    std::free(image);
    C3D_TexFlush(&atlas_);
    C3D_TexSetFilter(&atlas_, GPU_NEAREST, GPU_NEAREST);
    C3D_TexSetWrap(&atlas_, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);

    if (gameplay::item_catalog::active() && gameplay::item_catalog::active()->read_icon) {
        constexpr int side = kItemColumns * dsf::kItemIconSize;
        item_ok_ = C3D_TexInit(&item_tex_, side, side, GPU_RGBA4);
        if (item_ok_) {
            C3D_TexSetFilter(&item_tex_, GPU_LINEAR, GPU_LINEAR);
            C3D_TexSetWrap(&item_tex_, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
        }
        for (auto& c : item_cells_) c = ItemCell();
    }

    stats_ = UiRenderStats();
    stats_.atlas_uploads = 1;
    stats_.font = font_;
    stats_.linear_bytes = uint32_t(linear_before - linearSpaceFree());
    stats_.vram_bytes = uint32_t(vram_before - vramSpaceFree());
    lower_valid_ = false;
    ready_ = true;
    return true;
}

void UiRenderer3ds::shutdown() {
    ready_ = false;
    releaseSkin();
    if (atlas_ok_) C3D_TexDelete(&atlas_);
    atlas_ok_ = false;
    if (item_ok_) C3D_TexDelete(&item_tex_);
    item_ok_ = false;
    if (lower_) C3D_RenderTargetDelete(lower_);
    lower_ = nullptr;
    if (c2d_ok_) C2D_Fini();
    c2d_ok_ = false;
}

void UiRenderer3ds::releaseSkin() {
    for (uint32_t i = 0; i < skin_tex_count_; ++i) C3D_TexDelete(&skin_tex_[i]);
    skin_tex_count_ = 0;
    skin_ = nullptr;
    white_page_ = -1;
    stats_.skin_pages = 0;
    stats_.skin_linear_bytes = 0;
}

bool UiRenderer3ds::setSkin(const UiSkin* skin) {
    releaseSkin();
    lower_valid_ = false;
    if (!skin) return true;
    if (!ready_ || !skin->valid() || !skin->hasPageData() || skin->pageCount() == 0 ||
        skin->pageCount() > kMaxSkinPages)
        return false;
    const u64 t0 = svcGetSystemTick();
    const size_t linear_before = linearSpaceFree();
    // The converter wrote the pages already tiled in the GPU's format: a copy each, no conversion.
    for (uint32_t i = 0; i < skin->pageCount(); ++i) {
        const SkinPageRecord& p = skin->page(i);
        C3D_Tex& t = skin_tex_[i];
        if (!C3D_TexInit(&t, p.width, p.height, GPU_TEXCOLOR(p.format))) return releaseSkin(), false;
        skin_tex_count_ = i + 1;
        if (t.size != p.size) return releaseSkin(), false;
        std::memcpy(t.data, skin->pageTexels(i), p.size);
        C3D_TexFlush(&t);
        // Sprites are drawn at their size or stretched (bars, frames): bilinear, with the extruded
        // padding around every sprite keeping its neighbours out.
        C3D_TexSetFilter(&t, GPU_LINEAR, GPU_LINEAR);
        C3D_TexSetWrap(&t, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
    }
    if (const SkinSpriteRecord* w = skin->sprite(SkinSprite::UtilWhite)) {
        if (w->page < skin_tex_count_ && w->w >= 4 && w->h >= 4) {
            white_page_ = w->page;
            white_x_ = w->x + 1;
            white_y_ = w->y + 1;
        }
    }
    skin_ = skin;
    stats_.skin_pages = skin_tex_count_;
    ++stats_.skin_uploads;
    stats_.skin_linear_bytes = uint32_t(linear_before - linearSpaceFree());
    stats_.skin_upload_ms = msSince(t0);
    return true;
}

void UiRenderer3ds::beginPass() {
    C2D_Prepare();
    C2D_SetTintMode(C2D_TintMult);
    // State citro2d leaves to its user (the 3D renderer may have changed any of it this frame).
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);  // painter's order; no depth buffer access
    C3D_AlphaTest(false, GPU_ALWAYS, 0);
    C3D_StencilTest(false, GPU_ALWAYS, 0, 0xFF, 0);
    C3D_FogGasMode(GPU_NO_FOG, GPU_PLAIN_DENSITY, false);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
                   GPU_ONE_MINUS_SRC_ALPHA);
    ++pass_;
    quads_ = 0;
    batches_ = 0;
    last_tex_ = nullptr;
    additive_ = false;
}

void UiRenderer3ds::endPass() {
    C2D_Flush();
    C3D_ProcTexBind(0, nullptr);  // citro2d binds procedural texture 3 for tinting; the 3D path never uses it
}

void UiRenderer3ds::quad(float x, float y, float w, float h, int tx, int ty, int tw, int th, uint32_t color) {
    texQuad(&atlas_, x, y, w, h, tx, ty, tw, th, color);
}

void UiRenderer3ds::texQuad(C3D_Tex* tex, float x, float y, float w, float h, int tx, int ty, int tw, int th,
                            uint32_t color) {
    // Texel rows are stored top row first: row y is at v = 1 - y / height (as tileTexture8 and the
    // converter write them).
    const float iw = 1.0f / tex->width, ih = 1.0f / tex->height;
    const Tex3DS_SubTexture sub = {u16(tw), u16(th), tx * iw, 1.0f - ty * ih, (tx + tw) * iw, 1.0f - (ty + th) * ih};
    if (tex != last_tex_) {  // citro2d starts a new draw call when the texture changes
        last_tex_ = tex;
        ++batches_;
    }
    const C2D_Image img = {tex, &sub};
    C2D_ImageTint tint;
    C2D_PlainImageTint(&tint, color, 1.0f);
    const C2D_DrawParams params = {{x, y, w, h}, {0.0f, 0.0f}, 0.5f, 0.0f};
    if (C2D_DrawImage(img, &params, &tint)) ++quads_;
    else ++stats_.dropped_quads;
}

int UiRenderer3ds::itemCell(uint16_t picture) {
    if (!item_ok_) return -1;
    int oldest = 0;
    for (int i = 0; i < kItemCells; ++i) {
        if (item_cells_[i].picture == picture) {
            item_cells_[i].pass = pass_;
            return i;
        }
        if (item_cells_[i].pass < item_cells_[oldest].pass) oldest = i;
    }
    // A cell drawn in this pass or the one before (the other screen) may still wait in the command list.
    if (item_cells_[oldest].picture >= 0 && item_cells_[oldest].pass + 1 >= pass_) return -1;
    alignas(4) uint8_t texels[gameplay::item_catalog::kIconBytes];
    if (!gameplay::item_catalog::icon(picture, texels)) return -1;
    // Both are stored as 8x8 tiles, top row first.
    constexpr int tiles = dsf::kItemIconSize / 8, bytes = 8 * 8 * 2;
    for (int row = 0; row < tiles; ++row) {
        const int at = (oldest / kItemColumns * tiles + row) * kItemColumns * tiles + oldest % kItemColumns * tiles;
        std::memcpy(static_cast<uint8_t*>(item_tex_.data) + at * bytes, texels + row * tiles * bytes, tiles * bytes);
    }
    C3D_TexFlush(&item_tex_);
    item_cells_[oldest] = {picture, pass_};
    return oldest;
}

void UiRenderer3ds::setAdditive(bool on) {
    if (on == additive_) return;
    C2D_Flush();  // what was queued keeps the blending it was queued with
    if (on) {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
    } else {
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA,
                       GPU_ONE_MINUS_SRC_ALPHA);
    }
    additive_ = on;
    ++batches_;
}

uint32_t UiRenderer3ds::replay(const UiDrawList& list, bool skinned) {
    // A 4x4 patch inside the white block: no filtering at its edges. A skinned list takes its
    // rectangles from the skin's own white sprite instead, so they share the sprites' texture.
    const int wx = UiAtlasLayout::kWhiteX + 2, wy = UiAtlasLayout::kWhiteY + 2;
    C3D_Tex* white_tex = skinned && white_page_ >= 0 ? &skin_tex_[white_page_] : nullptr;
    auto fill = [&](float x, float y, float w, float h, uint32_t c) {
        if (white_tex) texQuad(white_tex, x, y, w, h, white_x_, white_y_, 2, 2, c);
        else quad(x, y, w, h, wx, wy, 4, 4, c);
    };
    const UiSkin* skin = skinned ? skin_ : nullptr;
    for (uint32_t i = 0; i < list.count(); ++i) {
        const DrawCmd& c = list.cmd(i);
        if (additive_ && c.op != DrawOp::Sprite) setAdditive(false);
        switch (c.op) {
            case DrawOp::Rect: fill(c.x, c.y, c.w, c.h, c.color); break;
            case DrawOp::Frame:
                fill(c.x, c.y, c.w, 1, c.color);
                fill(c.x, c.y + c.h - 1, c.w, 1, c.color);
                fill(c.x, c.y + 1, 1, c.h - 2, c.color);
                fill(c.x + c.w - 1, c.y + 1, 1, c.h - 2, c.color);
                break;
            case DrawOp::Text: {
                const char* s = list.textAt(c.text);
                const float cell = float(UiDrawList::kGlyph * c.scale);
                for (uint16_t k = 0; k < c.len; ++k) {
                    const uint8_t ch = uint8_t(s[k]);
                    if (ch == ' ') continue;
                    const float x = c.x + k * cell;
                    if (font_) {
                        int tx, ty;
                        UiAtlasImage::glyphRect(ch, &tx, &ty);
                        quad(x, c.y, cell, cell, tx, ty, 8, 8, c.color);
                    } else {
                        fill(x + c.scale, c.y + c.scale, cell - 2 * c.scale, cell - 2 * c.scale, c.color);
                    }
                }
                break;
            }
            case DrawOp::Icon:
                if (c.icon < 64 && (icons_present_ >> c.icon) & 1) {
                    const int slot = c.icon - 1;
                    quad(c.x, c.y, 16, 16, (slot % UiAtlasLayout::kIconColumns) * kIconSize,
                         UiAtlasLayout::kIconTop + (slot / UiAtlasLayout::kIconColumns) * kIconSize, 16, 16, c.color);
                } else {  // fallback symbol: the category's character in a frame
                    fill(c.x + 1, c.y + 1, 14, 1, layout::kBorder);
                    fill(c.x + 1, c.y + 14, 14, 1, layout::kBorder);
                    fill(c.x + 1, c.y + 2, 1, 12, layout::kBorder);
                    fill(c.x + 14, c.y + 2, 1, 12, layout::kBorder);
                    if (font_) {
                        int tx, ty;
                        UiAtlasImage::glyphRect(uint8_t(c.symbol), &tx, &ty);
                        quad(c.x + 4, c.y + 4, 8, 8, tx, ty, 8, 8, c.color);
                    }
                }
                break;
            case DrawOp::Sprite: {
                const SkinSpriteRecord* r = skin ? skin->spriteAt(c.icon) : nullptr;
                if (!r || r->page >= skin_tex_count_) break;
                setAdditive(r->flags & 1);
                texQuad(&skin_tex_[r->page], c.x, c.y, c.w, c.h, r->x, r->y, r->w, r->h, c.color);
                break;
            }
            case DrawOp::ItemPicture: {
                const int cell = itemCell(c.icon);
                if (cell < 0) break;
                constexpr int side = dsf::kItemIconSize;  // the picture is 27 x 30 in the cell's corner
                texQuad(&item_tex_, c.x, c.y, c.w, c.h, cell % kItemColumns * side, cell / kItemColumns * side, 27, 30, c.color);
                break;
            }
            case DrawOp::SkinText: {
                if (!skin) break;
                const SkinFont font = SkinFont(c.scale);
                const int page = skin->fontPage(font);
                if (page < 0 || uint32_t(page) >= skin_tex_count_) break;
                const char* s = list.textAt(c.text);
                uint32_t pen16 = 0;  // the pen advances in 1/16 pixel; glyphs land on whole pixels
                for (uint16_t k = 0; k < c.len; ++k) {
                    const SkinGlyph* g = skin->glyph(font, uint8_t(s[k]));
                    if (!g) continue;
                    if (g->w && g->h)
                        texQuad(&skin_tex_[page], float(c.x + int((pen16 + 8) >> 4) + g->left), c.y, g->w, g->h, g->x,
                                g->y, g->w, g->h, c.color);
                    pen16 += g->advance16;
                }
                break;
            }
        }
    }
    setAdditive(false);
    return quads_;
}

void UiRenderer3ds::renderUpperHud(DualScreenUI& ui) {
    if (!ready_) return;
    const UiDrawList& list = ui.upperHud();
    if (list.count() == 0) {
        stats_.upper_quads = 0;
        stats_.upper_batches = 0;
        stats_.upper_submit_ms = 0;
        return;
    }
    const u64 t0 = svcGetSystemTick();
    beginPass();
    C2D_SceneSize(GSP_SCREEN_WIDTH, GSP_SCREEN_HEIGHT_TOP, true);  // the top target is still bound
    stats_.upper_quads = replay(list, skin_ && ui.presentationSkin() == skin_);
    stats_.upper_batches = batches_;
    endPass();
    ++stats_.upper_renders;
    stats_.upper_submit_ms = msSince(t0);
}

void UiRenderer3ds::renderOverlay(const UiDrawList& list, bool top) {
    if (!ready_ || list.count() == 0) return;
    beginPass();
    C2D_SceneSize(GSP_SCREEN_WIDTH, top ? GSP_SCREEN_HEIGHT_TOP : GSP_SCREEN_HEIGHT_BOTTOM, true);
    replay(list, skin_ != nullptr);
    endPass();
}

void UiRenderer3ds::renderLowerOverlay(const UiDrawList& list) {
    if (!ready_) return;
    beginPass();
    C3D_RenderTargetClear(lower_, C3D_CLEAR_COLOR, 0x000000FF, 0);
    C2D_SceneBegin(lower_);
    stats_.lower_quads = replay(list, skin_ != nullptr);
    stats_.lower_batches = batches_;
    endPass();
    lower_valid_ = false;
    ++stats_.lower_renders;
}

bool UiRenderer3ds::renderLowerScreen(DualScreenUI& ui, LowerPolicy policy) {
    if (!ready_) return false;
    const UiDrawList& list = ui.lowerScreen();
    if (policy == LowerPolicy::OnChange && lower_valid_ && ui.lowerRevision() == lower_drawn_rev_) {
        ++stats_.lower_skipped;
        return false;
    }
    const u64 t0 = svcGetSystemTick();
    beginPass();
    C3D_RenderTargetClear(lower_, C3D_CLEAR_COLOR, clear_, 0);
    C2D_SceneBegin(lower_);
    stats_.lower_quads = replay(list, skin_ && ui.presentationSkin() == skin_);
    stats_.lower_batches = batches_;
    endPass();
    lower_drawn_rev_ = ui.lowerRevision();
    lower_valid_ = true;
    ++stats_.lower_renders;
    stats_.lower_submit_ms = msSince(t0);
    return true;
}

}  // namespace ds::ui
