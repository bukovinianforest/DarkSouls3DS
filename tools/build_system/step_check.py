"""Developer check: does one recipe step reproduce a recorded bundle transition?

    python -m build_system.step_check <step> --game <DSR> --parent <bundle> --expect <child bundle> \
        --work <scratch> --tex3ds <tex3ds> [--jobs N]

Runs the step with `--parent` as the bundle so far and compares its overlay with the files that
changed between parent and child. Needs the converter environment (PYTHONPATH with
tools/asset_converter and tools). Exit 0 only if every changed file is reproduced byte for byte.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import sys
from pathlib import Path

from .asset_recipe import StepContext
from .platform_utils import Logger, remove_tree
from .recipe_steps import production_steps


def _files(root: Path) -> dict[str, Path]:
    return {p.relative_to(root).as_posix(): p for p in root.rglob("*") if p.is_file()}


def _sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("step")
    for name in ("game", "parent", "expect", "work", "tex3ds"):
        ap.add_argument("--" + name, type=Path, required=True)
    ap.add_argument("--jobs", type=int, default=4)
    ap.add_argument("--report", type=Path)
    a = ap.parse_args(argv)
    # Converters run with the converter folder as working directory: relative paths would move.
    for name in ("game", "parent", "expect", "work", "tex3ds"):
        setattr(a, name, getattr(a, name).resolve())
    steps = {s.name: s for s in production_steps()}
    step = steps[a.step]
    root = a.work / step.name
    if root.exists():
        remove_tree(root)
    (root / "overlay").mkdir(parents=True)
    log = Logger(root / "step.log", verbose=False)
    env = dict(os.environ)
    ctx = StepContext(step, a.game, Path(sys.executable), env, a.tex3ds, a.jobs, root, root / "overlay", a.parent,
                      root / "headers", log)
    step.run(ctx)
    parent, child, overlay = _files(a.parent), _files(a.expect), _files(root / "overlay")
    delta = sorted(p for p in child if p not in parent or _sha(child[p]) != _sha(parent[p]))
    removed = sorted(p for p in parent if p not in child)
    result = {"step": step.name, "delta": len(delta), "removed": removed,
              "identical": [], "different": [], "not_produced": [], "extra": []}
    for rel in delta:
        if rel not in overlay:
            result["not_produced"].append(rel)
        elif _sha(overlay[rel]) == _sha(child[rel]):
            result["identical"].append(rel)
        else:
            result["different"].append(rel)
    result["extra"] = sorted(rel for rel in overlay if rel not in delta)
    summary = {k: (len(v) if isinstance(v, list) else v) for k, v in result.items()}
    print(json.dumps(summary))
    for key in ("different", "not_produced", "extra"):
        for rel in result[key][:15]:
            print(f"  {key}: {rel}")
    if a.report:
        a.report.write_text(json.dumps(result, indent=1) + "\n", encoding="utf-8")
    return 0 if not (result["different"] or result["not_produced"]) else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
