# Runtime ownership regression tests

These tests cover the production lifecycle protocols and MapManager without initializing a GPU or console service. They do not constitute physical Old 3DS acceptance.

```sh
cmake -S tests/runtime -B build/runtime-tests -DCMAKE_BUILD_TYPE=Debug
cmake --build build/runtime-tests -j4
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 build/runtime-tests/runtime_lifecycle_tests
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 build/runtime-tests/map_manager_tests
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1 build/runtime-tests/player_session_tests
PYTEST_DISABLE_PLUGIN_AUTOLOAD=1 PYTHONNOUSERSITE=1 tools/.venv/bin/python -m pytest tests/runtime -q
git diff --check
```

CMake enables ASan/UBSan, leak checking through ASan, precise floating-point behavior and undefined-behavior aborts. The `scripts/run_tests.sh` entry point also runs these tests after its existing suites.

## Coverage and limits

- `test_lifecycle.cpp`: the exact AppLifecycle and MapLifecycle protocols used by GameApp and MapSession. Tests all partial acquisition stages, double teardown, recreation, GPU-before-release, DSP/stream-before-data, actor/Lua and spatial cleanup, log-before-platform shutdown. Save-worker join failure prevents a fallback write; write failures remain observable.
- `test_map_manager.cpp`: the real bounded MapManager with two minimal host map fixtures, 40 transitions, same-map recreation, current/pending identity, invalid/missing/load/spawn failures, permanent progression preservation, source spawn lookup and diagnostic path overflow/generation isolation.
- `test_player_session.cpp`: the real CharacterController through PlayerSession, with a deterministic collision floor. Twenty later placements preserve HP, signed stamina/fractional carry and poise. Failed floor placement, unchainable action and death admission are covered.
- `test_firelink_camera.cpp`: real Firelink collision at Anastacia's approach; timely camera recovery at 60/30/20 FPS, unobstructed sight lines, bounded ray count and turn speed, manual orbit and committed-action hold. Run `build/runtime-tests/firelink_camera_tests <Firelink map directory>` after the build above. No GPU or dialogue fixture is involved.
- `test_boundaries.py`: main delegates, map does not own permanent progression/player, the private frame record owns no subsystems, headers are acyclic, no implementation includes/context singleton, and extracted translation units retain precise FP flags.
- Hardware-tool contract tests read the new production locations and preserve ordinary-input-only route constraints and join-before-final-write ordering.

Fake hosts record protocol calls; they do not emulate citro3d, NDSP, FAT or actual worker scheduling. Real asset engine/gameplay/AI/UI/renderer suites and focused integrated runtime scenarios are also required. Physical GPU/DSP/reader recreation and hardware save reliability remain separate acceptance steps.
