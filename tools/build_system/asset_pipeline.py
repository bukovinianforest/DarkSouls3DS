"""Asset conversion from a local Dark Souls Remastered installation (stages 5-8).

This module owns the game-directory checks and fingerprints and runs the recipe
(recipe_steps.production_steps) with the engine in asset_recipe.py.
"""
from __future__ import annotations

import hashlib
import json
from pathlib import Path

from . import manifest, validation
from .platform_utils import BuildError, Logger, remove_tree, run, sha256_file

ROOT = Path(__file__).resolve().parents[2]
CONTRACT = Path(__file__).resolve().parent / "asset_contract.json"

PROFILE_NAME = "old3ds-production-r4"
PRODUCTION_EXE_SHA256 = "7316a495985cf987d04843a629cd251f607ffa72b03ece25511dc69bc53dc71a"
REQUIRED_GAME_PATHS = (
    "DarkSoulsRemastered.exe",
    "map/MapStudio/m18_01_00_00.msb",
    "map/MapStudio/m10_01_00_00.msb",
    "map/MapStudio/m10_02_00_00.msb",
    "map/m18_01_00_00",
    "map/m10_01_00_00",
    "map/m10_02_00_00",
    "chr",
    "obj",
    "parts",
    "param/GameParam/GameParam.parambnd.dcx",
    "paramdef/paramdef.paramdefbnd.dcx",
    "script",
    "event",
    "remo",
    "sound",
    "menu",
    "font",
    "facegen/FaceGen.fgbnd",
    "msg/ENGLISH",
)
FINGERPRINT_DIRS = ("map", "chr", "obj", "parts", "param", "paramdef", "script", "event", "remo", "sound",
                    "menu", "font", "facegen", "msg/ENGLISH", "sfx", "mtd", "other")


def check_game_dir(game_dir: Path) -> list[str]:
    problems = []
    if not game_dir.is_dir():
        return [f"{game_dir} is not a folder"]
    if not (game_dir / "DarkSoulsRemastered.exe").is_file():
        if (game_dir / "DATA" / "DarkSoulsRemastered.exe").is_file():
            return [f"choose the DATA subfolder: {game_dir / 'DATA'}"]
        if (game_dir / "DATA" / "DARKSOULS.exe").is_file() or (game_dir / "DARKSOULS.exe").is_file():
            return ["this is Prepare to Die Edition; only Dark Souls Remastered is supported"]
        return ["DarkSoulsRemastered.exe is not in this folder (choose the folder that contains it)"]
    for rel in REQUIRED_GAME_PATHS[1:]:
        if not (game_dir / rel).exists():
            problems.append(f"missing {rel}")
    if problems and not (game_dir / "map").is_dir():
        problems.insert(0, "the game files are packed (no map/ folder); unpacked game data is required")
    return problems


def game_fingerprint(game_dir: Path, log: Logger | None = None) -> dict:
    """Identity of the inputs: SHA-256 of the executable and (path, size) of every read folder."""
    exe_sha = sha256_file(game_dir / "DarkSoulsRemastered.exe")
    listing = hashlib.sha256()
    count = 0
    total = 0
    for rel in FINGERPRINT_DIRS:
        base = game_dir / rel
        if not base.exists():
            continue
        for path in sorted(p for p in base.rglob("*") if p.is_file()):
            size = path.stat().st_size
            listing.update(f"{path.relative_to(game_dir).as_posix()}\0{size}\n".encode())
            count += 1
            total += size
    return {"exe_sha256": exe_sha, "matches_production": exe_sha == PRODUCTION_EXE_SHA256,
            "listing_sha256": listing.hexdigest(), "files": count, "bytes": total}


def build_assets(ctx) -> Path:  # noqa: ANN001 - cli.Context
    """Run every recipe step (stages 5-8) and return the assembled bundle (<work>/assets/dataset)."""
    from .asset_recipe import CODE_DIRS, Recipe, headers_report
    from .recipe_steps import describe, production_steps

    assert ctx.chain is not None and ctx.python is not None and ctx.game_dir is not None
    steps = production_steps(ctx.args.maps)
    code = manifest.source_tree_digest(ROOT, CODE_DIRS)
    recipe = Recipe(steps, ctx.work / "assets", ctx.game_dir, ctx.game_info, code, ctx.python, ctx.env,
                    ctx.chain.tex3ds, ctx.jobs, ctx.log, ctx.args.resume, stage_cb=ctx.stage)
    dataset = recipe.run()
    headers = headers_report(recipe.headers)
    ctx.results["asset_recipe"] = {"steps": describe(steps), "converter_digest": code,
                                   "seconds": {k: round(v, 1) for k, v in recipe.timings.items()},
                                   "reused": recipe.reused, "blocked": recipe.blocked,
                                   "superseded": recipe.superseded,
                                   "generated_tables": headers}
    if recipe.blocked:
        ctx.log.warn(f"{len(recipe.blocked)} recipe steps were BLOCKED (inputs no earlier step produced): "
                     + ", ".join(recipe.blocked))
    if headers["different"]:
        ctx.log.warn("regenerated source tables differ from the tracked ones: " + ", ".join(headers["different"]))
    ctx.log.info(f"  bundle: {sum(1 for p in dataset.rglob('*') if p.is_file())} files"
                 f" ({len(recipe.reused)} of {len(recipe.steps)} steps reused)")
    return dataset


