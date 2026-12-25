"""Acceptance scenarios of the asset recipe engine (tools/build_system/asset_recipe.py) on synthetic steps.

The recipe is an ordered list of steps; a step's key chains the previous step's key, so a change
re-runs that step and every later one (docs/ASSET_RECIPE.md). The scenarios below pin that
behaviour: reuse, invalidation, integrity of reused outputs, blocking, interruption, parallel
determinism and failures. Standard library + pytest only; no game data, no converter.

The synthetic graph: T is a source step, A and B read T's output, C reads A's output, D is
independent. In recipe order that is T, A, B, C, D.
"""
from __future__ import annotations

import hashlib
import json
import os
import signal
import subprocess
import sys
from collections import Counter
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1].parent
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT / "tools"))

from build_system import asset_pipeline, cli  # noqa: E402
from build_system.asset_recipe import Recipe, Step, StepBlocked  # noqa: E402
from build_system.platform_utils import BuildError, Logger  # noqa: E402

CALLS: Counter = Counter()  # converter invocations per step name (in-process runs)


def _write(path: Path, data: str) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(data, encoding="utf-8")
    return path


def _game(root: Path, t: str = "T source", d: str = "D source") -> Path:
    """A minimal game folder for asset_pipeline.game_fingerprint: T's input in map/, D's in chr/."""
    _write(root / "DarkSoulsRemastered.exe", "exe")
    _write(root / "map" / "t.src", t)
    _write(root / "chr" / "d.src", d)
    return root


# ------------------------------------------------------------------------------------ steps
def source_step(ctx) -> None:  # noqa: ANN001
    """Convert one game file (params['input']) into params['out']."""
    CALLS[ctx.step.name] += 1
    source = ctx.game / ctx.step.params["input"]
    if not source.is_file():
        raise StepBlocked(f"input {ctx.step.params['input']} is missing from the game folder")
    _write(ctx.overlay / ctx.step.params["out"], f"{ctx.step.name}({source.read_text(encoding='utf-8')})")


def derived_step(ctx) -> None:  # noqa: ANN001
    """Read params['from'] from the bundle so far and write params['out']."""
    CALLS[ctx.step.name] += 1
    text = (ctx.dataset / ctx.step.params["from"]).read_text(encoding="utf-8")
    _write(ctx.overlay / ctx.step.params["out"], f"{ctx.step.name}[{ctx.step.params.get('profile', 1)}]({text})")


def failing_step(ctx) -> None:  # noqa: ANN001
    CALLS[ctx.step.name] += 1
    raise BuildError(f"{ctx.step.name}: converter exited with status 1")


def empty_step(ctx) -> None:  # noqa: ANN001
    CALLS[ctx.step.name] += 1


def killed_step(ctx) -> None:  # noqa: ANN001
    """Writes part of its output, then dies like a converter under SIGKILL when RECIPE_TEST_KILL is set."""
    CALLS[ctx.step.name] += 1
    _write(ctx.overlay / ctx.step.params["out"], "partial")
    if os.environ.get("RECIPE_TEST_KILL") == "1":
        os.kill(os.getpid(), signal.SIGKILL)
    _write(ctx.overlay / ctx.step.params["out"], f"{ctx.step.name}(complete)")


def graph(a_profile: int = 1, group: str = "") -> list[Step]:
    """T, A, B, C, D; every edge is a required build dependency (`requires`)."""
    return [
        Step("T", 5, source_step, params={"input": "map/t.src", "out": "maps/m/t.txt"}),
        Step("A", 6, derived_step, params={"from": "maps/m/t.txt", "out": "a.txt", "profile": a_profile},
             reads_bundle=True, requires=("maps/m/t.txt",), group=group),
        Step("B", 6, derived_step, params={"from": "maps/m/t.txt", "out": "b.txt"},
             reads_bundle=True, requires=("maps/m/t.txt",), group=group),
        Step("C", 7, derived_step, params={"from": "a.txt", "out": "c.txt"}, reads_bundle=True, requires=("a.txt",)),
        Step("D", 7, source_step, params={"input": "chr/d.src", "out": "d.txt"}),
    ]


def recipe(tmp: Path, steps: list[Step], *, game: Path | None = None, resume: bool = True, jobs: int = 2,
           code: str = "code", work: Path | None = None) -> Recipe:
    game = game or tmp / "game"
    info = asset_pipeline.game_fingerprint(game)
    return Recipe(steps, work or tmp / "work", game, info, code, Path(sys.executable), {}, tmp / "tex3ds", jobs,
                  Logger(tmp / "log.txt"), resume)


