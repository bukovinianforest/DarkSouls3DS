"""Asset recipe: an ordered list of converter steps that turns a game folder into the SD bundle.

Each step writes its own overlay (files in the bundle layout: maps/<map>/..., ui/..., ai/...) into
`<work>/steps/<nn>-<name>/overlay`. The bundle is the overlays applied in order, later steps
replacing files of earlier ones. A step that reads the bundle so far (`reads_bundle`) gets a
read-only view of it in `<work>/dataset`.

Cache and --resume: a finished step leaves `complete.json` with its key, a SHA-256 over the step's
definition, the converter sources, the game folder fingerprint and the key of the previous step,
and the SHA-256 of every overlay file. With --resume a step whose key is unchanged and whose overlay
still holds exactly those files is not run again; any change invalidates that step and every later
one. Without --resume every step runs.
"""
from __future__ import annotations

import hashlib
import inspect
import json
import os
import shutil
import threading
import time
from collections.abc import Callable
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from pathlib import Path

from .platform_utils import BuildError, remove_tree, run, sha256_file

ROOT = Path(__file__).resolve().parents[2]
CONVERTER = ROOT / "tools" / "asset_converter"
RECIPE_VERSION = 1
ASSEMBLY_STAGE = 8
# Converter code that shapes every step's output. A step's own definition (its function source and
# params) is part of its key separately, so editing one step does not invalidate the others.
CODE_DIRS = ["tools/asset_converter", "data/gameplay", "tools/export_crow_transfer.py"]


class StepBlocked(Exception):
    """Raised by a step whose input is not in the state its converter expects; reported like `requires`."""


@dataclass
class Step:
    name: str
    stage: int                                   # 5..8, the orchestrator stage it reports under
    run: Callable[["StepContext"], None]
    params: dict = field(default_factory=dict)  # everything besides code and game that shapes the output
    reads_bundle: bool = False
    group: str = ""                              # consecutive steps of one group run in parallel
    weight: int = 1                              # parallel jobs the step uses itself
    description: str = ""
    requires: tuple[str, ...] = ()               # bundle paths an earlier step must have produced
    superseded_by: str = ""                      # a later step makes this one's output; not run, kept for step_check


@dataclass
class StepContext:
    step: Step
    game: Path
    python: Path
    env: dict
    tex3ds: Path
    jobs: int
    root: Path            # step directory: scratch space, logs
    overlay: Path         # write bundle files here (bundle layout)
    dataset: Path         # bundle so far (read only; only valid with reads_bundle)
    headers: Path         # generated C++ tables, compared with the tracked ones afterwards
    log: object

    def __post_init__(self) -> None:
        self.headers.mkdir(parents=True, exist_ok=True)

    def module(self, module: str, *args: object, what: str | None = None, cwd: Path | None = None) -> str:
        return run([self.python, "-m", module, *args], self.log, cwd=cwd or CONVERTER, env=self.env,
                   what=what or f"{self.step.name}: {module}")

    def script(self, script: Path, *args: object, what: str | None = None) -> str:
        return run([self.python, script, *args], self.log, cwd=CONVERTER, env=self.env,
                   what=what or f"{self.step.name}: {script.name}")

    def scratch(self, name: str) -> Path:
        path = self.root / name
        path.mkdir(parents=True, exist_ok=True)
        return path

    def map_overlay(self, map_id: str) -> Path:
        path = self.overlay / "maps" / map_id
        path.mkdir(parents=True, exist_ok=True)
        return path

    def map_dataset(self, map_id: str) -> Path:
        return self.dataset / "maps" / map_id

    def take(self, source: Path, rel: str) -> None:
        """Copy one produced file into the overlay at bundle path `rel`."""
        if not source.is_file() or source.stat().st_size == 0:
            raise BuildError(f"{self.step.name}: expected output {source.name} is missing or empty")
        dest = self.overlay / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, dest)

    def take_tree(self, source: Path, rel: str = "", skip: Callable[[Path], bool] | None = None) -> int:
        if not source.is_dir():
            raise BuildError(f"{self.step.name}: expected output folder {source} is missing")
        count = 0
        for path in sorted(p for p in source.rglob("*") if p.is_file()):
            sub = path.relative_to(source)
            if skip and skip(sub):
                continue
            dest = self.overlay / rel / sub
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, dest)
            count += 1
        return count

    def copy_of(self, rel: str) -> Path:
        """A private, writable copy of a dataset folder (for converters that edit a map in place)."""
        source = self.dataset / rel
        if not source.is_dir():
            raise BuildError(f"{self.step.name}: {rel} is not in the bundle yet (recipe order)")
        target = self.root / "inplace" / rel
        if target.exists():
            remove_tree(target)
        shutil.copytree(source, target)
        return target

    def take_changed(self, tree: Path, rel: str = "") -> int:
        """Overlay the files of `tree` (a new version of dataset/<rel>) that differ from the dataset."""
        base = self.dataset / rel if rel else self.dataset
        count = 0
        for path in sorted(p for p in tree.rglob("*") if p.is_file()):
            sub = path.relative_to(tree)
            old = base / sub
            if old.is_file() and old.stat().st_size == path.stat().st_size and same_file(old, path):
                continue
            dest = self.overlay / rel / sub
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, dest)
            count += 1
        removed = sorted((Path(rel) / p.relative_to(base)).as_posix() for p in base.rglob("*")
                         if p.is_file() and not (tree / p.relative_to(base)).is_file()) if base.is_dir() else []
        if removed:
            previous = json.loads((self.root / "removed.json").read_text(encoding="utf-8")) \
                if (self.root / "removed.json").is_file() else []
            (self.root / "removed.json").write_text(json.dumps(sorted(set(previous) | set(removed)), indent=1) + "\n",
                                                   encoding="utf-8")
        return count


