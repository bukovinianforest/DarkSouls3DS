// DualScreenUIDemo: the dual-screen UI on the 3DS with deterministic mock data (ui_demo_data.h).
// No map, boss or other game assets. The engine's Renderer owns citro3d and the top target as in
// the game; every frame it draws its fade quad (world shader program and state) before the UI, so
// the state hand-over in both directions is exercised.
// Controls: START menu, SELECT exit; menu: D-pad, A, B, L/R tabs, touch. Menu closed: X hit the
// boss, Y lock-on, D-pad left/right HP -/+, R spends stamina.
// Config (romfs:/config.ini, then sdmc:/3ds/DualScreenUIDemo/config.ini): autoplay=1 runs the
// scripted session (DemoScript) and exits; autoexit=<s>; policy=every|onchange; console=1 sets the lower
// screen up as the game does (consoleInit: RGB565, single-buffered) before the UI takes it over;
// style=generic|classic|adapted picks the presentation (classic/adapted: the original-UI skin from
// skin=<path>, default sdmc:/3ds/DualScreenUIDemo/ui_original.dsu, built on the PC from the player's
// own game files; without it the generic views stay). Menu closed, not in autoplay: L cycles the style,
// A posts the "item obtained" notice for the Dungeon Cell Key.
// Log: sdmc:/3ds/DualScreenUIDemo/ui_demo.log, written once at exit.
#include <3ds.h>
#include <citro3d.h>
#include <malloc.h>
#include <sys/stat.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../../engine/renderer/renderer.h"
#include "../ui_input.h"
#include "../ui_layout.h"
#include "../ui_renderer_3ds.h"
#include "../ui_skin.h"
#include "../ui_system.h"
#include "ui_demo_data.h"

using namespace ds;
using namespace ds::ui;

extern "C" {
u32 __stacksize__ = 128 * 1024;
}

namespace {

const char* const kDir = "sdmc:/3ds/DualScreenUIDemo";

// The whole log is kept in memory and written at exit: no SD writes while measuring.
char g_log[24 * 1024];
size_t g_log_len = 0;

__attribute__((format(printf, 1, 2))) void logf(const char* fmt, ...) {
    if (g_log_len + 2 >= sizeof(g_log)) return;
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(g_log + g_log_len, sizeof(g_log) - g_log_len - 1, fmt, ap);
    va_end(ap);
    if (n > 0) g_log_len += size_t(n) < sizeof(g_log) - g_log_len - 1 ? size_t(n) : sizeof(g_log) - g_log_len - 1;
    g_log[g_log_len++] = '\n';
}

const char* actionName(UIActionType t) {
    switch (t) {
        case UIActionType::SelectItem: return "SelectItem";
        case UIActionType::UseItem: return "UseItem";
        case UIActionType::EquipItem: return "EquipItem";
        case UIActionType::UnequipItem: return "UnequipItem";
        case UIActionType::AssignQuickSlot: return "AssignQuickSlot";
        default: return "None";
    }
}

// Presentations the demo can switch between.
enum Style { kGeneric, kClassic, kAdapted, kStyleCount };
const char* const kStyleNames[kStyleCount] = {"generic", "classic", "adapted"};

struct Config {
    bool autoplay = false;
    float autoexit = 0;
    bool every_frame = false;
    bool console = false;
    int style = kGeneric;
    char skin[96] = "sdmc:/3ds/DualScreenUIDemo/ui_original.dsu";
};

void readConfig(const char* path, Config* cfg) {
    FILE* f = fopen(path, "r");
    if (!f) return;
    char line[128];
    while (fgets(line, sizeof(line), f)) {
        char key[32], value[64];
        if (sscanf(line, " %31[^= ] = %63s", key, value) != 2 || key[0] == '#') continue;
        if (!strcmp(key, "autoplay")) cfg->autoplay = atoi(value) != 0;
        else if (!strcmp(key, "autoexit")) cfg->autoexit = float(atof(value));
        else if (!strcmp(key, "policy")) cfg->every_frame = !strcmp(value, "every");
        else if (!strcmp(key, "console")) cfg->console = atoi(value) != 0;
        else if (!strcmp(key, "skin")) snprintf(cfg->skin, sizeof(cfg->skin), "%s", value);
        else if (!strcmp(key, "style")) {
            for (int i = 0; i < kStyleCount; ++i)
                if (!strcmp(value, kStyleNames[i])) cfg->style = i;
        }
    }
    fclose(f);
    logf("config %s: autoplay=%d autoexit=%.0f policy=%s console=%d style=%s skin=%s", path, cfg->autoplay,
         cfg->autoexit, cfg->every_frame ? "every" : "onchange", cfg->console, kStyleNames[cfg->style], cfg->skin);
}

float msSince(u64 t0) { return float(svcGetSystemTick() - t0) / float(SYSCLOCK_ARM11 / 1000); }

struct Stat {
    double sum = 0;
    float max = 0;
    uint32_t n = 0;
    void add(float v) {
        sum += v, ++n;
        if (v > max) max = v;
    }
    float mean() const { return n ? float(sum / n) : 0.0f; }
};

struct PhaseStats {
    uint32_t frames = 0, lower_renders = 0, lower_builds = 0, upper_builds = 0;
    Stat frame, wait, ui, build, lower_submit, upper_submit, gpu, cpu;
    Stat upper_quads, upper_batches, lower_quads, lower_batches;  // lower: frames where it was drawn
};

// Help text on the top screen (built once).
struct HelpOverlay {
    DrawCmd cmds[48];
    char text[1024];
    HitRegion hits[1];
    UiDrawList list;
    void build(bool autoplay) {
        list.attach({cmds, 48, text, sizeof(text), hits, 1});
        list.rect(0, 0, kTopWidth, 30, rgba(0, 0, 0, 120));
        list.text(8, 6, "DualScreenUI demo - mock data, no game state", layout::kText);
        list.text(8, 18, autoplay ? "autoplay: scripted session, exits by itself" : "START menu  SELECT exit  touch the lower screen",
                  layout::kTextDim);
        if (!autoplay)
            list.text(8, 226, "closed menu: X boss  Y lock-on  <> HP  R stamina  A notice  L style", layout::kTextDim);
    }
};

}  // namespace

