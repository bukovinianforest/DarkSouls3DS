"""Unit tests of the build orchestrator (tools/build_system). Standard library + pytest only:
no devkitPro, no converter packages and no game files are needed, so they run on every CI host.

    python -m pytest tests/build_system -q
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import subprocess
import sys
import zipfile
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))

from build_system import asset_pipeline, cli, manifest, packaging, platform_utils, toolchain, validation  # noqa: E402
from build_system import verify_dist  # noqa: E402
from build_system.platform_utils import BuildError, Logger  # noqa: E402

WINDOWS = os.name == "nt"


def write(path: Path, data: bytes | str) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    if isinstance(data, str):
        data = data.encode("utf-8")
    path.write_bytes(data)
    return path


# ------------------------------------------------------------------------------- paths
@pytest.mark.parametrize("native, expected", [
    ("C:\\devkitPro", "/c/devkitPro"),
    ("D:\\Steam Library\\DARK SOULS REMASTERED", "/d/Steam Library/DARK SOULS REMASTERED"),
    ("c:/Users/Ім'я/DS3DS", "/c/Users/Ім'я/DS3DS"),
    ("E:\\", "/e"),
])
def test_msys_path_translates_drive_paths(native: str, expected: str) -> None:
    assert platform_utils.msys_path(native) == expected


def test_msys_path_keeps_posix_paths() -> None:
    assert platform_utils.msys_path("/opt/devkitpro") == "/opt/devkitpro"


def test_msys_path_rejects_unc() -> None:
    with pytest.raises(BuildError, match="UNC"):
        platform_utils.msys_path("\\\\server\\share\\DS3DS")


def test_windows_installer_devkitpro_variable_is_resolved() -> None:
    # The devkitPro installer exports DEVKITPRO=/opt/devkitpro (an MSYS path).
    assert Path("C:/devkitPro") in toolchain._windows_msys_devkitpro("/opt/devkitpro")
    assert toolchain._windows_msys_devkitpro("/d/tools/devkitPro") == [Path("D:/tools/devkitPro")]


def test_msys_command_runs_a_login_shell(tmp_path: Path) -> None:
    chain = toolchain.Toolchain(devkitpro=Path("C:/devkitPro"), msys_root=tmp_path / "msys2")
    cmd, env = toolchain.msys_command(chain, "cmake --version", {"SOURCE_DATE_EPOCH": "1"})
    assert cmd[1:] == ["-lc", "cmake --version"] and cmd[0].endswith("bash.exe")
    assert env["MSYSTEM"] == "MSYS" and env["CHERE_INVOKING"] == "1" and env["SOURCE_DATE_EPOCH"] == "1"
    assert env["DEVKITPRO"] == "/c/devkitPro" and env["DEVKITARM"] == "/c/devkitPro/devkitARM"


def test_msys_command_without_msys_explains(tmp_path: Path) -> None:
    with pytest.raises(BuildError, match="MSYS2"):
        toolchain.msys_command(toolchain.Toolchain(devkitpro=tmp_path), "true")


def test_toolchain_description_has_no_local_path(tmp_path: Path) -> None:
    described = json.dumps(toolchain.Toolchain(devkitpro=tmp_path / "private" / "devkitpro").describe())
    assert "private" not in described


def test_explicit_devkitpro_wins(tmp_path: Path) -> None:
    assert toolchain.devkitpro_candidates(ROOT, tmp_path) == [tmp_path]


def test_missing_devkitpro_is_reported(tmp_path: Path) -> None:
    with pytest.raises(BuildError):
        toolchain.detect(ROOT, tmp_path / "nothing-here")


# ------------------------------------------------------------------------------- processes
def test_run_streams_output_and_returns_it(tmp_path: Path) -> None:
    log = Logger(tmp_path / "log.txt")
    out = platform_utils.run([sys.executable, "-c", "print('hello'); print('wörld')"], log,
                             env={**os.environ, "PYTHONUTF8": "1"}, what="probe")  # as build.ps1 sets it
    log.close()
    assert out.splitlines() == ["hello", "wörld"]
    assert "wörld" in (tmp_path / "log.txt").read_text(encoding="utf-8")


def test_run_failure_shows_the_tail(tmp_path: Path) -> None:
    log = Logger(tmp_path / "log.txt")
    with pytest.raises(BuildError) as error:
        platform_utils.run([sys.executable, "-c", "import sys; print('step 41'); sys.exit(3)"], log, what="convert")
    log.close()
    assert "exit code 3" in str(error.value) and "step 41" in str(error.value)


def test_run_missing_program_is_a_build_error(tmp_path: Path) -> None:
    with pytest.raises(BuildError, match="cannot start"):
        platform_utils.run([str(tmp_path / "no-such-tool")], Logger())


def test_run_timeout_terminates_the_child(tmp_path: Path) -> None:
    script = "import time\nwhile True:\n    print('tick', flush=True)\n    time.sleep(0.05)\n"
    with pytest.raises(BuildError, match="timed out"):
        platform_utils.run([sys.executable, "-c", script], Logger(), timeout=0.5)


def test_capture_never_raises_for_a_missing_tool(tmp_path: Path) -> None:
    code, _ = platform_utils.capture([str(tmp_path / "missing")])
    assert code != 0


def test_default_jobs_is_bounded() -> None:
    assert 1 <= platform_utils.default_jobs() <= 16


# ------------------------------------------------------------------------------- publishing
def test_replace_directory_swaps_whole_trees(tmp_path: Path) -> None:
    final = tmp_path / "dist"
    write(final / "old.txt", "old")
    staged = tmp_path / "dist.staging"
    write(staged / "new.txt", "new")
    platform_utils.replace_directory(staged, final)
    assert sorted(p.name for p in final.iterdir()) == ["new.txt"]
    assert not staged.exists() and not (tmp_path / "dist.previous").exists()


def test_remove_tree_handles_read_only_files(tmp_path: Path) -> None:
    locked = write(tmp_path / "tree" / "sub" / "locked.bin", b"x")
    os.chmod(locked, 0o444)
    platform_utils.remove_tree(tmp_path / "tree")
    assert not (tmp_path / "tree").exists()


def test_output_guard_refuses_foreign_folders(tmp_path: Path) -> None:
    write(tmp_path / "photos" / "holiday.jpg", b"jpg")
    with pytest.raises(BuildError, match="refusing"):
        cli.check_output_target(tmp_path / "photos")
    write(tmp_path / "ours" / "build-info.json", "{}")
    cli.check_output_target(tmp_path / "ours")
    cli.check_output_target(tmp_path / "missing")
    (tmp_path / "empty").mkdir()
    cli.check_output_target(tmp_path / "empty")


def make_tree(root: Path) -> Path:
    app = root / "3ds" / "DarkSouls3DS"
    write(app / "config.ini", "[paths]\ndata_root=sdmc:/3ds/DarkSouls3DS\n")
    write(app / "maps" / "m00" / "scene.dsm", bytes(range(256)) * 64)
    write(app / "ui" / "ü.dsu", b"\0" * 10)
    return app


def test_zip_is_deterministic_and_matches_the_tree(tmp_path: Path) -> None:
    tree = tmp_path / "sdmc"
    make_tree(tree)
    first = packaging.write_zip(tree, tmp_path / "a.zip", Logger())
    os.utime(tree / "3ds" / "DarkSouls3DS" / "config.ini", (1, 1))  # timestamps must not leak in
    second = packaging.write_zip(tree, tmp_path / "b.zip", Logger())
    assert first.read_bytes() == second.read_bytes()
    with zipfile.ZipFile(first) as archive:
        assert archive.namelist() == sorted(archive.namelist())
        assert all(not n.startswith("/") and "\\" not in n for n in archive.namelist())
    assert validation.verify_zip_against_tree(first, tree, "")["status"] == "PASS"
    write(tree / "3ds" / "DarkSouls3DS" / "maps" / "m00" / "scene.dsm", b"changed")
    result = validation.verify_zip_against_tree(first, tree, "")
    assert result["status"] == "FAIL" and result["mismatched"]


def test_sha256sums_use_unix_newlines(tmp_path: Path) -> None:
    write(tmp_path / "a.bin", b"a")
    out = packaging.write_sha256sums(tmp_path, ["a.bin"])
    assert out.read_bytes() == (hashlib.sha256(b"a").hexdigest() + "  a.bin\n").encode()


def test_rsf_identity_reads_the_production_title() -> None:
    assert packaging.rsf_identity(ROOT / "packaging" / "app.rsf") == ("000400000D53D100", "CTR-P-53D1")


def test_production_config_points_at_the_bundle() -> None:
    text = (ROOT / "packaging" / "config.ini").read_text(encoding="utf-8")
    assert "data_root=sdmc:/3ds/DarkSouls3DS" in text
    assert "camera_debug=0" in text and "full_roster=1" in text


# ------------------------------------------------------------------------------- manifests
def test_dataset_id_is_order_independent() -> None:
    a = {"path": "b/x", "sha1": "1" * 40}
    b = {"path": "a/y", "sha1": "2" * 40}
    expected = hashlib.sha1(f"a/y {'2' * 40}\nb/x {'1' * 40}\n".encode()).hexdigest()
    assert manifest.dataset_sha1([a, b]) == manifest.dataset_sha1([b, a]) == expected


def test_manifest_round_trip_and_verify_dist(tmp_path: Path) -> None:
    dist = tmp_path / "dist"
    app = make_tree(dist / "sdmc")
    assets = tmp_path / "assets"
    write(assets / "maps" / "m00" / "scene.dsm", (app / "maps" / "m00" / "scene.dsm").read_bytes())
    write(assets / "ui" / "ü.dsu", b"\0" * 10)
    data = manifest.write_manifest(assets, dist / "asset-manifest.json", {"conversion_profile": "test"})
    (app / "asset-manifest.json").write_bytes((dist / "asset-manifest.json").read_bytes())
    packaging.write_zip(dist / "sdmc", dist / packaging.ZIP_NAME, Logger())
    write(dist / "DarkSouls3DS.cia", b"cia")
    write(dist / "DarkSouls3DS.3dsx", b"3dsx")
    write(dist / "build-info.json", json.dumps({"mode": "full", "status": "complete",
                                                 "assets": {"dataset": data["dataset"]}}))
    packaging.write_sha256sums(dist, ["DarkSouls3DS.cia", "DarkSouls3DS.3dsx", packaging.ZIP_NAME,
                                      "asset-manifest.json", "build-info.json"])
    assert verify_dist.verify_dist(dist) == []
    assert verify_dist.main(["--sd", str(dist / "sdmc")]) == 0
    write(app / "ui" / "ü.dsu", b"\1" * 10)
    problems = verify_dist.verify_dist(dist)
    assert any("ü.dsu" in p for p in problems)


def test_incomplete_builds_are_not_accepted(tmp_path: Path) -> None:
    write(tmp_path / "build-info.json", json.dumps({"mode": "full", "status": "failed"}))
    packaging.write_sha256sums(tmp_path, ["build-info.json"])
    assert any("status" in p for p in verify_dist.verify_dist(tmp_path))


def test_compare_reports_each_kind_of_difference() -> None:
    ours = [{"path": "a", "sha256": "1"}, {"path": "b", "sha256": "2"}, {"path": "new", "sha256": "3"}]
    ref = [{"path": "a", "sha256": "1"}, {"path": "b", "sha256": "9"}, {"path": "gone", "sha256": "4"}]
    assert manifest.compare(ours, ref) == {"identical": 1, "different": ["b"], "missing": ["gone"], "extra": ["new"]}


def test_runtime_compat_id_is_stable() -> None:
    first = manifest.runtime_compat_id(ROOT)
    assert first == manifest.runtime_compat_id(ROOT) and first.startswith("rc1-")


def test_contract_check(tmp_path: Path) -> None:
    write(tmp_path / "maps" / "m18_01_00_00" / "scene.dsm", b"x")
    contract = {"required": ["maps/m18_01_00_00/scene.dsm", "ui/ui_original.dsu"], "maps": ["m18_01_00_00", "m10_01_00_00"]}
    result = validation.check_contract(tmp_path, contract)
    assert result["status"] == "FAIL"
    assert result["missing"] == ["ui/ui_original.dsu"] and result["missing_maps"] == ["m10_01_00_00"]


def test_shipped_contract_is_well_formed() -> None:
    contract = json.loads(asset_pipeline.CONTRACT.read_text(encoding="utf-8"))
    assert set(contract["maps"]) == {"m18_01_00_00", "m10_01_00_00", "m10_02_00_00"}
    assert all(not p.startswith("/") and ".." not in p for p in contract["required"])


def test_contract_requires_weapon_packs_in_every_map() -> None:
    # Stage 1 of the weapon classes: the class clips live only in wp_aNN.dsa next to c0000.
    contract = json.loads(asset_pipeline.CONTRACT.read_text(encoding="utf-8"))
    for map_id in contract["maps"]:
        for group in (20, 23, 28):
            assert f"maps/{map_id}/chars/c0000/wp_a{group}.dsa" in contract["required"]


# ------------------------------------------------------------------------------- game folder
def test_game_dir_checks_explain_common_mistakes(tmp_path: Path) -> None:
    assert "not a folder" in asset_pipeline.check_game_dir(tmp_path / "missing")[0]
    write(tmp_path / "steam" / "DATA" / "DarkSoulsRemastered.exe", b"MZ")
    assert "DATA" in asset_pipeline.check_game_dir(tmp_path / "steam")[0]
    write(tmp_path / "ptde" / "DATA" / "DARKSOULS.exe", b"MZ")
    assert "Prepare to Die" in asset_pipeline.check_game_dir(tmp_path / "ptde")[0]
    write(tmp_path / "packed" / "DarkSoulsRemastered.exe", b"MZ")
    assert "packed" in asset_pipeline.check_game_dir(tmp_path / "packed")[0]


def test_complete_game_layout_passes(tmp_path: Path) -> None:
    game = tmp_path / "DARK SOULS REMASTERED"
    write(game / "DarkSoulsRemastered.exe", b"MZ")
    for rel in asset_pipeline.REQUIRED_GAME_PATHS[1:]:
        target = game / rel
        if Path(rel).suffix:
            write(target, b"x")
        else:
            target.mkdir(parents=True, exist_ok=True)
    assert asset_pipeline.check_game_dir(game) == []


# ------------------------------------------------------------------------------- command line
def test_command_line_options() -> None:
    args = cli.parse_args(["D:/Games/DSR", "--jobs", "3", "--output", "out", "--clean", "--resume",
                           "--assets-only", "--devkitpro", "C:/devkitPro", "--makerom", "makerom.exe"])
    assert args.jobs == 3 and args.clean and args.resume and args.assets_only
    assert args.game_dir == Path("D:/Games/DSR") and args.output == Path("out")
    assert cli.parse_args(["--runtime-only"]).runtime_only
    assert cli.parse_args(["--check-dependencies"]).check_dependencies


def test_modes_are_exclusive() -> None:
    with pytest.raises(SystemExit):
        cli.parse_args(["--assets-only", "--runtime-only"])


def test_help_works_from_every_entry_point() -> None:
    out = subprocess.run([sys.executable, str(ROOT / "tools" / "build_system"), "--help"], capture_output=True,
                         text=True, encoding="utf-8")
    assert out.returncode == 0
    for option in ("--jobs", "--output", "--clean", "--resume", "--assets-only", "--runtime-only",
                   "--check-dependencies", "--devkitpro", "--makerom"):
        assert option in out.stdout


def test_source_date_epoch_override(monkeypatch: pytest.MonkeyPatch) -> None:
    monkeypatch.setenv("SOURCE_DATE_EPOCH", "1796601969")
    assert cli.source_date_epoch() == "1796601969"


# ------------------------------------------------------------------------------- asset recipe engine
def _write_step(rel: str, text: str):
    def run(ctx) -> None:  # noqa: ANN001
        write(ctx.overlay / rel, text)
    return run


def _blocked_step(ctx) -> None:  # noqa: ANN001
    from build_system.asset_recipe import StepBlocked
    raise StepBlocked("input already holds this step's result")


def _recipe(tmp_path: Path, steps, resume: bool):  # noqa: ANN001
    from build_system.asset_recipe import Recipe
    return Recipe(steps, tmp_path / "work", tmp_path / "game", {"fingerprint": "x"}, "code", Path(sys.executable),
                  {}, tmp_path / "tex3ds", 2, Logger(tmp_path / "log.txt"), resume)


def test_recipe_overlays_gaps_and_resume(tmp_path: Path) -> None:
    from build_system.asset_recipe import Step
    steps = [Step("a", 5, _write_step("maps/m/a.txt", "a1")),
             Step("b", 5, _write_step("maps/m/a.txt", "b1"), reads_bundle=True),
             Step("needs-x", 6, _write_step("x.txt", "x"), requires=("maps/m/x.dsa",)),
             Step("superseded", 6, _blocked_step, reads_bundle=True),
             Step("c", 7, _write_step("ui/c.txt", "c1"))]
    recipe = _recipe(tmp_path, steps, resume=False)
    dataset = recipe.run()
    assert (dataset / "maps/m/a.txt").read_text() == "b1"  # a later overlay replaces an earlier one
    assert (dataset / "ui/c.txt").read_text() == "c1"
    assert not (dataset / "x.txt").exists()
    assert recipe.blocked == {"needs-x": ["maps/m/x.dsa"], "superseded": ["input already holds this step's result"]}
    again = _recipe(tmp_path, steps, resume=True)
    again.run()
    assert again.reused == ["a", "b", "c"]
    steps[2] = Step("c2", 7, _write_step("ui/c.txt", "c2"))
    changed = _recipe(tmp_path, steps[:2] + [steps[2]], resume=True)
    assert (changed.run() / "ui/c.txt").read_text() == "c2"
    assert changed.reused == ["a", "b"]


def test_shared_player_step_moves_the_common_files_and_leaves_no_empty_folder(tmp_path: Path) -> None:
    from build_system import recipe_steps
    from build_system.asset_recipe import Step

    def player(ctx) -> None:  # noqa: ANN001
        for map_id in recipe_steps.MAPS:
            folder = ctx.map_overlay(map_id)
            write(folder / "scene.dsm", b"scene")
            write(folder / "chars" / "c0000" / "ar_10000.dsa", b"armour")
            write(folder / "chars" / "c0000" / "c0000.dsa", b"lever" if map_id == recipe_steps.BURG else b"player")
    step = next(s for s in recipe_steps.production_steps() if s.name == "shared-player")
    dataset = _recipe(tmp_path, [Step("player", 7, player), step], resume=False).run()
    files = {p.relative_to(dataset).as_posix(): p.read_bytes() for p in dataset.rglob("*") if p.is_file() and p.name != "scene.dsm"}
    # The class creator reads the armour packs in the shared folder only (character_creator_3ds.cpp).
    assert files == {"chars/c0000/ar_10000.dsa": b"armour", "chars/c0000/c0000.dsa": b"player",
                     f"maps/{recipe_steps.BURG}/chars/c0000/c0000.dsa": b"lever"}
    # The game takes any chars/c0000 of a map for the map's own player (loadActors).
    assert not (dataset / "maps" / recipe_steps.FIRELINK / "chars").exists()
    assert (dataset / "maps" / recipe_steps.FIRELINK / "scene.dsm").is_file()
    contract = {"required": [f"maps/{recipe_steps.FIRELINK}/chars/c0000/ar_10000.dsa"], "maps": list(recipe_steps.MAPS)}
    assert validation.check_contract(dataset, contract)["status"] == "PASS"
    contract["required"].append(f"maps/{recipe_steps.FIRELINK}/chars/c2500/ar_10000.dsa")
    assert validation.check_contract(dataset, contract)["missing_count"] == 1


def test_recipe_skips_superseded_steps(tmp_path: Path) -> None:
    from build_system.asset_recipe import Step
    steps = [Step("old", 5, _write_step("maps/m/p.txt", "old"), superseded_by="new"),
             Step("new", 5, _write_step("maps/m/p.txt", "new"))]
    recipe = _recipe(tmp_path, steps, resume=False)
    assert (recipe.run() / "maps/m/p.txt").read_text() == "new"
    assert recipe.superseded == {"old": "new"}
    assert [s.name for s in recipe.steps] == ["new"]
    with pytest.raises(BuildError):
        _recipe(tmp_path, [Step("old", 5, _write_step("x.txt", "x"), superseded_by="missing")], resume=False)


def test_asset_contract_lists_every_production_file_once() -> None:
    contract = json.loads(asset_pipeline.CONTRACT.read_text(encoding="utf-8"))
    groups = [set(contract[k]) for k in ("required", "unreferenced", "unused", "removed")]
    assert sum(len(g) for g in groups) == contract["file_count"] == len(set().union(*groups))
    psx = {"psx12", "psx12d", "psx15", "psx15d"}
    assert all(psx & set(p.split("/")) or p == "psx-manifest.json" for p in contract["removed"])
    assert not any(psx & set(p.split("/")) for p in contract["required"] + contract["unreferenced"])
    assert all(p.startswith("maps/") and p.split("/")[2] == "textures" for p in contract["unreferenced"])
    # Nothing in the runtime opens an "unused" file by name.
    sources = "\n".join(p.read_text(encoding="utf-8", errors="replace")
                        for p in (ROOT / "src").rglob("*") if p.suffix in (".cpp", ".h"))
    assert contract["unused"] and not any(Path(p).name in sources for p in contract["unused"])


def test_production_recipe_player_chain() -> None:
    from build_system.recipe_steps import PLAYER_ORDER, production_steps
    steps = {s.name: s for s in production_steps()}
    names = list(steps)
    assert steps["warrior"].superseded_by == "player-base"
    assert names.index("player-base") < names.index("drake-sword") < names.index("creator")
    assert not any("psx" in n for n in names)
    # Derived numeric data only: clip ids per map, no names or game text.
    order = json.loads(PLAYER_ORDER.read_text(encoding="utf-8"))["maps"]
    assert set(order) == {"m18_01_00_00", "m10_01_00_00", "m10_02_00_00"}
    for ids in order.values():
        assert ids and all(type(i) is int for i in ids) and len(set(ids)) == len(ids)


def test_treasure_scope_port_reads_the_tracked_header() -> None:
    from build_system.ports.treasure_scope import scope_from_header
    from build_system.recipe_steps import TREASURE_HEADER, production_steps
    scope = scope_from_header(TREASURE_HEADER.read_text(encoding="utf-8"))
    # 29/89 plus the seven Parish corpse treasures (burg_encounters.PARISH_TREASURES), one lot each.
    assert len(scope["static"]) == 36 and len(scope["lots"]) == 96
    assert all(set(r) <= {"map", "part", "lot", "flag", "opened_flag"} for r in scope["static"])
    names = [s.name for s in production_steps()]
    assert "treasure" in names and "firelink-bonfire" in names


def test_player_base_leaves_the_drake_sword_dummy_to_its_step() -> None:
    from build_system.recipe_steps import PLAYER_ORDER, production_steps
    recorded = json.loads(PLAYER_ORDER.read_text(encoding="utf-8"))
    dummies = recorded["dummies"]
    # drake_sword_assembly appends dummy 1 and refuses a base whose other bindings it would change.
    assert dummies == [2, 230, 231, 246, 131, 5, 17] and 1 not in dummies
    names = [s.name for s in production_steps()]
    assert names.index("player-base") < names.index("drake-sword")


def test_player_base_appends_the_spell_cast_dummies() -> None:
    from build_system.ports.player_base import CAST_DUMMIES
    header = (ROOT / "src/gameplay/character/magic_source_tables.h").read_text(encoding="utf-8")
    table = header.split("kCastClips[]={", 1)[1].split("};", 1)[0]
    named = {int(row.split(",")[6]) for row in table.split("{")[1:]}
    # every cast dummy is bound in c0000 (dummy 1, the right hand, comes with the Drake Sword step)
    assert named - {1} == set(CAST_DUMMIES)
    player = (ROOT / "tools/asset_converter/dsconv/player.py").read_text(encoding="utf-8")
    refs = player.split("binders.extra_dummy_refs = (", 1)[1].split(")", 1)[0]
    assert set(CAST_DUMMIES) <= {int(r) for r in refs.split(",")}
    # 132 has no attach bone (source attach -1, parent = the static parry root): the sound-dummy path
    # skips it, so it must go through bind_alignment_dummy like 131.
    aligned = player.split("for reference in (", 1)[1].split(")", 1)[0]
    assert {131, 132} <= {int(r) for r in aligned.split(",")}


def test_player_base_keeps_the_points_crossbows_shoot_from(monkeypatch) -> None:
    # asset_checks refuses a player model without them.
    monkeypatch.syspath_prepend(ROOT / "tools" / "asset_converter")
    from build_system.ports.player_base import CAST_DUMMIES, kept_dummies
    from dsconv.player import CROSSBOW_MUZZLES
    recorded = [2, 230, 231, 246, 131]
    kept = kept_dummies(recorded)
    assert kept[:len(recorded) + len(CAST_DUMMIES) + len(CROSSBOW_MUZZLES)] == (*recorded, *CAST_DUMMIES, *CROSSBOW_MUZZLES)
    assert len(set(kept)) == len(kept)
    # Every point a grab or a critical holds the player by, a mimic's too (critical_source_tables.h).
    player = (ROOT / "tools/asset_converter/dsconv/player.py").read_text(encoding="utf-8")
    aligned = {int(r) for r in player.split("for reference in (", 1)[1].split(")", 1)[0].split(",")}
    assert {228, 245} <= aligned <= set(kept)


def test_crow_return_splices_its_rows_into_the_tracked_visibility_table() -> None:
    from build_system.ports.crow_return import ROW, splice_visibility
    tracked = (ROOT / "src/gameplay/cutscene/crow_transfer_source.h").read_text(encoding="utf-8")
    forward_scenes = {180125, 100225}
    lines = tracked.splitlines()
    returning = [line for line in lines if ROW.match(line) and int(ROW.match(line).group(1)) not in forward_scenes]
    assert len(returning) == 7
    forward_only = "\n".join(line for line in lines if line not in returning) + "\n"
    return_header = "\n".join(["// return", *returning, "};"]) + "\n"
    assert splice_visibility(forward_only, return_header, forward_scenes) == tracked
    assert splice_visibility(tracked, return_header, forward_scenes) == tracked  # a rerun replaces, never repeats


def test_sound_record_lists_production_order_and_ids_only() -> None:
    from build_system.recipe_steps import SOUND_RECORD, production_steps
    record = json.loads(SOUND_RECORD.read_text(encoding="utf-8"))
    assert sorted(record["base"]) == ["m10_01_00_00", "m10_02_00_00"]
    assert [a["name"] for a in record["additions"]] == ["bomb", "resin", "homeward", *(f"breakables-{m}" for m in ("m18_01_00_00", "m10_02_00_00", "m10_01_00_00")), "firelink-lift"]
    assert all(a.get("maps") == [a["name"].removeprefix("breakables-")] for a in record["additions"][3:6])
    assert record["additions"][6]["maps"] == ["m10_02_00_00"]   # the lift o1460 lives in Firelink only
    for entry in [*record["base"].values(), *record["additions"]]:
        assert all(isinstance(i, int) for cue in entry["cues"] for i in cue) and all(isinstance(f, int) for f in entry["floors"])
        assert all(re.fullmatch(r"frpg_[a-z0-9]+", f) for f in entry["fevs"])
    names = [s.name for s in production_steps()]
    assert names.index("crow-transfer") < names.index("sound-banks") < names.index("crow-return") < names.index("sound-additions")
    # breakables binds the final scene and collision: the two steps after it that write one bind it again; the models, props and event
    # scripts name the sounds of a map; the steps before the last read the player in the maps' own folders.
    start = names.index("sound-additions")
    assert names[start:start + 10] == ["sound-additions", "gargoyle-sounds", "breakables", "story-objects", "doors-and-bodies", "people", "bounce-clips", "map-sounds",
                                      "items", "shared-player"]
    # The story objects of Firelink come after the breakables that bind the scene, before the events and the seams that read them.
    assert names.index("breakables") < names.index("story-objects") < names.index("people") < names.index("map-seams")
    # The gargoyle bank step is keyed on its module, so editing it reruns that step.
    from build_system.recipe_steps import _file_digest
    from build_system.asset_recipe import CONVERTER
    step = next(s for s in production_steps() if s.name == "gargoyle-sounds")
    assert step.params["port"] == _file_digest(CONVERTER / "dsconv" / "gameplay" / "gargoyle_sounds.py")


def test_out_of_view_step_adds_its_tables_and_leaves_the_rest(tmp_path):
    from build_system import recipe_steps
    from build_system.asset_recipe import StepContext

    dataset, root = tmp_path / "dataset", tmp_path / "step"
    for map_id in recipe_steps.MAPS:
        folder = dataset / "maps" / map_id
        folder.mkdir(parents=True)
        for name in ("scene.dsm", "collision.dsc", "wall.t3x"):
            (folder / name).write_bytes(f"{map_id} {name}".encode())

    class Context(StepContext):
        def module(self, module, *args, what=None, cwd=None):
            maps = Path(args[args.index("--maps-dir") + 1])
            for folder in sorted(maps.iterdir()):
                assert (folder / "scene.dsm").read_bytes() == (dataset / "maps" / folder.name / "scene.dsm").read_bytes()
                (folder / {"dsconv.map_sight": "sight.dss", "dsconv.map_clusters": "clusters.dct"}[module]).write_bytes(b"x")
            return ""

    step = next(s for s in recipe_steps.production_steps() if s.name == "out-of-view")
    recipe_steps.out_of_view(Context(step=step, game=tmp_path, python=Path(sys.executable), env={}, tex3ds=tmp_path, jobs=1,
                                     root=root, overlay=root / "overlay", dataset=dataset, headers=root / "headers", log=None))
    made = sorted(p.relative_to(root / "overlay").as_posix() for p in (root / "overlay").rglob("*") if p.is_file())
    assert made == sorted(f"maps/{m}/{n}" for m in recipe_steps.MAPS for n in ("sight.dss", "clusters.dct"))
    assert not (root / "removed.json").exists()


def test_the_other_maps_follow_the_shared_player_and_a_smaller_set_leaves_after_the_seams(tmp_path: Path) -> None:
    from build_system import recipe_steps as RS
    from build_system.asset_recipe import Step
    every = [s.name for s in RS.production_steps() if s.name != "crow-videos"]
    assert every[every.index("shared-player") + 1:] == [f"world-{m}" for m in RS.DATA_MAPS] + ["map-seams", "story-scenes", "out-of-view", "compact-keys"]
    # Every map is still converted: a border needs both sides.
    some = [s.name for s in RS.production_steps(cli._maps("m10_00,m15_01")) if s.name != "crow-videos"]
    assert some == every[:-2] + ["unpublished-maps"] + every[-2:]
    assert cli._maps("all") == RS.MAPS + RS.DATA_MAPS and cli._maps("none") == RS.MAPS == cli._maps("m10_01")
    for bad in ("m99", "m1"):
        with pytest.raises(argparse.ArgumentTypeError):
            cli._maps(bad)
    with pytest.raises(BuildError):
        RS.production_steps(("m99_00_00_00",))

    def bundle(ctx) -> None:  # noqa: ANN001
        for map_id in RS.MAPS + RS.DATA_MAPS[:2]:
            write(ctx.map_overlay(map_id) / "scene.dsm", map_id.encode())
        write(ctx.overlay / "items" / "catalog.dsi", b"items")
    step = Step("unpublished-maps", 7, RS.unpublished(RS.MAPS + RS.DATA_MAPS[:1]), reads_bundle=True)
    dataset = _recipe(tmp_path, [Step("bundle", 7, bundle), step], resume=False).run()
    assert sorted(p.name for p in (dataset / "maps").iterdir()) == sorted(RS.MAPS + RS.DATA_MAPS[:1])
    assert (dataset / "items" / "catalog.dsi").is_file()


def test_the_converters_own_list_of_maps_agrees_with_the_recipe() -> None:
    pytest.importorskip("numpy")  # converter environment only: the build tests of the CI run with pytest alone
    from build_system import recipe_steps as RS
    sys.path.insert(0, str(ROOT / "tools" / "roadmap"))
    import convert_all
    assert set(convert_all.HAND_WRITTEN) == set(RS.MAPS)
    header = (ROOT / "src/gameplay/progression/world_maps.h").read_text(encoding="utf-8")
    table = header[header.index("kMaps[]"):header.index("};", header.index("kMaps[]"))]
    assert set(re.findall(r"\"(m\d\d_\d\d_\d\d_\d\d)\",", table)) == set(RS.MAPS + RS.DATA_MAPS)


def test_seams_and_compact_keys_take_only_what_they_changed(tmp_path: Path) -> None:
    from build_system import recipe_steps as RS
    from build_system.asset_recipe import StepContext
    dataset, calls = tmp_path / "dataset", []
    for map_id in ("m10_00_00_00", "m10_03_00_00", "m18_02_00_00"):
        for name in RS.SEAM_FILES[:3]:
            write(dataset / "maps" / map_id / name, b"old")
        write(dataset / "maps" / map_id / "chars" / "c2500" / "c2500.dsa", b"long keys")
    # The moving parts whose travel is in a collision.bvh: without them the step cannot build that file again.
    moving = [f"objs/{m}/{m}.dsa" for m in re.findall(r'"(o\d+)": \(', re.search(
        r"^MOVING_PARTS = .*$", (ROOT / "tools/asset_converter/dsconv/breakable_pack.py").read_text(encoding="utf-8"), re.M)[0])]
    assert len(moving) == 2
    for name in ("events.dsq", *moving):
        write(dataset / "maps" / "m10_00_00_00" / name, b"moves")
    write(dataset / "chars" / "c0000" / "mesh.dsa", b"mesh")

    class Context(StepContext):
        def module(self, module, *args, what=None, cwd=None):
            calls.append(module)
            if module == "dsconv.map_seams":
                assert Path(args[args.index("--game-dir") + 1]).name == "zone-game"
                folder = Path(args[args.index("--maps-dir") + 1]) / "m10_00_00_00"
                assert all((folder / name).read_bytes() == b"moves" for name in ("events.dsq", *moving))
                (folder / "collision.dsc").write_bytes(b"borrowed")
                (folder / "seams.dsw").write_bytes(b"seam")
            elif module == "dsconv.compact_keys":
                for path in Path(args[0]).rglob("*.dsa"):
                    write(Path(args[args.index("--out") + 1]) / path.relative_to(args[0]), path.read_bytes().replace(b"long ", b""))
            return ""

    def made(step) -> list[str]:  # noqa: ANN001
        root = tmp_path / step.__name__
        root.mkdir()
        step(Context(step=RS.Step(step.__name__, 7, step), game=tmp_path, python=Path(sys.executable), env={}, tex3ds=tmp_path, jobs=1,
                     root=root, overlay=root / "overlay", dataset=dataset, headers=root / "headers", log=None))
        return sorted(p.relative_to(root / "overlay").as_posix() for p in (root / "overlay").rglob("*") if p.is_file())
    assert made(RS.map_seams) == ["maps/m10_00_00_00/collision.dsc", "maps/m10_00_00_00/seams.dsw"]
    assert calls == ["dsconv.map_zones", "dsconv.map_seams"]
    assert made(RS.compact_keys) == [f"maps/{m}/chars/c2500/c2500.dsa" for m in ("m10_00_00_00", "m10_03_00_00", "m18_02_00_00")]
    assert (dataset / "maps/m10_00_00_00/collision.dsc").read_bytes() == b"old"


def test_a_map_may_go_without_a_cluster_table_but_not_without_sight(tmp_path: Path) -> None:
    # dsconv.map_clusters writes no table for a map that would need too large a one (Oolacile).
    from build_system import recipe_steps as RS
    from build_system.asset_recipe import StepContext
    dataset, maps = tmp_path / "dataset", ("m12_00_00_00", "m12_01_00_00")
    for map_id in maps:
        for name in ("scene.dsm", "collision.dsc"):
            write(dataset / "maps" / map_id / name, b"map")

    def made(case: str, without: tuple[str, str]) -> list[str]:
        class Context(StepContext):
            def module(self, module, *args, what=None, cwd=None):
                name = {"dsconv.map_sight": "sight.dss", "dsconv.map_clusters": "clusters.dct"}[module]
                for map_id in maps:
                    if (map_id, name) != without:
                        write(Path(args[args.index("--maps-dir") + 1]) / map_id / name, b"table")
                return ""
        root = tmp_path / case
        root.mkdir()
        RS.out_of_view(Context(step=RS.Step("out-of-view", 7, RS.out_of_view), game=tmp_path, python=Path(sys.executable), env={},
                               tex3ds=tmp_path, jobs=1, root=root, overlay=root / "overlay", dataset=dataset,
                               headers=root / "headers", log=None))
        return sorted(p.relative_to(root / "overlay").as_posix() for p in (root / "overlay").rglob("*") if p.is_file())
    assert made("clusters", ("m12_01_00_00", "clusters.dct")) == [
        "maps/m12_00_00_00/clusters.dct", "maps/m12_00_00_00/sight.dss", "maps/m12_01_00_00/sight.dss"]
    with pytest.raises(BuildError, match="sight.dss"):
        made("sight", ("m12_01_00_00", "sight.dss"))


def test_firelink_lift_step_runs_before_the_steps_that_extend_its_output() -> None:
    from build_system.recipe_steps import production_steps
    steps = {s.name: s for s in production_steps()}
    names = list(steps)
    assert steps["firelink-lift"].stage == 5 and steps["firelink-lift"].reads_bundle
    # It reads the Firelink map after its own companions and writes both maps' collision; adjacent-visuals copies
    # around its scene, parish-gate sweeps the Burg BVH it rebuilt, breakables re-sweeps both after appending.
    assert names.index("firelink-bonfire") < names.index("firelink-lift") < names.index("adjacent-visuals") \
        < names.index("parish-gate") < names.index("sound-additions") < names.index("breakables")



def test_character_chains_hold_ids_and_named_pins_only() -> None:
    from build_system.recipe_steps import CHARACTER_CHAINS, production_steps
    record = json.loads(CHARACTER_CHAINS.read_text(encoding="utf-8"))
    ids = [*record["n6024"]["clips"], *(i for chain in (record["c2792"]["appends"], record["n6024"]["appends"],
                                                        *record["firelink"]["appends"].values()) for step in chain for i in step),
           *record["firelink"]["without_clips"], *record["firelink"]["merchant_clips"]]
    assert ids and all(isinstance(i, int) for i in ids)
    assert record["firelink"]["without_clips"] == [500]
    assert record["firelink"]["legacy_bc1_alpha_models"] == ["n6070", "n6270"]
    names = [s.name for s in production_steps()]
    for step in ("optional-characters", "firelink-characters", "burg-ladder", "burg-music"):
        assert names.index(step) < names.index("sound-additions")


def test_burg_lineage_record_holds_numbers_and_part_names_and_runs_before_the_parish_steps() -> None:
    from build_system.recipe_steps import BURG_LINEAGE, production_steps
    record = json.loads(BURG_LINEAGE.read_text(encoding="utf-8"))
    assert sorted(record["models"]) == ["c2500", "c2540", "c2550"]
    for model, spec in record["models"].items():
        assert isinstance(spec["variation"], int) and isinstance(spec["crossbow"], bool)
        assert spec["clips"] and all(isinstance(i, int) for i in spec["clips"])
        assert all(isinstance(i, int) for step in spec["appends"] for i in step)
        for row in spec["instances"]:
            assert re.fullmatch(rf"{model}_\d{{4}}", row["part"])
            assert all(isinstance(v, float) for v in (*row["position"], row["yaw"]))
            assert all(isinstance(v, int) for v in (*row["draw_groups"], row["entity"], row["display_mask"]))
        for parts in spec["extends"]:
            assert all(re.fullmatch(rf"{model}_\d{{4}}", part) for part in parts)
    names = [s.name for s in production_steps()]
    assert names.index("hellkite") < names.index("burg-lineage") < names.index("parish-garrison")


def test_adjacent_visuals_runs_after_the_burg_cell_split_and_before_the_parish_gate() -> None:
    # The export refuses a scene that streaming_cells cannot split afterwards, and parish_gate zeroes chunk
    # triangles that the export would count again (docs/ASSET_RECIPE.md, step adjacent-visuals).
    from build_system.recipe_steps import production_steps
    steps = {s.name: s for s in production_steps()}
    names = list(steps)
    assert names.index("burg-cells") < names.index("adjacent-visuals") < names.index("parish-gate")
    assert steps["adjacent-visuals"].reads_bundle


def test_only_the_maps_production_converted_before_the_cutout_rule_pin_it() -> None:
    from build_system.recipe_steps import ASYLUM, BURG, CUTOUT_MIN, FIRELINK, production_steps
    assert CUTOUT_MIN == {ASYLUM: 0, FIRELINK: 0}
    steps = {s.name: s for s in production_steps()}
    assert steps[f"map-{ASYLUM}"].params["cutout_min"] == 0
    assert "cutout_min" not in steps[f"map-{BURG}"].params


def test_adjacent_name_pins_hold_hashes_and_names_only() -> None:
    from build_system.recipe_steps import ADJACENT_NAMES
    record = json.loads(ADJACENT_NAMES.read_text(encoding="utf-8"))
    rows = [row for pins in record["names"].values() for row in pins]
    assert rows
    for row in rows:
        assert set(row) == {"source", "sha256", "name"}
        assert re.fullmatch(r"[0-9a-f]{64}", row["sha256"])
        assert re.fullmatch(r"adj_[0-9a-f]{24}", row["name"])
        assert re.fullmatch(r"[a-z0-9_]+", row["source"])


def test_adjacent_name_pins_keep_names_of_the_contract() -> None:
    from build_system.recipe_steps import ADJACENT_NAMES
    contract = (ROOT / "tools/build_system/asset_contract.json").read_text(encoding="utf-8")
    for map_id, pins in json.loads(ADJACENT_NAMES.read_text(encoding="utf-8"))["names"].items():
        for row in pins:
            assert f"maps/{map_id}/textures/{row['name']}.t3x" in contract
            assert row["name"] != "adj_" + row["sha256"][:24]     # else the pin does nothing


def test_merchant_camera_keeps_the_collision_format_its_compiled_crcs_were_taken_from() -> None:
    from build_system.recipe_steps import MERCHANT_CAMERA_COLLISION_VERSION, production_steps
    step = next(s for s in production_steps() if s.name == "merchant-camera")
    assert MERCHANT_CAMERA_COLLISION_VERSION == 1
    assert step.params["collision_version"] == MERCHANT_CAMERA_COLLISION_VERSION


def test_homeward_icon_follows_the_death_skin_and_precedes_the_drake_sword() -> None:
    # The port appends into the skin that trade-death completes; drake-sword then finds its icon present.
    from build_system.recipe_steps import production_steps
    names = [s.name for s in production_steps()]
    assert names.index("trade-death") < names.index("homeward-icon") < names.index("drake-sword")
    step = next(s for s in production_steps() if s.name == "homeward-icon")
    assert step.reads_bundle and "port" in step.params


def test_asylum_kick_appends_exactly_the_clips_the_runtime_requires() -> None:
    # actor_lifecycle.cpp requires 2050 (+12050 for c2500) and logs "required source kick receiving clip".
    from build_system.ports import asylum_kick
    from build_system.recipe_steps import production_steps
    runtime = (ROOT / "src/runtime/actor_lifecycle.cpp").read_text(encoding="utf-8")
    assert "required source kick receiving clip" in runtime
    assert asylum_kick.CLIPS == {"c2500": (2050, 12050), "c2550": (2050,)}
    names = [s.name for s in production_steps()]
    assert names.index("map-m18_01_00_00") < names.index("asylum-kick")


def test_far_lod_pin_covers_the_asylum_and_firelink_only() -> None:
    # Production's Asylum and Firelink scenes kept the far-LOD rule from before 991e798; Burg did not.
    from build_system.recipe_steps import ASYLUM, BURG, FIRELINK, production_steps
    params = {s.name: s.params for s in production_steps() if s.name.startswith("map-")}
    assert params[f"map-{ASYLUM}"]["far_lod_without_uv_seams"] is True
    assert params[f"map-{FIRELINK}"]["far_lod_without_uv_seams"] is True
    assert "far_lod_without_uv_seams" not in params[f"map-{BURG}"]


def test_far_lod_port_switches_off_only_the_uv_seam_branch(monkeypatch: pytest.MonkeyPatch) -> None:
    pytest.importorskip("meshoptimizer")  # converter environment only (tools/.venv, build/venv-py313)
    sys.path.insert(0, str(ROOT / "tools" / "asset_converter"))
    import types
    from dsconv import geometry, profiles
    from build_system.ports import convert_map
    seen = {}
    stub = types.ModuleType("convert")
    stub.main = lambda argv: seen.update(argv=argv, seams=geometry._has_uv_seams, cutout=profiles.PROFILES["low"].cutout_min,
                                         pieces=geometry.FAR_KEEPS_PIECES) or 0
    monkeypatch.setitem(sys.modules, "convert", stub)
    monkeypatch.setattr(geometry, "_has_uv_seams", geometry._has_uv_seams)
    monkeypatch.setattr(geometry, "FAR_KEEPS_PIECES", geometry.FAR_KEEPS_PIECES)
    monkeypatch.setitem(profiles.PROFILES, "low", profiles.PROFILES["low"])
    original = geometry._has_uv_seams
    assert convert_map.main(["--cutout-min", "0", "--quality", "low", "--map", "m"]) == 0
    assert seen["seams"] is original and seen["cutout"] == 0 and seen["argv"] == ["--map", "m", "--quality", "low"]
    assert seen["pieces"] is True
    assert convert_map.main(["--cutout-min", "0", "--far-lod-without-uv-seams", "--quality", "low"]) == 0
    assert seen["seams"] is not original and seen["seams"](None) is False and seen["pieces"] is False

# ------------------------------------------------------------------------------- repository hygiene
def test_build_system_sources_have_no_private_paths() -> None:
    sources = [*(ROOT / "tools" / "build_system").rglob("*.py"), *(ROOT / "tools" / "build_system").rglob("*.json"),
               ROOT / "build.sh", ROOT / "build.ps1", ROOT / "build.bat", ROOT / "packaging" / "config.ini"]
    for path in sources:
        text = path.read_text(encoding="utf-8")
        for needle in ("/home/", "C:\\Users\\", "/Users/"):
            assert needle not in text, f"{path.name} contains {needle}"


def test_batch_file_uses_crlf() -> None:
    data = (ROOT / "build.bat").read_bytes()
    assert b"\r\n" in data and data.count(b"\n") == data.count(b"\r\n")


def test_bell_video_step(tmp_path: Path, monkeypatch: pytest.MonkeyPatch) -> None:
    # The recorded cutscene 100100 pack ships with the repository; the step checks it and installs it.
    from build_system import recipe_steps as RS
    from build_system.asset_recipe import Step
    contract = json.loads((ROOT / "tools/build_system/asset_contract.json").read_text())
    assert "maps/m10_01_00_00/cinematics/s100100.dsv" in contract["required"]
    assert hashlib.sha256(RS.BELL_VIDEO.read_bytes()).hexdigest() == RS.BELL_VIDEO_SHA256
    names = [s.name for s in RS.production_steps()]
    assert names.index("bell-video") == names.index("bell-gargoyles") + 1
    steps = [Step("bell-video", 7, RS.bell_video)]
    dataset = _recipe(tmp_path / "ok", steps, resume=False).run()
    assert (dataset / "maps/m10_01_00_00/cinematics/s100100.dsv").read_bytes() == RS.BELL_VIDEO.read_bytes()
    forged = write(tmp_path / "forged.dsv", b"DSV1" + bytes(60))
    monkeypatch.setattr(RS, "BELL_VIDEO", forged)
    with pytest.raises(BuildError):
        _recipe(tmp_path / "bad", steps, resume=False).run()