def run(tmp: Path, steps: list[Step], **kw) -> tuple[Recipe, dict[str, int], dict[str, str]]:  # noqa: ANN003
    CALLS.clear()
    r = recipe(tmp, steps, **kw)
    dataset = r.run()
    files = {p.relative_to(dataset).as_posix(): p.read_text(encoding="utf-8")
             for p in sorted(dataset.rglob("*")) if p.is_file()}
    return r, dict(CALLS), files


ALL = ["T", "A", "B", "C", "D"]


# ------------------------------------------------------------------------------------ scenarios
def test_clean_build_runs_each_step_once_in_dependency_order(tmp_path: Path) -> None:
    _game(tmp_path / "game")
    r, calls, files = run(tmp_path, graph(), resume=False)
    assert calls == dict.fromkeys(ALL, 1)
    assert files == {"maps/m/t.txt": "T(T source)", "a.txt": "A[1](T(T source))", "b.txt": "B[1](T(T source))",
                     "c.txt": "C[1](A[1](T(T source)))", "d.txt": "D(D source)"}
    assert r.blocked == {} and r.reused == []
    for index in range(5):
        stamp = json.loads((r.step_dir(index) / "complete.json").read_text(encoding="utf-8"))
        assert stamp["key"] == r.keys[index]
        assert set(stamp["outputs"]) == {p.relative_to(r.step_dir(index) / "overlay").as_posix()
                                         for p in (r.step_dir(index) / "overlay").rglob("*") if p.is_file()}


def test_unchanged_rerun_makes_no_converter_calls(tmp_path: Path) -> None:
    _game(tmp_path / "game")
    _, _, first = run(tmp_path, graph(), resume=False)
    r, calls, files = run(tmp_path, graph())
    assert calls == {} and r.reused == ALL and files == first


def test_without_resume_every_step_runs_again(tmp_path: Path) -> None:
    _game(tmp_path / "game")
    run(tmp_path, graph(), resume=False)
    r, calls, _ = run(tmp_path, graph(), resume=False)
    assert calls == dict.fromkeys(ALL, 1) and r.reused == []


def test_input_change_reruns_every_step(tmp_path: Path) -> None:
    """The game folder has one fingerprint in every key: changing T's input re-runs D as well
    (the M1 goal 'D from cache' needs per-step input keys, which the recipe does not have)."""
    _game(tmp_path / "game")
    run(tmp_path, graph(), resume=False)
    _write(tmp_path / "game" / "map" / "t.src", "T source, version 2")
    r, calls, files = run(tmp_path, graph())
    assert calls == dict.fromkeys(ALL, 1) and r.reused == []
    assert files["c.txt"] == "C[1](A[1](T(T source, version 2)))"


@pytest.mark.xfail(strict=True, reason="M1 gap: the game fingerprint is (path, size) only, so a same-size "
                   "content change of an input is not detected and the stale result is reused")
def test_same_size_input_change_is_detected(tmp_path: Path) -> None:
    _game(tmp_path / "game")
    run(tmp_path, graph(), resume=False)
    _write(tmp_path / "game" / "map" / "t.src", "T SOURCE")  # same length as "T source"
    _, calls, files = run(tmp_path, graph())
    assert calls.get("T") == 1 and files["maps/m/t.txt"] == "T(T SOURCE)"


def test_step_change_reruns_that_step_and_the_later_ones_only(tmp_path: Path) -> None:
    """A step's parameters (profile, port digest) are in its key and chained into every later key."""
    _game(tmp_path / "game")
    run(tmp_path, graph(), resume=False)
    r, calls, files = run(tmp_path, graph(a_profile=2))
    assert r.reused == ["T"]
    assert calls == dict.fromkeys(["A", "B", "C", "D"], 1)
    assert files["a.txt"] == "A[2](T(T source))" and files["c.txt"] == "C[1](A[2](T(T source)))"


def test_converter_code_change_reruns_everything(tmp_path: Path) -> None:
    _game(tmp_path / "game")
    run(tmp_path, graph(), resume=False)
    r, calls, _ = run(tmp_path, graph(), code="code v2")
    assert calls == dict.fromkeys(ALL, 1) and r.reused == []


def test_deleted_input_blocks_its_consumers_and_old_outputs_do_not_mask_it(tmp_path: Path) -> None:
    _game(tmp_path / "game")
    run(tmp_path, graph(), resume=False)
    (tmp_path / "game" / "map" / "t.src").unlink()
    r, calls, files = run(tmp_path, graph())
    assert r.blocked == {"T": ["input map/t.src is missing from the game folder"],
                         "A": ["maps/m/t.txt"], "B": ["maps/m/t.txt"], "C": ["a.txt"]}
    assert calls == {"T": 1, "D": 1}
    assert files == {"d.txt": "D(D source)"}  # nothing of T, A, B, C survives from the earlier run
    for index in range(4):
        assert not r.step_dir(index).exists()


