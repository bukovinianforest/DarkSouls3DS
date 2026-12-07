// citro3d_uniforms_3ds.cpp on the host: the wrapper must call citro3d's C3D_UpdateUniforms
// exactly when one of that stage's public dirty flags is set, and must not touch the flags.
#include <citro3d.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "uniform update line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

bool C3D_FVUnifDirty[2][C3D_FVUNIF_COUNT];
bool C3D_IVUnifDirty[2][C3D_IVUNIF_COUNT];
bool C3D_BoolUnifsDirty[2];

namespace {
unsigned calls[2];
unsigned checks;
struct Flags {
    bool fv[2][C3D_FVUNIF_COUNT], iv[2][C3D_IVUNIF_COUNT], boolean[2];
};
Flags snapshot() {
    Flags f;
    std::memcpy(f.fv, C3D_FVUnifDirty, sizeof(f.fv));
    std::memcpy(f.iv, C3D_IVUnifDirty, sizeof(f.iv));
    std::memcpy(f.boolean, C3D_BoolUnifsDirty, sizeof(f.boolean));
    return f;
}
void clearAll() {
    std::memset(C3D_FVUnifDirty, 0, sizeof(C3D_FVUnifDirty));
    std::memset(C3D_IVUnifDirty, 0, sizeof(C3D_IVUnifDirty));
    std::memset(C3D_BoolUnifsDirty, 0, sizeof(C3D_BoolUnifsDirty));
}
}  // namespace

// The stand-in for citro3d: it sees the flags exactly as the caller left them.
extern "C" void __real_C3D_UpdateUniforms(GPU_SHADER_TYPE type) { ++calls[type]; }
extern "C" void __wrap_C3D_UpdateUniforms(GPU_SHADER_TYPE type);

namespace {
// One update of each stage with the current flags: only the named stages reach citro3d.
void expect(bool vertex, bool geometry) {
    const Flags before = snapshot();
    calls[0] = calls[1] = 0;
    __wrap_C3D_UpdateUniforms(GPU_VERTEX_SHADER);
    CHECK(calls[0] == unsigned(vertex) && calls[1] == 0);
    __wrap_C3D_UpdateUniforms(GPU_GEOMETRY_SHADER);
    CHECK(calls[0] == unsigned(vertex) && calls[1] == unsigned(geometry));
    const Flags after = snapshot();
    CHECK(!std::memcmp(&before, &after, sizeof(before)));
    checks += 3;
}
}  // namespace

int main() {
    clearAll();
    expect(false, false);
    for (int type = 0; type < 2; ++type) {
        // Every flag alone.
        for (int i = 0; i < C3D_FVUNIF_COUNT; ++i) {
            C3D_FVUnifDirty[type][i] = true;
            expect(type == 0, type == 1);
            C3D_FVUnifDirty[type][i] = false;
        }
        for (int i = 0; i < C3D_IVUNIF_COUNT; ++i) {
            C3D_IVUnifDirty[type][i] = true;
            expect(type == 0, type == 1);
            C3D_IVUnifDirty[type][i] = false;
        }
        C3D_BoolUnifsDirty[type] = true;
        expect(type == 0, type == 1);
        C3D_BoolUnifsDirty[type] = false;
        // A run of flags, as a matrix or a bone palette leaves it.
        for (int first = 0; first + 12 <= C3D_FVUNIF_COUNT; first += 7) {
            std::memset(C3D_FVUnifDirty[type] + first, 1, 12);
            expect(type == 0, type == 1);
            std::memset(C3D_FVUnifDirty[type] + first, 0, 12);
        }
        expect(false, false);
    }
    // Both stages dirty, then clean again.
    C3D_FVUnifDirty[0][95] = C3D_FVUnifDirty[1][0] = true;
    expect(true, true);
    clearAll();
    expect(false, false);
    std::printf("uniform update wrapper: %u checks passed\n", checks);
    return 0;
}