int main() {
    gfxInitDefault();
    romfsInit();
    mkdir("sdmc:/3ds", 0777);
    mkdir(kDir, 0777);
    logf("DualScreenUIDemo (mock data; Old 3DS build)");
    Config cfg;
    readConfig("romfs:/config.ini", &cfg);
    char path[96];
    snprintf(path, sizeof(path), "%s/config.ini", kDir);
    readConfig(path, &cfg);
    static PrintConsole bottom_console;
    if (cfg.console) consoleInit(GFX_BOTTOM, &bottom_console);  // never printed to: the UI owns the screen
    logf("lower screen format %d, double-buffered by gfx: %s", int(gfxGetScreenFormat(GFX_BOTTOM)),
         cfg.console ? "no (consoleInit)" : "yes");

    vramFree(vramAlloc(128));  // libctru sets up its VRAM heap on first use; vramSpaceFree() is 0 before
    struct mallinfo mi0 = mallinfo();
    const size_t linear0 = linearSpaceFree(), vram0 = vramSpaceFree();
    Renderer renderer;
    const bool renderer_ok = renderer.init(false);
    const size_t linear1 = linearSpaceFree(), vram1 = vramSpaceFree();
    UiRenderer3ds ui_renderer;
    const bool ui_renderer_ok = renderer_ok && ui_renderer.initialize(1024);
    DualScreenUI ui;
    UiConfig ui_cfg;
    ui_cfg.catalog = &demo::demoCatalog();
    const bool ui_ok = ui.initialize(ui_cfg);
    struct mallinfo mi1 = mallinfo();
    logf("init: renderer %d, ui renderer %d (font %d, atlas uploads %lu), ui %d", renderer_ok, ui_renderer_ok,
         ui_renderer.stats().font, (unsigned long)ui_renderer.stats().atlas_uploads, ui_ok);
    logf("memory: renderer linear %lu KiB vram %lu KiB; ui renderer linear %lu KiB vram %lu KiB; ui heap %lu B "
         "(DualScreenUI object %lu B); heap used %lu -> %lu B",
         (unsigned long)((linear0 - linear1) / 1024), (unsigned long)((vram0 - vram1) / 1024),
         (unsigned long)(ui_renderer.stats().linear_bytes / 1024), (unsigned long)(ui_renderer.stats().vram_bytes / 1024),
         (unsigned long)ui.stats().allocated_bytes, (unsigned long)sizeof(DualScreenUI), (unsigned long)mi0.uordblks,
         (unsigned long)mi1.uordblks);

    // The original-UI skin: loaded, uploaded, then its page texels dropped from the heap.
    UiSkin skin;
    bool skin_ok = false;
    if (renderer_ok && ui_renderer_ok && ui_ok) {
        const struct mallinfo m0 = mallinfo();
        const u64 t0 = svcGetSystemTick();
        const SkinError err = skin.loadFile(cfg.skin);
        const float load_ms = msSince(t0);
        const struct mallinfo m1 = mallinfo();
        skin_ok = err == SkinError::None && ui_renderer.setSkin(&skin);
        const bool dropped = skin_ok && skin.releasePageData();
        const struct mallinfo m2 = mallinfo();
        const UiRenderStats& rs = ui_renderer.stats();
        logf("skin %s: %s; file %lu B, load %.1f ms; upload %s (%lu pages, linear %lu KiB, %.2f ms); heap +%lu B "
             "after load, +%lu B after dropping texels (%s); missing sprites %lu places %lu colours %lu",
             cfg.skin, skinErrorName(err), (unsigned long)skin.fileBytes(), load_ms, skin_ok ? "ok" : "failed",
             (unsigned long)rs.skin_pages, (unsigned long)(rs.skin_linear_bytes / 1024), rs.skin_upload_ms,
             (unsigned long)(m1.uordblks - m0.uordblks), (unsigned long)(m2.uordblks - m0.uordblks),
             dropped ? "dropped" : "kept", (unsigned long)skin.missingSprites(), (unsigned long)skin.missingPlaces(),
             (unsigned long)skin.missingColors());
        if (!skin_ok) {
            if (cfg.style != kGeneric) logf("style %s needs the skin: the generic views stay", kStyleNames[cfg.style]);
            ui_renderer.setSkin(nullptr);
            skin.reset();
        }
    }
    int style = skin_ok ? cfg.style : kGeneric;
    auto applyStyle = [&](int st) {
        ui.setPresentation(st != kGeneric ? &skin : nullptr, st == kAdapted ? HudLayout::Adapted : HudLayout::Classic);
    };
    applyStyle(style);
    logf("style %s", kStyleNames[style]);
    bool notice_posted = false;

    demo::DemoGame game;
    game.reset();
    UiKeyBindings bindings;
    bindings.menu = KEY_START;  // the demo has no pause; the game decides its own binding
    UiInputMapper mapper(bindings);
    demo::DemoScript script;
    HelpOverlay help;
    help.build(cfg.autoplay);
    PhaseStats phases[demo::DemoScript::kPhases];
    int phase = 0;
    u64 last_start = svcGetSystemTick();
    float time = 0;
    uint32_t frame = 0;

    while (aptMainLoop() && renderer_ok && ui_renderer_ok && ui_ok) {
        const u64 t_start = svcGetSystemTick();
        const float frame_ms = msSince(last_start);
        last_start = t_start;
        const float dt = frame > 0 && frame_ms > 0 && frame_ms < 250 ? frame_ms / 1000.0f : 1.0f / 30;
        time += dt;

        hidScanInput();
        u32 down = hidKeysDown(), held = hidKeysHeld();
        touchPosition tp{};
        if (held & KEY_TOUCH) hidTouchRead(&tp);
        int tx = tp.px, ty = tp.py;
        bool every_frame = cfg.every_frame;
        if (cfg.autoplay) {
            const demo::ScriptFrame f = script.next(dt);
            if (f.done) break;
            down = f.down, held = f.held, tx = f.touch_x, ty = f.touch_y;
            phase = f.phase;
            every_frame = f.every_frame;
        }
        if ((hidKeysDown() & KEY_SELECT) || (cfg.autoexit > 0 && time >= cfg.autoexit)) break;

        // UI first: it decides which inputs are its own this frame.
        const u64 t_ui = svcGetSystemTick();
        ui.update(mapper.map(down, held, tx, ty, dt), dt);
        const u32 mask = mapper.hidMask(ui.inputMask()) | KEY_TOUCH;
        const u32 game_down = down & ~mask, game_held = held & ~mask;
        if (game_down & KEY_X) game.hitBoss(25);
        if (game_down & KEY_Y) game.toggleLock();
        if (game_down & KEY_DLEFT) game.damage(10);
        if (game_down & KEY_DRIGHT) game.damage(-10);
        if (game_held & KEY_R) game.spendStamina(30.0f * dt);
        if (!cfg.autoplay && skin_ok && (game_down & KEY_L)) {
            style = (style + 1) % kStyleCount;
            applyStyle(style);
            logf("%6.2f s  style %s", time, kStyleNames[style]);
        }
        if ((!notice_posted && time >= 1.0f) || (!cfg.autoplay && (game_down & KEY_A))) {
            ui.postItemNotice(goods(2010), 1, 4.0f);  // the starting key, as the game reports a pickup
            notice_posted = true;
        }
        for (UIAction a; (a = ui.consumeAction()).type != UIActionType::None;) {
            const bool ok = game.handle(a, ui);
            logf("%6.2f s  action #%lu %s item %u:%lu slot %u -> %s", time, (unsigned long)a.serial, actionName(a.type),
                 unsigned(a.item.space), (unsigned long)a.item.id, unsigned(a.slot), ok ? "handled" : "rejected");
        }
        game.tick(dt);
        game.publish(ui, time);
        const float ui_ms = msSince(t_ui);

        const uint32_t lower_builds = ui.stats().lower_builds, upper_builds = ui.stats().upper_builds;
        const u64 t_build = svcGetSystemTick();
        ui.lowerScreen();
        ui.upperHud();
        const float build_ms = msSince(t_build);

        const float wait_ms = renderer.beginFrame();
        renderer.drawFade(0.35f);  // world shader program and state before the UI ...
        if (style == kGeneric) ui_renderer.renderOverlay(help.list);  // over the original HUD's bars otherwise
        ui_renderer.renderUpperHud(ui);
        const bool lower_drawn = ui_renderer.renderLowerScreen(ui, every_frame ? LowerPolicy::EveryFrame : LowerPolicy::OnChange);
        renderer.endFrame();  // ... and after it, in the next frame's drawFade
        const float cpu_ms = msSince(t_start) - wait_ms;

        PhaseStats& p = phases[phase];
        if (frame > 0) p.frame.add(frame_ms);
        ++p.frames;
        p.wait.add(wait_ms);
        p.ui.add(ui_ms);
        p.build.add(build_ms);
        p.cpu.add(cpu_ms);
        p.gpu.add(C3D_GetDrawingTime());
        p.upper_submit.add(ui_renderer.stats().upper_submit_ms);
        p.upper_quads.add(float(ui_renderer.stats().upper_quads));
        p.upper_batches.add(float(ui_renderer.stats().upper_batches));
        if (lower_drawn) {
            ++p.lower_renders;
            p.lower_submit.add(ui_renderer.stats().lower_submit_ms);
            p.lower_quads.add(float(ui_renderer.stats().lower_quads));
            p.lower_batches.add(float(ui_renderer.stats().lower_batches));
        }
        p.lower_builds += ui.stats().lower_builds - lower_builds;
        p.upper_builds += ui.stats().upper_builds - upper_builds;
        ++frame;
    }

    logf("exit after %lu frames (%.1f s)%s", (unsigned long)frame, time, cfg.autoplay ? ", autoplay" : "");
    logf("phase                      frames  frame ms mean/max  wait   cpu    ui     build  lower-submit (n)       "
         "upper-submit  gpu ms mean/max  rebuilds lower/upper");
    for (int i = 0; i < demo::DemoScript::kPhases; ++i) {
        const PhaseStats& p = phases[i];
        if (!p.frames) continue;
        logf("%-26s %6lu  %6.2f / %6.2f    %5.2f  %5.2f  %5.3f  %5.3f  %5.3f / %5.3f (%4lu)  %5.3f / %5.3f  %5.2f / %5.2f  %4lu / %4lu",
             cfg.autoplay ? demo::DemoScript::phaseName(i) : "manual", (unsigned long)p.frames, p.frame.mean(), p.frame.max,
             p.wait.mean(), p.cpu.mean(), p.ui.mean(), p.build.mean(), p.lower_submit.mean(), p.lower_submit.max,
             (unsigned long)p.lower_renders, p.upper_submit.mean(), p.upper_submit.max, p.gpu.mean(), p.gpu.max,
             (unsigned long)p.lower_builds, (unsigned long)p.upper_builds);
    }
    logf("phase                      upper quads mean/max  batches mean/max   lower quads mean/max  batches mean/max");
    for (int i = 0; i < demo::DemoScript::kPhases; ++i) {
        const PhaseStats& p = phases[i];
        if (!p.frames) continue;
        logf("%-26s %8.1f / %4.0f      %5.1f / %3.0f      %8.1f / %4.0f      %5.1f / %3.0f",
             cfg.autoplay ? demo::DemoScript::phaseName(i) : "manual", p.upper_quads.mean(), p.upper_quads.max,
             p.upper_batches.mean(), p.upper_batches.max, p.lower_quads.mean(), p.lower_quads.max,
             p.lower_batches.mean(), p.lower_batches.max);
    }
    const UiRenderStats& rs = ui_renderer.stats();
    const UiStats& us = ui.stats();
    logf("ui renderer: lower renders %lu, skipped %lu, last lower quads %lu, upper renders %lu, dropped quads %lu",
         (unsigned long)rs.lower_renders, (unsigned long)rs.lower_skipped, (unsigned long)rs.lower_quads,
         (unsigned long)rs.upper_renders, (unsigned long)rs.dropped_quads);
    logf("ui: builds lower %lu upper %lu, actions %lu (dropped %lu), game handled %lu rejected %lu, touches %lu "
         "(ignored %lu), overflows %lu, allocations %lu",
         (unsigned long)us.lower_builds, (unsigned long)us.upper_builds, (unsigned long)us.actions_emitted,
         (unsigned long)us.actions_dropped, (unsigned long)game.handled(), (unsigned long)game.rejected(),
         (unsigned long)us.touches, (unsigned long)us.touches_ignored, (unsigned long)us.overflows,
         (unsigned long)us.allocations);
    logf("goods 2010 (Dungeon Cell Key) x%lu, flag 51810000 %d", (unsigned long)game.progression().quantity(2010),
         game.progression().flag(51810000));

    // Shutdown in reverse order; the UI parts twice to show it is safe.
    renderer.waitIdle();
    ui.shutdown();
    ui.shutdown();
    const struct mallinfo mi_ui = mallinfo();
    const size_t linear_ui = linearSpaceFree();
    ui_renderer.shutdown();
    ui_renderer.shutdown();
    skin.reset();
    const struct mallinfo mi_uir = mallinfo();
    const size_t linear_uir = linearSpaceFree(), vram_uir = vramSpaceFree();
    renderer.shutdown();
    struct mallinfo mi2 = mallinfo();
    logf("shutdown: DualScreenUI heap %lu -> %lu B; UiRenderer3ds + skin heap -> %lu B, linear free %lu -> %lu KiB, "
         "vram free -> %lu KiB",
         (unsigned long)mi1.uordblks, (unsigned long)mi_ui.uordblks, (unsigned long)mi_uir.uordblks,
         (unsigned long)(linear_ui / 1024), (unsigned long)(linear_uir / 1024), (unsigned long)(vram_uir / 1024));
    logf("after shutdown: linear free %lu KiB (start %lu), vram free %lu KiB (start %lu), heap used %lu B (start %lu)",
         (unsigned long)(linearSpaceFree() / 1024), (unsigned long)(linear0 / 1024), (unsigned long)(vramSpaceFree() / 1024),
         (unsigned long)(vram0 / 1024), (unsigned long)mi2.uordblks, (unsigned long)mi0.uordblks);

    snprintf(path, sizeof(path), "%s/ui_demo.log", kDir);
    if (FILE* f = fopen(path, "w")) {
        fwrite(g_log, 1, g_log_len, f);
        fclose(f);
    }
    romfsExit();
    gfxExit();
    return 0;
}
