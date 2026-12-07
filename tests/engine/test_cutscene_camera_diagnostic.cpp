#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "gameplay/cutscene/cutscene_camera_diagnostic.h"

using namespace ds;
using namespace ds::gameplay;

void runCutsceneCameraDiagnosticTests(const char* gameplay_map, int* checks, int* failures) {
#define DCHECK(c) do { ++*checks; if (!(c)) { ++*failures; fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); } } while (0)
    DCHECK(gameplay_map != nullptr);
    if (!gameplay_map) return;
    char path[512];
    std::snprintf(path, sizeof(path), "%s/cutscene_180101.dcc", gameplay_map);
    FILE* f = std::fopen(path, "rb");
    DCHECK(f != nullptr);
    if (!f) return;
    std::fseek(f, 0, SEEK_END);
    const long size = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    DCHECK(size > 24);
    std::vector<uint8_t> bytes(size > 0 ? static_cast<size_t>(size) : 0);
    DCHECK(bytes.empty() || std::fread(bytes.data(), 1, bytes.size(), f) == bytes.size());
    std::fclose(f);

    CutsceneCameraDiagnostic diagnostic;
    DCHECK(diagnostic.loadData(bytes.data(), bytes.size(), CameraPositionHypothesis::RemoToRuntimeY200ZMirror,
                               CameraOrientationHypothesis::XzyWorldAndLocalMirror));
    DCHECK(diagnostic.trackCount() == 9);
    // Streaming preview crosses cuts without advancing the live timeline or
    // changing the active camera, and uses the exact same source interpolation.
    {
        CutsceneCameraDiagnostic live, reference;
        CameraSystem preview_cameras; DCHECK(preview_cameras.init(2));
        const auto lc = preview_cameras.create(), rc = preview_cameras.create();
        DCHECK(live.loadData(bytes.data(), bytes.size(), CameraPositionHypothesis::RemoToRuntimeY200ZMirror,
                              CameraOrientationHypothesis::XzyWorldAndLocalMirror));
        DCHECK(reference.loadData(bytes.data(), bytes.size(), CameraPositionHypothesis::RemoToRuntimeY200ZMirror,
                                   CameraOrientationHypothesis::XzyWorldAndLocalMirror));
        for (float at : {0.f, 50.9f, 51.66f, 67.f, 87.f}) {
            DCHECK(live.startSequence() && reference.startSequence());
            DCHECK(live.update(at, false, preview_cameras, lc));
            const float before = live.sequenceTime(); const auto id = live.trackId();
            CutsceneCameraPose predicted; float q[4];
            DCHECK(live.sampleAhead(.8f, &predicted, q));
            DCHECK(live.sequenceTime() == before && live.trackId() == id && preview_cameras.active() == lc);
            DCHECK(reference.update(at + .8f, false, preview_cameras, rc));
            float actual[4]; DCHECK(preview_cameras.rotation(rc, actual));
            DCHECK(length(predicted.position - reference.position()) < 1e-3f);
            DCHECK(std::fabs(predicted.fov - reference.fov()) < 1e-4f);
            for (int i=0;i<4;++i) DCHECK(std::fabs(q[i] - actual[i]) < 1e-4f);
        }
        CutsceneCameraPose p; float q[4];
        DCHECK(!live.sampleAhead(-1, &p, q) && !live.sampleAhead(NAN, &p, q));
        DCHECK(!live.sampleAhead(1, nullptr, q) && !live.sampleAhead(1, &p, nullptr));
    }
    DCHECK(diagnostic.trackId() == 10);
    DCHECK(std::fabs(diagnostic.duration() - 51.666668f) < 0.002f);
    DCHECK(std::fabs(diagnostic.pitch()) < 0.4f);  // parser's X correction aligns the camera optical axis

    CameraSystem cameras;
    DCHECK(cameras.init(2));
    const CameraHandle camera = cameras.create();
    DCHECK(camera);
    DCHECK(diagnostic.update(0.0f, false, cameras, camera));
    DCHECK(cameras.active() == camera);
    DCHECK(std::fabs(diagnostic.position().x - -13.67392f) < 2e-4f);
    DCHECK(std::fabs(diagnostic.position().y - 185.34694f) < 2e-4f);
    DCHECK(std::fabs(diagnostic.position().z - 18.10736f) < 2e-4f);
    const Vec3 recovered_source(diagnostic.position().x, diagnostic.position().y - 200.0f,
                                -diagnostic.position().z);
    DCHECK(std::fabs(recovered_source.x - -13.67392f) < 2e-4f);
    DCHECK(std::fabs(recovered_source.y - -14.65306f) < 2e-4f);
    DCHECK(std::fabs(recovered_source.z - -18.10736f) < 2e-4f);
    CameraBasis basis{};
    DCHECK(cameras.basis(camera, &basis));
    DCHECK(std::fabs(length(basis.forward) - 1.0f) < 1e-4f);
    DCHECK(std::fabs(length(basis.right) - 1.0f) < 1e-4f);
    DCHECK(std::fabs(length(basis.up) - 1.0f) < 1e-4f);
    DCHECK(std::fabs(dot(basis.forward, basis.right)) < 1e-4f);
    DCHECK(std::fabs(dot(basis.forward, basis.up)) < 1e-4f);
    DCHECK(std::fabs(dot(basis.right, basis.up)) < 1e-4f);
    DCHECK(dot(cross(basis.right, basis.up), -basis.forward) > 0.999f);  // right-handed camera basis
    float q[4];
    DCHECK(cameras.rotation(camera, q));
    DCHECK(std::fabs(q[0] - 0.0034849f) < 2e-4f);
    DCHECK(std::fabs(q[1] - 0.9942619f) < 2e-4f);
    DCHECK(std::fabs(q[2] - -0.1012968f) < 2e-4f);
    DCHECK(std::fabs(q[3] - 0.0342057f) < 2e-4f);  // cut0010 key 0, Soulstruct's XZY game-space transform
    CameraHandle full_roundtrip = cameras.create();
    DCHECK(full_roundtrip && cameras.setRotation(full_roundtrip, q));
    CameraBasis full_roundtrip_basis{};
    DCHECK(cameras.basis(full_roundtrip, &full_roundtrip_basis));
    DCHECK(length(full_roundtrip_basis.forward - basis.forward) < 1e-4f);
    DCHECK(length(full_roundtrip_basis.right - basis.right) < 1e-4f);
    DCHECK(length(full_roundtrip_basis.up - basis.up) < 1e-4f);
    cameras.destroy(full_roundtrip);
    float yaw, pitch;
    DCHECK(cameras.yawPitch(camera, &yaw, &pitch));
    CameraHandle roundtrip = cameras.create();
    DCHECK(roundtrip && cameras.setYawPitch(roundtrip, yaw, pitch));
    CameraBasis roundtrip_basis{};
    DCHECK(cameras.basis(roundtrip, &roundtrip_basis));
    DCHECK(length(roundtrip_basis.forward - basis.forward) < 1e-4f);
    cameras.destroy(roundtrip);

    const uint32_t expected_ids[9] = {10, 20, 22, 24, 26, 30, 40, 50, 60};
    for (uint32_t i = 0; i < 9; ++i) {
        DCHECK(diagnostic.startTrack(i));
        DCHECK(diagnostic.trackId() == expected_ids[i]);
        DCHECK(diagnostic.update(0.0f, false, cameras, camera));
        DCHECK(cameras.basis(camera, &basis));
        DCHECK(std::isfinite(basis.forward.x) && std::isfinite(basis.forward.y) && std::isfinite(basis.forward.z));
        DCHECK(std::fabs(length(basis.forward) - 1.0f) < 2e-4f);
        DCHECK(std::fabs(length(basis.right) - 1.0f) < 2e-4f);
        DCHECK(std::fabs(length(basis.up) - 1.0f) < 2e-4f);
        DCHECK(dot(cross(basis.right, basis.up), -basis.forward) > 0.999f);
    }
    DCHECK(diagnostic.startTrack(0));
    DCHECK(std::fabs(diagnostic.time()) < 1e-6f);
    DCHECK(diagnostic.update(1.25f, false, cameras, camera));
    DCHECK(std::fabs(diagnostic.time() - 1.25f) < 1e-5f);
    const Vec3 before_pause = diagnostic.position();
    DCHECK(diagnostic.update(10.0f, true, cameras, camera));
    DCHECK(std::fabs(diagnostic.time() - 1.25f) < 1e-5f);
    DCHECK(std::fabs(diagnostic.position().x - before_pause.x) < 1e-5f);
    DCHECK(diagnostic.nextTrack(1) && diagnostic.trackId() == 20);
    DCHECK(std::fabs(diagnostic.time()) < 1e-6f);
    DCHECK(diagnostic.restart() && std::fabs(diagnostic.time()) < 1e-6f);
    DCHECK(diagnostic.setOrientationHypothesis(CameraOrientationHypothesis::XzyWithForwardFlip));
    DCHECK(diagnostic.setPositionHypothesis(CameraPositionHypothesis::RawRemo));
    DCHECK(diagnostic.trackId() == 20 && std::fabs(diagnostic.time()) < 1e-6f);

    DCHECK(diagnostic.startTrack(8) && diagnostic.trackId() == 60);
    DCHECK(diagnostic.update(diagnostic.duration(), false, cameras, camera));
    const Vec3 last_camera = diagnostic.position();
    DCHECK(std::isfinite(last_camera.x) && std::isfinite(last_camera.y) && std::isfinite(last_camera.z));
    DCHECK(std::fabs(last_camera.x - -12.5728f) < 0.02f);
    DCHECK(std::fabs(last_camera.y - -14.9312f) < 0.02f);  // raw hypothesis is selected above
    DCHECK(std::fabs(last_camera.z - -45.0039f) < 0.02f);
    DCHECK(std::isfinite(diagnostic.yaw()) && std::isfinite(diagnostic.pitch()));
    DCHECK(std::isfinite(diagnostic.fov()) && diagnostic.fov() > 0.01f && diagnostic.fov() < 3.14f);

    DCHECK(diagnostic.startSequence());
    DCHECK(diagnostic.sequenceActive());
    DCHECK(std::fabs(diagnostic.sequenceDuration() - 88.66667f) < 0.01f);
    DCHECK(diagnostic.update(51.666668f, false, cameras, camera));
    DCHECK(diagnostic.trackId() == 20);
    DCHECK(std::fabs(diagnostic.time()) < 1e-4f);
    DCHECK(std::fabs(diagnostic.sequenceTime() - 51.666668f) < 0.01f);
    DCHECK(diagnostic.update(4.0f, true, cameras, camera));
    DCHECK(std::fabs(diagnostic.time()) < 1e-4f);
    DCHECK(std::fabs(diagnostic.sequenceTime() - 51.666668f) < 0.01f);
    DCHECK(diagnostic.update(diagnostic.sequenceDuration() - diagnostic.sequenceTime(), false, cameras, camera));
    DCHECK(!diagnostic.sequenceActive());
    DCHECK(diagnostic.trackId() == 60);
    DCHECK(std::fabs(diagnostic.time() - diagnostic.duration()) < 1e-3f);
    DCHECK(std::fabs(diagnostic.sequenceTime() - diagnostic.sequenceDuration()) < 1e-3f);

    DCHECK(diagnostic.startSequence());
    DCHECK(diagnostic.update(2.0f, false, cameras, camera));
    DCHECK(diagnostic.skipSequence());
    DCHECK(!diagnostic.sequenceActive());
    DCHECK(diagnostic.trackId() == 60);
    DCHECK(std::fabs(diagnostic.time() - diagnostic.duration()) < 1e-3f);
    DCHECK(std::fabs(diagnostic.sequenceTime() - diagnostic.sequenceDuration()) < 1e-3f);

    std::vector<uint8_t> corrupt = bytes;
    corrupt[0] ^= 0xFF;
    CutsceneCameraDiagnostic invalid;
    DCHECK(!invalid.loadData(corrupt.data(), corrupt.size(), CameraPositionHypothesis::RemoToRuntimeY200ZMirror,
                             CameraOrientationHypothesis::XzyWorldAndLocalMirror));
    DCHECK(!invalid.loadData(bytes.data(), bytes.size() - 1, CameraPositionHypothesis::RemoToRuntimeY200ZMirror,
                             CameraOrientationHypothesis::XzyWorldAndLocalMirror));
    cameras.shutdown();
#undef DCHECK
}
