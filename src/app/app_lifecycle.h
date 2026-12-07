#pragma once
namespace ds::app {
// Tracks acquisitions, not C++ construction. No service is called before gfx is initialized.
class AppLifecycle {
public:
    bool platform() const { return platform_; }
    bool romfs() const { return romfs_; }
    bool renderer() const { return renderer_; }
    void acquiredPlatform() { platform_ = true; }
    void acquiredRomfs(bool ready) { romfs_ = ready; }
    void acquiredRenderer() { renderer_ = true; }
    template<class App> void shutdown(App& app) {
        if (!platform_) return;
        if (renderer_) app.waitForGpu();
        app.closeUi();
        app.closeRenderer();
        app.closeLog();
        if (romfs_) app.closeRomfs();
        app.closePlatform();
        platform_ = romfs_ = renderer_ = false;
    }
private:
    bool platform_ = false, romfs_ = false, renderer_ = false;
};
} // namespace ds::app