def test_cycle_names_both_steps_and_the_rest_completes(tmp_path: Path) -> None:
    """Steps are totally ordered, so X <-> Y cannot be scheduled: the first of them lacks the other's
    output, the second lacks the first's. Both are BLOCKED with the missing path; the rest runs."""
    _game(tmp_path / "game")
    steps = graph()
    steps[4:4] = [Step("X", 7, derived_step, params={"from": "y.txt", "out": "x.txt"}, reads_bundle=True,
                       requires=("y.txt",)),
                  Step("Y", 7, derived_step, params={"from": "x.txt", "out": "y.txt"}, reads_bundle=True,
                       requires=("x.txt",))]
    r, calls, files = run(tmp_path, steps, resume=False)
    assert r.blocked == {"X": ["y.txt"], "Y": ["x.txt"]}
    assert calls == dict.fromkeys(ALL, 1)
    assert set(files) == {"maps/m/t.txt", "a.txt", "b.txt", "c.txt", "d.txt"}


def test_corrupted_output_is_detected_and_rebuilt(tmp_path: Path) -> None:
    _game(tmp_path / "game")
    first, _, expected = run(tmp_path, graph(), resume=False)
    overlay = first.step_dir(0) / "overlay" / "maps/m/t.txt"
    overlay.write_text("T(T sourcX)", encoding="utf-8")  # same size, different bytes
    r, calls, files = run(tmp_path, graph())
    assert calls == {"T": 1}
    assert r.reused == ["A", "B", "C", "D"]
    assert files == expected
    assert overlay.read_text(encoding="utf-8") == "T(T source)"


@pytest.mark.parametrize("damage", ["missing", "extra"])
def test_missing_or_extra_output_file_is_not_reused(tmp_path: Path, damage: str) -> None:
    _game(tmp_path / "game")
    first, _, expected = run(tmp_path, graph(), resume=False)
    overlay = first.step_dir(4) / "overlay"
    if damage == "missing":
        (overlay / "d.txt").unlink()
    else:
        _write(overlay / "stray.txt", "left over")
    r, calls, files = run(tmp_path, graph())
    assert calls == {"D": 1} and files == expected


def test_stamp_without_output_digests_is_not_reused(tmp_path: Path) -> None:
    """complete.json written before output digests existed proves nothing about the files: re-run."""
    _game(tmp_path / "game")
    first, _, expected = run(tmp_path, graph(), resume=False)
    stamp = first.step_dir(1) / "complete.json"
    legacy = json.loads(stamp.read_text(encoding="utf-8"))
    del legacy["outputs"]
    stamp.write_text(json.dumps(legacy), encoding="utf-8")
    r, calls, files = run(tmp_path, graph())
    assert calls == {"A": 1} and files == expected


def test_rerun_step_refreshes_the_assembled_dataset(tmp_path: Path) -> None:
    """A step that runs again with an unchanged key (no --resume, or after a corrupted output) must
    reach <work>/dataset even when no later step reads the bundle."""
    _game(tmp_path / "game")
    steps = [Step("T", 5, source_step, params={"input": "map/t.src", "out": "t.txt"})]
    run(tmp_path, steps, resume=False)
    dataset_file = tmp_path / "work" / "dataset" / "t.txt"
    dataset_file.write_text("stale", encoding="utf-8")
    _, calls, files = run(tmp_path, steps, resume=False)
    assert calls == {"T": 1} and files == {"t.txt": "T(T source)"}


def test_step_that_produces_nothing_fails_the_build(tmp_path: Path) -> None:
    _game(tmp_path / "game")
    with pytest.raises(BuildError, match="produced no files"):
        run(tmp_path, [Step("E", 5, empty_step)], resume=False)
    assert not (tmp_path / "work" / "steps" / "01-E" / "complete.json").exists()


