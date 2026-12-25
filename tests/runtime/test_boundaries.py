"""Architectural contracts for the production runtime, without a GPU dependency."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "src"


def test_entrypoint_delegates_to_app():
    main = (SRC / "main.cpp").read_text()
    assert re.findall(r'#include "([^"]+)"', main) == ["app/game_app.h", "engine/platform/linear_memory_observer.h"]
    assert "return app.run();" in main
    for forbidden in ("while (", "CombatWorld", "AsylumEventCoordinator", "loadActors", "Scene scene"):
        assert forbidden not in main


def test_map_does_not_own_persistent_player_state():
    session = (SRC / "runtime/map_session.h").read_text()
    assert "MapLifecycle lifecycle_" in session
    for forbidden in ("ProgressionState progression", "AsylumSaveData", "ProgressionSaveWorker", "CharacterController player"):
        assert forbidden not in session
    runtime = (SRC / "runtime/game_runtime.h").read_text()
    assert "PersistentSession& persistent_;" in runtime
    assert "MapSession map_;" in runtime


def test_frame_record_has_no_subsystem_ownership():
    source = (SRC / "runtime/game_runtime.h").read_text()
    frame = source.split("struct RuntimeFrame {", 1)[1].split("\n};", 1)[0]
    for forbidden in ("GameApp", "MapSession", "ProgressionState", "CharacterController", "CombatWorld", "std::vector"):
        assert forbidden not in frame


def test_runtime_has_no_context_singleton_or_implementation_includes():
    files = [*SRC.joinpath("app").glob("*.*"), *SRC.joinpath("runtime").glob("*.*")]
    for path in files:
        text = path.read_text()
        assert not re.search(r'#include\s+["<][^">]+\.cpp[">]', text), path
        assert not re.search(r"\bextern\s+[^;\n]+\bg_\w+", text), path


def test_internal_header_dependencies_are_acyclic():
    headers = {p.resolve() for folder in (SRC / "app", SRC / "runtime") for p in folder.glob("*.h")}
    edges = {}
    for header in headers:
        dependencies = []
        for include in re.findall(r'#include "([^"]+)"', header.read_text()):
            candidates = [(header.parent / include).resolve(), (SRC / include).resolve()]
            dependencies += [p for p in candidates if p in headers]
        edges[header] = dependencies
    active, done = set(), set()

    def visit(node):
        assert node not in active, f"header cycle at {node}"
        if node in done:
            return
        active.add(node)
        for target in edges[node]:
            visit(target)
        active.remove(node)
        done.add(node)

    for header in headers:
        visit(header)


def test_precise_fp_contract_is_retained():
    cmake = (ROOT / "CMakeLists.txt").read_text()
    assert 'set_source_files_properties(${DS_RUNTIME_SOURCES} PROPERTIES COMPILE_OPTIONS "-fno-fast-math")' in cmake


def test_resident_sound_upload_precedes_character_and_cinematic_allocations():
    runtime = (SRC / "runtime/game_runtime.cpp").read_text()
    init = runtime.split("bool GameRuntime::initialize()", 1)[1].split("void GameRuntime::run", 1)[0]
    assert init.index("loadScene()") < init.index("initializeResidentSound();")
    assert init.index("initializeResidentSound();") < init.index("initializeActors();")
    assert init.index("initializeActors();") < init.index("initializeCinematic();")
    assert init.index("initializeCinematic();") < init.index("initializeAudio();")
    audio = (SRC / "runtime/runtime_map_audio.cpp").read_text()
    resident = audio.split("void GameRuntime::initializeResidentSound()", 1)[1].split("void GameRuntime::initializeAudio()", 1)[0]
    assert resident.index("map_.audio.init(") < resident.index("discardSoundBankSamples(")
    # Streamers and opening cues still depend on the later cinematic/map setup.
    assert "streamer.init(" not in resident
    assert "opening_sound_cues.load(" not in resident


def test_crow_transition_reclaims_geometry_before_loading_pose_cache():
    source = (SRC / "runtime/runtime_crow_transfer.cpp").read_text()
    wrapper = source.split("bool GameRuntime::beginCrowTransfer", 1)[1].split("bool GameRuntime::beginCrowScene", 1)[0]
    assert "return beginCrowScene(arrival?100225:180125);" in wrapper
    begin = source.split("bool GameRuntime::beginCrowScene", 1)[1].split("void GameRuntime::finishCrowTransfer", 1)[0]
    unload = begin.index("map_.scene.unloadAll();")
    assert begin.index("renderer.waitIdle();") < unload
    assert unload < begin.index("renderer.waitIdle();", unload) < begin.index("loadCharacter(path,")
    assert begin.index("loadCharacter(path,") < begin.index("map_.crow_transfer.startScene(")
    failure = begin.split("if(!ready)", 1)[1].split("return false;", 1)[0]
    assert failure.index("map_.crow_transfer.shutdown(") < failure.index("preloadMap();")
    finish = source.split("void GameRuntime::finishCrowTransfer", 1)[1].split("void GameRuntime::drawCrowTransfer", 1)[0]
    assert "map_.scfg.geometry_budget=gameplayGeometryBudget();" in finish
    preload = (SRC / "runtime/runtime_preload.cpp").read_text()
    reservation_guard = preload.split("if ((diagnostic_mode", 1)[1].split("{", 1)[0]
    assert "map_.crow_transfer.active()" in reservation_guard


def test_music_ducking_tracks_finite_voice_not_dialogue_ui_focus():
    source = (SRC / "runtime/runtime_audio.cpp").read_text()
    assert source.index("persistent_.finite_audio.update();") < source.index("map_.boss_music.setDialogueActive(")
    assert "const bool voiced_line = persistent_.finite_audio.voice() != 0;" in source
    assert source.index("map_.boss_music.setDialogueActive(") < source.index("map_.boss_music.update(")


def test_burg_world_driver_uses_executed_fixed_steps_without_mutating_gameplay():
    driver=(SRC/"gameplay/testing/burg_taurus_world_input.h").read_text()
    for forbidden in ("setStart(","teleport(","setFlag(","awardLot(","spawnBoss(",".heal(","setResourceMaximums("):
        assert forbidden not in driver
    player=(SRC/"runtime/runtime_player_input.cpp").read_text()
    loop=player.split("for (int step = 0; step < frame_state.simulation_steps; step++)",1)[1]
    assert loop.index("burg_world_input.tick(FixedStep::kStep,view)")<loop.index("player.update(")
    poll=(SRC/"runtime/runtime_input.cpp").read_text()
    assert "burg_world_input.tick(" not in poll
    assert "burg_world_a_tap.tick(" in poll
    assert "if(burg_a.held)frame_state.held|=KEY_A;" in poll
    assert "if(burg_a.up)frame_state.up|=KEY_A;" in poll


def test_burg_native_capture_reuses_existing_snapshot_only_at_driver_completion():
    source=(SRC/"runtime/runtime_render.cpp").read_text()
    assert "const bool burg_world_capture=cfg.dev_burg_input==40;" in source
    assert "burg_world_input.complete() || development_.burg_world_input.failed()" in source
    assert source.count("snapshotScreens(&screenshot)")==1
    assert "!screenshot_attempted && cfg.screenshot_after > 0.0f && capture_due" in source
    assert "renderer.waitIdle()" not in source


def test_residency_driver_uses_existing_post_hid_movement_consumer():
    source=(SRC / 'runtime/runtime_input.cpp').read_text()
    producer=source.index('if(cfg.dev_burg_input==BurgInputTest::kSeamResidency')
    intent=source.index('development_.burg_combat_input.direction=input.direction;',producer)
    poll=source.index('hidCircleRead(&frame_state.cp)')
    consumer=source.index('cfg.dev_burg_input>=4?development_.burg_combat_input.direction',poll)
    assert producer<intent<poll<consumer
    assert source.index('if(input.exit)',producer)<source.index('if (!diagnostic_mode && (frame_state.down & KEY_START)')


def test_what_glows_is_drawn_after_the_see_through_surfaces_of_the_map():
    """Neither writes depth: a dirt layer on the wall behind a flame would cover the flame.

    The map's module comes first: an effect its script has put out is drawn no more in the same frame."""
    source=(SRC/"runtime/runtime_render.cpp").read_text()
    eye=source.split("void GameRuntime::renderEye(",1)[1]
    order=["prepareVisuals(","SceneDrawPass::Opaque","surfaces.drawShadows(","renderer.drawCharacter(","surfaces.drawWater(","SceneDrawPass::Transparent",
           "surfaces.drawBonfires(","surfaces.drawEffects(","surfaces.drawProjectiles(","surfaces.drawBombs(","surfaces.drawTreasures(",
           "surfaces.drawGates("]
    at=[eye.index(call) for call in order]
    assert at==sorted(at)
    assert eye.count("SceneDrawPass::Transparent")==1
    # One function draws both eyes, the second from the vertices of the first (setReplay): the order cannot differ.
    assert source.count("surfaces.drawEffects(")==1 and eye.index("surfaces.setReplay(!primary)")<at[0]