def same_file(a: Path, b: Path) -> bool:
    with open(a, "rb") as fa, open(b, "rb") as fb:
        while True:
            x, y = fa.read(1 << 20), fb.read(1 << 20)
            if x != y:
                return False
            if not x:
                return True


def _source(function: Callable) -> str:
    try:
        return inspect.getsource(function)
    except (OSError, TypeError):
        return getattr(function, "__qualname__", repr(function))


def _digest(obj: object) -> str:
    return hashlib.sha256(json.dumps(obj, sort_keys=True, default=str).encode()).hexdigest()


class Recipe:
    def __init__(self, steps: list[Step], work: Path, game: Path, game_info: dict, code_digest: str,
                 python: Path, env: dict, tex3ds: Path, jobs: int, log, resume: bool,
                 stage_cb: Callable[[int], None] | None = None):
        names = [s.name for s in steps]
        if len(set(names)) != len(names):
            raise BuildError("recipe step names must be unique")
        self.superseded = {s.name: s.superseded_by for s in steps if s.superseded_by}
        if any(target not in names for target in self.superseded.values()):
            raise BuildError("a superseded step names a step that is not in the recipe")
        steps = [s for s in steps if not s.superseded_by]
        self.steps, self.work, self.game, self.log = steps, work, game, log
        self.python, self.env, self.tex3ds, self.jobs, self.resume = python, env, tex3ds, jobs, resume
        self.stage_cb = stage_cb
        self.dataset = work / "dataset"
        self.headers = work / "headers"
        base = {"recipe": RECIPE_VERSION, "code": code_digest, "game": game_info.get("listing_sha256"),
                "exe": game_info.get("exe_sha256")}
        self.keys: list[str] = []
        previous = _digest(base)
        for step in steps:
            previous = _digest({"previous": previous, "name": step.name, "params": step.params,
                                "reads_bundle": step.reads_bundle, "code": _source(step.run)})
            self.keys.append(previous)
        self.timings: dict[str, float] = {}
        self.reused: list[str] = []
        self.blocked: dict[str, list[str]] = {}
        self._dataset_stale = False  # a step ran again whose earlier overlay the dataset already holds

    def step_dir(self, index: int) -> Path:
        return self.work / "steps" / f"{index + 1:02d}-{self.steps[index].name}"

    def _outputs(self, index: int) -> dict[str, str]:
        """SHA-256 of every file the step left: its overlay files and its removed.json."""
        root = self.step_dir(index)
        files = {p.relative_to(root / "overlay").as_posix(): sha256_file(p)
                 for p in sorted((root / "overlay").rglob("*")) if p.is_file()} if (root / "overlay").is_dir() else {}
        if (root / "removed.json").is_file():
            files["../removed.json"] = sha256_file(root / "removed.json")
        return files

    def _complete(self, index: int) -> bool:
        """The stamp matches the key and the outputs are byte for byte the ones it recorded."""
        stamp = self.step_dir(index) / "complete.json"
        if not stamp.is_file():
            return False
        try:
            record = json.loads(stamp.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return False
        if record.get("key") != self.keys[index]:
            return False
        if record.get("outputs") != self._outputs(index):
            self.log.warn(f"[{index + 1}/{len(self.steps)}] {self.steps[index].name}: "
                          + ("its stamp predates output digests" if "outputs" not in record
                             else "its outputs differ from the ones recorded") + "; running it again")
            return False
        return True

    def _context(self, index: int) -> StepContext:
        root = self.step_dir(index)
        return StepContext(self.steps[index], self.game, self.python, self.env, self.tex3ds,
                           max(1, self.steps[index].weight), root, root / "overlay", self.dataset, self.headers,
                           self.log)

    def _run_step(self, index: int) -> None:
        step = self.steps[index]
        root = self.step_dir(index)
        missing = [rel for rel in step.requires if not (self.dataset / rel).exists()]
        if missing:
            # An earlier producer is not part of the recipe yet: record it and keep going, so one run
            # shows every gap. The bundle contract check fails the build afterwards.
            self.blocked[step.name] = missing
            self._invalidate_dataset(index)
            if root.exists():
                remove_tree(root)
            self.log.warn(f"[{index + 1}/{len(self.steps)}] {step.name}: BLOCKED, the bundle lacks "
                          f"{', '.join(missing[:3])}")
            return
        if self.resume and self._complete(index):
            self.reused.append(step.name)
            self.log.info(f"  [{index + 1}/{len(self.steps)}] {step.name}: reused (inputs unchanged)")
            return
        self._invalidate_dataset(index)
        if root.exists():
            remove_tree(root)
        (root / "overlay").mkdir(parents=True)
        self.log.info(f"  [{index + 1}/{len(self.steps)}] {step.name}: {step.description or 'running'}")
        started = time.monotonic()
        try:
            step.run(self._context(index))
        except StepBlocked as blocked:
            self.blocked[step.name] = [str(blocked)]
            remove_tree(root)
            self.log.warn(f"[{index + 1}/{len(self.steps)}] {step.name}: BLOCKED, {blocked}")
            return
        files = sorted(p.relative_to(root / "overlay").as_posix() for p in (root / "overlay").rglob("*") if p.is_file())
        removed = json.loads((root / "removed.json").read_text(encoding="utf-8")) if (root / "removed.json").is_file() else []
        if not files and not removed:
            raise BuildError(f"{step.name}: produced no files")
        self.timings[step.name] = time.monotonic() - started
        # Written last and renamed into place: a step killed before this point has no stamp.
        stamp = root / "complete.json"
        stamp.with_suffix(".tmp").write_text(json.dumps({"key": self.keys[index], "files": len(files),
                                                         "removed": len(removed),
                                                         "seconds": round(self.timings[step.name], 1),
                                                         "outputs": self._outputs(index)}, indent=1)
                                             + "\n", encoding="utf-8")
        os.replace(stamp.with_suffix(".tmp"), stamp)
        self.log.info(f"      {len(files)} files{f', {len(removed)} removed' if removed else ''} "
                      f"in {self.timings[step.name]:.0f} s")

    # ---------------------------------------------------------------- dataset = overlays applied in order
    def _invalidate_dataset(self, index: int) -> None:
        """Step `index` is about to make a new overlay (or none): a dataset that holds its old one is stale."""
        if index < len(self._state()):
            self._dataset_stale = True

    def _state(self) -> list[str]:
        state = self.dataset.with_name("dataset.state.json")
        try:
            return json.loads(state.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return []

    def _apply(self, index: int) -> None:
        root = self.step_dir(index)
        if not (root / "overlay").is_dir():
            return  # blocked step: nothing to apply
        for path in sorted(p for p in (root / "overlay").rglob("*") if p.is_file()):
            dest = self.dataset / path.relative_to(root / "overlay")
            dest.parent.mkdir(parents=True, exist_ok=True)
            if dest.exists():
                dest.unlink()
            shutil.copyfile(path, dest)
        removed = root / "removed.json"
        if removed.is_file():
            for rel in json.loads(removed.read_text(encoding="utf-8")):
                target = self.dataset / rel
                if target.is_file():
                    target.unlink()
                    # Nor an empty folder: the game takes a map's empty chars/c0000 for the map's own player.
                    while (target := target.parent) != self.dataset and not any(target.iterdir()):
                        target.rmdir()

    def _bring_dataset_to(self, count: int) -> None:
        """Make <work>/dataset equal to the first `count` overlays."""
        applied = self._state()
        want = self.keys[:count]
        if applied != want[:len(applied)] or self._dataset_stale:
            if self.dataset.exists():
                remove_tree(self.dataset)
            applied = []
            self._dataset_stale = False
            self.dataset.with_name("dataset.state.json").write_text("[]\n", encoding="utf-8")
        self.dataset.mkdir(parents=True, exist_ok=True)
        for index in range(len(applied), count):
            self._apply(index)
            applied.append(self.keys[index])
            self.dataset.with_name("dataset.state.json").write_text(json.dumps(applied) + "\n", encoding="utf-8")

    # ---------------------------------------------------------------- driver
    def run(self) -> Path:
        index = 0
        stage = 0
        while index < len(self.steps):
            step = self.steps[index]
            if step.stage != stage and self.stage_cb:
                for number in range(stage + 1 if stage else step.stage, step.stage + 1):
                    self.stage_cb(number)
                stage = step.stage
            batch = [index]
            if step.group:
                while (batch[-1] + 1 < len(self.steps) and self.steps[batch[-1] + 1].group == step.group
                       and self.steps[batch[-1] + 1].stage == step.stage):
                    batch.append(batch[-1] + 1)
            if any(self.steps[i].reads_bundle or self.steps[i].requires for i in batch):
                self._bring_dataset_to(index)
            if len(batch) == 1:
                self._run_step(index)
            else:
                self._run_parallel(batch)
            index = batch[-1] + 1
        if self.stage_cb:
            for number in range(stage + 1, ASSEMBLY_STAGE + 1):
                self.stage_cb(number)
        self._bring_dataset_to(len(self.steps))
        return self.dataset

    def _run_parallel(self, batch: list[int]) -> None:
        budget = max(1, self.jobs)
        lock = threading.Lock()
        errors: list[BaseException] = []

        def one(i: int) -> None:
            try:
                self._run_step(i)
            except BaseException as exc:  # noqa: BLE001 - reported after the batch
                with lock:
                    errors.append(exc)

        workers = max(1, min(len(batch), budget // max(1, min(self.steps[i].weight for i in batch))))
        with ThreadPoolExecutor(max_workers=workers) as pool:
            list(pool.map(one, batch))
        if errors:
            raise errors[0]


def headers_report(headers: Path) -> dict:
    """Compare regenerated C++ tables with the tracked copies of the same name under src/."""
    tracked = {p.name: p for p in (ROOT / "src").rglob("*.h")}
    result = {"identical": [], "different": [], "untracked": []}
    for path in sorted(headers.glob("*.h")) if headers.is_dir() else []:
        other = tracked.get(path.name)
        if other is None:
            result["untracked"].append(path.name)
        elif other.read_bytes().replace(b"\r\n", b"\n") == path.read_bytes().replace(b"\r\n", b"\n"):
            result["identical"].append(path.name)
        else:
            result["different"].append(path.name)
    return result
