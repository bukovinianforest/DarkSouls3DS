#include "donation_exit_3ds.h"
#include "donation_qr.h"
#include "app/input_devices.h"
#include <3ds.h>
#include <cstdio>

namespace ds::ui {
void showDonationExit3ds() {
    if(aptShouldClose())return;
    // consoleInit reuses libctru's framebuffers in RGB565; no renderer, texture,
    // asset-file access or second graphics context is needed after teardown.
    static PrintConsole top{},bottom{};
    gfxSet3D(false);gfxSetWide(false);
    consoleInit(GFX_TOP,&top);consoleClear();
    std::printf("\x1b[3;16H\x1b[33;1mKEEP THE FIRE ALIVE\x1b[0m");
    std::printf("\x1b[6;22HMONOBANK");
    donation::drawQr(top.frameBuffer,(400-donation::kPixels)/2,62,donation::kMonobank);
    std::printf("\x1b[29;10Hsend.monobank.ua/jar/7Wd3jmduo7");
    consoleInit(GFX_BOTTOM,&bottom);consoleClear();
    std::printf("\x1b[7;11H\x1b[33;1mTHANK YOU FOR PLAYING\x1b[0m");
    std::printf("\x1b[12;6HScan the QR code with your phone");
    std::printf("\x1b[14;7Hto support the development.");
    std::printf("\x1b[23;8HPress any button to close.");
    app::InputEdges edges;
    constexpr uint32_t buttons=KEY_A|KEY_B|KEY_X|KEY_Y|KEY_START|KEY_SELECT|KEY_L|KEY_R|KEY_ZL|KEY_ZR|
                               KEY_DUP|KEY_DDOWN|KEY_DLEFT|KEY_DRIGHT|KEY_TOUCH;
    hidScanInput();edges.update(hidKeysHeld()&buttons,0,{});
    aptCheckHomePressRejected(); // discard the HOME edge that initiated shutdown
    gfxFlushBuffers();gfxSwapBuffers();gspWaitForVBlank();
    while(aptMainLoop()) {
        hidScanInput();
        if(edges.update(hidKeysHeld()&buttons,0,{}).down || aptCheckHomePressRejected())break;
        gspWaitForVBlank();
    }
}
} // namespace ds::ui
