// CPU cost of the platform-independent UI on the PC (scripts/test_ui.sh --bench). These are host
// numbers: the Old 3DS's ARM11 is far slower (the project's console/host factor for its own code has
// been 50-290x), so they only rank the operations and show what is per frame and what is not.
#include <chrono>
#include <cstdio>

#include "ui/demo/ui_demo_data.h"
#include "ui/ui_input.h"
#include "ui/ui_system.h"

using namespace ds::ui;
using Clock = std::chrono::steady_clock;

namespace {

volatile uint32_t g_sink;

template <class F>
double usPer(int reps, F&& f) {
    const auto t0 = Clock::now();
    for (int i = 0; i < reps; ++i) f(i);
    return std::chrono::duration<double, std::micro>(Clock::now() - t0).count() / reps;
}

}  // namespace

int main() {
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &demo::demoCatalog();
    if (!ui.initialize(cfg)) return 1;
    demo::DemoGame game;
    game.reset();
    game.publish(ui, 0);
    UiKeyBindings b;
    b.menu = hid::kStart;
    UiInputMapper mapper(b);
    const int reps = 20000;

    printf("host CPU, microseconds per call (%d reps)\n", reps);
    printf("  update, no input                     %8.3f\n",
           usPer(reps, [&](int) { ui.update(mapper.map(0, 0, -1, -1, 1.0f / 30), 1.0f / 30); }));
    printf("  publish 4 snapshots, unchanged       %8.3f\n", usPer(reps, [&](int) { game.publish(ui, 0); }));
    printf("  lowerScreen(), unchanged             %8.3f\n", usPer(reps, [&](int) { g_sink = ui.lowerScreen().count(); }));

    auto rebuild = [&](const char* what) {
        uint32_t cmds = 0, text = 0;
        const double us = usPer(reps, [&](int i) {
            ui.postMessage(nullptr, 0);  // touches the upper revision only
            game.damage(i & 1 ? 1 : -1);  // HP changes: the lower screen rebuilds
            game.publish(ui, 0);
            const UiDrawList& l = ui.lowerScreen();
            cmds = l.count(), text = l.textBytes();
        });
        printf("  rebuild %-28s %8.3f  (%u commands, %u text bytes, incl. publish)\n", what, us, cmds, text);
    };
    rebuild("dashboard");
    ui.openMenu(UiScreen::Inventory);
    rebuild("inventory (35 items)");
    ui.openMenu(UiScreen::Equipment);
    rebuild("equipment");
    ui.openMenu(UiScreen::Status);
    rebuild("status");
    ui.closeMenu();

    uint32_t hud_cmds = 0;
    game.toggleLock();
    const double hud = usPer(reps, [&](int i) {
        game.publish(ui, i * 0.01f);  // the lock-on marker moves every call
        hud_cmds = ui.upperHud().count();
    });
    printf("  upper HUD rebuild (marker moving)    %8.3f  (%u commands, incl. publish)\n", hud, hud_cmds);

    // The demo's scripted session, per frame (input, actions, snapshots, both lists).
    demo::DemoScript script;
    double worst = 0, total = 0;
    int frames = 0;
    game.reset();
    for (;;) {
        const demo::ScriptFrame f = script.next(1.0f / 30);
        if (f.done) break;
        const auto t0 = Clock::now();
        ui.update(mapper.map(f.down, f.held, f.touch_x, f.touch_y, 1.0f / 30), 1.0f / 30);
        for (UIAction a; (a = ui.consumeAction()).type != UIActionType::None;) game.handle(a, ui);
        game.tick(1.0f / 30);
        game.publish(ui, script.time());
        g_sink = ui.lowerScreen().count() + ui.upperHud().count();
        const double us = std::chrono::duration<double, std::micro>(Clock::now() - t0).count();
        total += us, worst = us > worst ? us : worst, ++frames;
    }
    printf("  scripted demo frame: mean %.3f, worst %.3f over %d frames\n", total / frames, worst, frames);
    printf("  UI memory: %u bytes in %u allocation(s); DualScreenUI object %zu bytes\n", ui.stats().allocated_bytes,
           ui.stats().allocations, sizeof(DualScreenUI));
    ui.shutdown();
    return 0;
}