def test_converter_error_keeps_finished_siblings_and_resume_reuses_them(tmp_path: Path) -> None:
    """A converter error stops the recipe (no later step runs); the other steps of its parallel
    group finish and are stamped, and the failed step is not."""
    _game(tmp_path / "game")
    steps = graph(group="g")
    steps.insert(2, Step("F", 6, failing_step, group="g"))
    with pytest.raises(BuildError, match="F: converter exited"):
        run(tmp_path, steps, resume=False)
    assert CALLS["A"] == CALLS["B"] == CALLS["F"] == 1 and "C" not in CALLS and "D" not in CALLS
    work = tmp_path / "work" / "steps"
    assert (work / "02-A" / "complete.json").is_file() and (work / "04-B" / "complete.json").is_file()
    assert not (work / "03-F" / "complete.json").exists()
    steps[2] = Step("F", 6, source_step, params={"input": "chr/d.src", "out": "f.txt"}, group="g")
    r, calls, _ = run(tmp_path, steps)
    assert r.reused == ["T", "A"]  # B follows the changed F in recipe order, so its key changed
    assert calls == dict.fromkeys(["F", "B", "C", "D"], 1)


def _tree_digest(root: Path) -> dict[str, str]:
    return {p.relative_to(root).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in sorted(root.rglob("*")) if p.is_file()}


def test_one_and_many_jobs_give_identical_outputs(tmp_path: Path) -> None:
    _game(tmp_path / "game")
    serial, calls1, _ = run(tmp_path, graph(group="g"), resume=False, jobs=1, work=tmp_path / "w1")
    parallel, calls4, _ = run(tmp_path, graph(group="g"), resume=False, jobs=4, work=tmp_path / "w4")
    assert calls1 == calls4 == dict.fromkeys(ALL, 1)
    assert serial.keys == parallel.keys
    assert _tree_digest(tmp_path / "w1" / "dataset") == _tree_digest(tmp_path / "w4" / "dataset")
    for index in range(5):
        a = json.loads((serial.step_dir(index) / "complete.json").read_text(encoding="utf-8"))
        b = json.loads((parallel.step_dir(index) / "complete.json").read_text(encoding="utf-8"))
        assert a["key"] == b["key"] and a["outputs"] == b["outputs"]


# ------------------------------------------------------------------------------------ interruption
KILL_STEPS = """
import sys
sys.path[:0] = [{tools!r}, {tests!r}]
import test_recipe_acceptance as t
from build_system.asset_recipe import Step
steps = [Step("T", 5, t.source_step, params={{"input": "map/t.src", "out": "t.txt"}}),
         Step("K", 6, t.killed_step, params={{"out": "k.txt"}}),
         Step("D", 7, t.source_step, params={{"input": "chr/d.src", "out": "d.txt"}})]
t.recipe(__import__("pathlib").Path({tmp!r}), steps, resume=True).run()
"""


def _kill_steps() -> list[Step]:
    return [Step("T", 5, source_step, params={"input": "map/t.src", "out": "t.txt"}),
            Step("K", 6, killed_step, params={"out": "k.txt"}),
            Step("D", 7, source_step, params={"input": "chr/d.src", "out": "d.txt"})]


@pytest.mark.skipif(os.name == "nt", reason="SIGKILL is POSIX")
def test_sigkill_then_resume_keeps_finished_steps_and_drops_partial_output(tmp_path: Path) -> None:
    _game(tmp_path / "game")
    script = KILL_STEPS.format(tools=str(ROOT / "tools"), tests=str(HERE), tmp=str(tmp_path))
    env = {k: v for k, v in os.environ.items() if k != "PYTHONPATH"}
    env["RECIPE_TEST_KILL"] = "1"
    killed = subprocess.run([sys.executable, "-c", script], env=env, capture_output=True, timeout=120)
    assert killed.returncode == -signal.SIGKILL
    steps_dir = tmp_path / "work" / "steps"
    assert (steps_dir / "01-T" / "complete.json").is_file()
    assert (steps_dir / "02-K" / "overlay" / "k.txt").read_text(encoding="utf-8") == "partial"
    assert not (steps_dir / "02-K" / "complete.json").exists()
    r, calls, files = run(tmp_path, _kill_steps())
    assert r.reused == ["T"] and calls == {"K": 1, "D": 1}
    assert files == {"t.txt": "T(T source)", "k.txt": "K(complete)", "d.txt": "D(D source)"}


# ------------------------------------------------------------------------------------ command line
def test_empty_game_folder_fails_the_build_with_a_report(tmp_path: Path) -> None:
    empty = tmp_path / "empty"
    empty.mkdir()
    work = tmp_path / "work"
    code = cli.main([str(empty), "--assets-only", "--work-dir", str(work), "--output", str(tmp_path / "out"),
                     "--venv", str(tmp_path / "venv")])
    assert code == 1
    report = json.loads((work / "build-report.json").read_text(encoding="utf-8"))
    assert report["status"] == "failed" and report["stage"] == 1
    assert not (tmp_path / "out").exists()