def synthetic_bundle(ctx) -> Path:  # noqa: ANN001 - cli.Context
    """CI only: the synthetic fixture map in the bundle layout. Not game data, not playable."""
    root = ctx.work / "synthetic" / "assets"
    if root.parent.exists():
        remove_tree(root.parent)
    fixture = root / "maps" / "fixture"
    run([ctx.python, "-m", "build_system.synthetic", root, ctx.chain.tex3ds], ctx.log, env=ctx.env,
        what="synthetic fixture conversion")
    if not (fixture / "scene.dsm").is_file():
        raise BuildError("synthetic fixture conversion wrote no scene.dsm")
    ctx.log.info(f"  synthetic bundle: {sum(1 for p in root.rglob('*') if p.is_file())} files (fixture map only)")
    return root


def validate_bundle(ctx, asset_root: Path, asset_manifest: Path) -> dict:  # noqa: ANN001 - cli.Context
    """Format/cross-reference checks with the converter's readers, then the production contract."""
    report_path = ctx.work / "bundle" / "asset-checks.json"
    report_path.parent.mkdir(parents=True, exist_ok=True)
    run([ctx.python, "-m", "build_system.asset_checks", asset_root, report_path, "--jobs", str(ctx.jobs)],
        ctx.log, env=ctx.env, what="asset validation")
    checks = json.loads(report_path.read_text(encoding="utf-8"))
    result = {"format_checks": {k: checks[k] for k in ("maps", "models", "banks", "magic_checked", "error_count")},
              "warnings": checks.get("warnings", {})}
    ctx.log.info(f"  formats: {checks['models']} models, {checks['banks']} sound banks, {len(checks['maps'])} maps, "
                 f"{checks['magic_checked']} other containers: {checks['error_count']} errors")
    for path, warnings in checks.get("warnings", {}).items():
        ctx.log.info(f"  note: {path}: {warnings[0]}")
    if ctx.args.reference_manifest:
        reference = json.loads(Path(ctx.args.reference_manifest).read_text(encoding="utf-8"))
        ours = json.loads(asset_manifest.read_text(encoding="utf-8"))
        comparison = manifest.compare(ours["files"], reference["files"])
        (ctx.work / "bundle" / "reference-comparison.json").write_text(
            json.dumps({"reference": reference.get("dataset"), "ours": ours["dataset"], **comparison}, indent=1) + "\n",
            encoding="utf-8", newline="\n")
        result["reference_comparison"] = {"reference": reference.get("dataset"), "ours": ours["dataset"],
                                          "identical": comparison["identical"],
                                          "different": len(comparison["different"]),
                                          "missing": len(comparison["missing"]), "extra": len(comparison["extra"]),
                                          "examples": {k: comparison[k][:20] for k in ("different", "missing", "extra")}}
        ctx.log.info(f"  vs reference {reference.get('dataset')}: {comparison['identical']} identical, "
                     f"{len(comparison['different'])} different, {len(comparison['missing'])} missing, "
                     f"{len(comparison['extra'])} extra")
    if not ctx.args.ci_synthetic:
        contract = json.loads(CONTRACT.read_text(encoding="utf-8"))
        result["contract"] = validation.check_contract(asset_root, contract)
        ctx.results["asset_validation"] = result  # kept in the failure report as well
        report = ctx.work / "bundle" / "asset-validation.json"
        report.write_text(json.dumps(result, indent=1) + "\n", encoding="utf-8", newline="\n")
        if result["contract"]["status"] != "PASS":
            raise BuildError(f"the asset bundle is incomplete: {result['contract']['missing_count']} of "
                             f"{result['contract']['required']} required files are missing "
                             f"(first: {', '.join(result['contract']['missing'][:5])}).\n"
                             f"       Details: {report}")
        ctx.log.info(f"  production contract: {result['contract']['required']} required files present, "
                     f"maps {', '.join(result['contract']['maps'])}")
        # The runtime compiles these tables in (merchant_camera_source.h holds the CRC of each camera
        # file, for example): a bundle that regenerates them differently is refused at load time.
        different = ctx.results.get("asset_recipe", {}).get("generated_tables", {}).get("different", [])
        if different:
            raise BuildError("the asset bundle does not match the tables compiled into the runtime: regenerated "
                             f"{', '.join(different)} differ from the copies under src/")
    return result
