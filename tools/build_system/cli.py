"""Command line and stage sequence of the DarkSouls3DS build.

Stages (the numbering is printed as progress):
  1 system dependencies          5 map conversion                9 runtime compilation
  2 devkitPro                    6 shared gameplay resources    10 CIA + 3DSX
  3 Python environment           7 characters/animation/UI/AI   11 validation
  4 Dark Souls Remastered dir    8 asset bundle + manifest      12 packaging (dist/)
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import os
import shutil
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path

from . import BUILD_SYSTEM_VERSION, asset_pipeline, dependencies, environment, manifest, packaging, runtime_builder
from . import toolchain as tc
from . import validation
from .platform_utils import (BuildError, IS_WINDOWS, Logger, default_jobs, host_description, remove_tree,
                             replace_directory, require_free_space, sha256_file)

ROOT = Path(__file__).resolve().parents[2]
STAGES = ["Checking system dependencies", "Checking devkitPro", "Preparing the Python environment",
          "Checking the Dark Souls Remastered directory", "Converting maps", "Generating shared gameplay resources",
          "Generating characters, animation, audio, UI and AI", "Assembling the asset bundle",
          "Compiling the runtime", "Building CIA and 3DSX", "Validating assets and runtime", "Packaging"]
OUTPUT_MARKER = "build-info.json"


def _maps(text: str) -> tuple[str, ...]:
    from .recipe_steps import DATA_MAPS, MAPS
    if text in ("all", "none"):
        return MAPS + (DATA_MAPS if text == "all" else ())
    wanted = [name.strip() for name in text.split(",") if name.strip()]
    found = {name: [m for m in MAPS + DATA_MAPS if m.startswith(name)] for name in wanted}
    unknown = [name for name, maps in found.items() if len(maps) != 1]
    if unknown:
        raise argparse.ArgumentTypeError(f"no such map: {', '.join(unknown)}")
    return tuple(dict.fromkeys(MAPS + tuple(maps[0] for maps in found.values())))


def parse_args(argv: list[str]) -> argparse.Namespace:
    ap = argparse.ArgumentParser(
        prog="build", description="Build DarkSouls3DS (CIA, 3DSX and the SD-card asset bundle) from your own "
        "copy of Dark Souls Remastered. Same command line on Windows (build.bat / build.ps1) and Linux (build.sh).",
        epilog="Examples:\n  ./build.sh ~/.steam/steam/steamapps/common/\"DARK SOULS REMASTERED\"\n"
               "  .\\build.bat \"D:\\SteamLibrary\\steamapps\\common\\DARK SOULS REMASTERED\"\n"
               "  ./build.sh --check-dependencies\n  ./build.sh --runtime-only",
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("game_dir", nargs="?", type=Path,
                    help="Dark Souls Remastered folder (the one containing DarkSoulsRemastered.exe); read only")
    ap.add_argument("--jobs", "-j", type=int, default=0, help="parallel jobs (default: by CPU count and memory)")
    ap.add_argument("--output", type=Path, default=ROOT / "dist", help="result directory (default: dist/)")
    ap.add_argument("--work-dir", type=Path, default=ROOT / "build" / "release",
                    help="intermediate files (default: build/release/)")
    ap.add_argument("--clean", action="store_true", help="delete intermediate files and caches first")
    ap.add_argument("--resume", action="store_true",
                    help="reuse completed steps of an interrupted or earlier build with identical inputs")
    ap.add_argument("--maps", type=_maps, default="all", metavar="LIST",
                    help="maps of the bundle besides the Asylum, Firelink and the Burg, comma-separated (m10_00,m15_01), "
                         "or all (default) or none; the way to a map that is left out is closed in the game")
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--assets-only", action="store_true", help="convert and package the asset bundle only")
    mode.add_argument("--runtime-only", action="store_true", help="build CIA and 3DSX only (no game data needed)")
    mode.add_argument("--check-dependencies", action="store_true", help="report missing tools and exit")
    mode.add_argument("--ci-synthetic", action="store_true", help=argparse.SUPPRESS)
    ap.add_argument("--devkitpro", type=Path, help="devkitPro folder (default: DEVKITPRO, /opt/devkitpro, C:\\devkitPro)")
    ap.add_argument("--makerom", type=Path, help="makerom executable (default: MAKEROM or PATH)")
    ap.add_argument("--banner", type=Path, help="optional HOME Menu banner (.bnr) to put into the CIA")
    ap.add_argument("--venv", type=Path, default=ROOT / "build" / "venv-py313",
                    help="converter Python environment (default: build/venv-py313/)")
    ap.add_argument("--reference-manifest", type=Path,
                    help="compare the asset bundle with another manifest (for example a private production build)")
    ap.add_argument("--no-zip", action="store_true", help="skip DarkSouls3DS-AssetBundle.zip (dist/sdmc only)")
    ap.add_argument("--verbose", "-v", action="store_true", help="show child process output on the console")
    ap.add_argument("--version", action="version", version=f"DarkSouls3DS build system {BUILD_SYSTEM_VERSION}")
    return ap.parse_args(argv)


@dataclass
class Context:
    args: argparse.Namespace
    log: Logger
    work: Path
    jobs: int
    chain: tc.Toolchain | None = None
    python: Path | None = None
    python_info: dict = field(default_factory=dict)
    env: dict = field(default_factory=dict)
    game_dir: Path | None = None
    game_info: dict = field(default_factory=dict)
    results: dict = field(default_factory=dict)
    stage_index: int = 0
    started: float = field(default_factory=time.monotonic)

    def stage(self, number: int) -> None:
        self.stage_index = number
        self.log.stage(number, len(STAGES), STAGES[number - 1])


def check_output_target(output: Path) -> None:
    """Never replace a directory the build did not create."""
    if output.exists() and any(output.iterdir()) and not (output / OUTPUT_MARKER).is_file():
        legacy = {p.name for p in output.iterdir()} <= {"DarkSouls3DS.3dsx", "DarkSouls3DS.elf", "DarkSouls3DS.smdh",
                                                         "DarkSouls3DS.cia", "DarkSouls3DS.cia.artwork.json"}
        if not legacy:
            raise BuildError(f"{output} exists and was not created by this build system; refusing to replace it.\n"
                             "       Choose another --output or empty that folder.")


def source_date_epoch() -> str:
    """Reproducible-builds convention: an exported SOURCE_DATE_EPOCH wins, else the commit time."""
    if os.environ.get("SOURCE_DATE_EPOCH", "").isdigit():
        return os.environ["SOURCE_DATE_EPOCH"]
    info = manifest.git_info(ROOT)
    return info.get("commit_time") or str(int(dt.datetime(2026, 1, 1, tzinfo=dt.timezone.utc).timestamp()))


def stage_dependencies(ctx: Context) -> None:
    ctx.stage(1)
    checks = dependencies.collect(ROOT, ctx.args.devkitpro, ctx.args.makerom, ctx.game_dir, ctx.args.venv)
    text, ok = dependencies.report(checks)
    ctx.log.info(text)
    ctx.results["dependencies"] = [c.__dict__ for c in checks]
    if not ok:
        raise BuildError("required dependencies are missing (see the list above and docs/TROUBLESHOOTING.md)")


def stage_devkitpro(ctx: Context) -> None:
    ctx.stage(2)
    ctx.chain = tc.detect(ROOT, ctx.args.devkitpro, ctx.args.makerom)
    ctx.log.info(f"  devkitPro: {ctx.chain.devkitpro}")
    ctx.log.info(f"  compiler:  {ctx.chain.gcc_version}")
    if ctx.chain.packages:
        diff = [f"{k} {ctx.chain.packages.get(k, '?')} (production {v})" for k, v in tc.PRODUCTION_PACKAGES.items()
                if ctx.chain.packages.get(k) != v]
        ctx.log.info("  SDK packages: " + ("identical to production r4" if not diff else "differ: " + ", ".join(diff)))
    if not ctx.chain.citro3d_pinned and not ctx.args.assets_only:
        raise BuildError(tc.install_hint_for_pin())
    if not ctx.chain.makerom and not ctx.args.assets_only:
        raise BuildError("makerom was not found. Download it from https://github.com/3DSGuy/Project_CTR/releases "
                         "and pass --makerom PATH (or put it on PATH).")


def stage_python(ctx: Context) -> None:
    ctx.stage(3)
    ctx.python, ctx.python_info = environment.ensure(ROOT, ctx.args.venv, ctx.log)
    assert ctx.chain is not None
    env = environment.converter_env(ROOT, ctx.chain.env())
    env["PYTHONPATH"] = os.pathsep.join([str(ROOT / "tools" / "asset_converter"), str(ROOT / "tools")])
    ctx.env = env


def stage_game_dir(ctx: Context) -> None:
    ctx.stage(4)
    if ctx.game_dir is None:
        raise BuildError("the Dark Souls Remastered folder is required, for example:\n"
                         "         " + ("build.bat \"D:\\SteamLibrary\\steamapps\\common\\DARK SOULS REMASTERED\""
                                        if IS_WINDOWS else "./build.sh \"$HOME/.steam/steam/steamapps/common/DARK SOULS REMASTERED\""))
    problems = asset_pipeline.check_game_dir(ctx.game_dir)
    if problems:
        raise BuildError("this is not a usable Dark Souls Remastered folder:\n" +
                         "\n".join("         " + p for p in problems))
    ctx.game_info = asset_pipeline.game_fingerprint(ctx.game_dir, ctx.log)
    ctx.log.info(f"  game: {ctx.game_dir}")
    ctx.log.info(f"  DarkSoulsRemastered.exe SHA-256 {ctx.game_info['exe_sha256'][:16]}... "
                 f"({'production version' if ctx.game_info['matches_production'] else 'NOT the version production was converted from'})")


def run_build(ctx: Context) -> int:
    args = ctx.args
    output = args.output.resolve()
    check_output_target(output)
    if args.clean and ctx.work.exists():
        ctx.log.info(f"--clean: removing {ctx.work}")
        remove_tree(ctx.work)
    ctx.work.mkdir(parents=True, exist_ok=True)

    stage_dependencies(ctx)
    if args.check_dependencies:
        return 0
    stage_devkitpro(ctx)
    stage_python(ctx)

    asset_root = None
    asset_manifest = None
    if not args.runtime_only:
        if args.ci_synthetic:
            ctx.stage(4)
            ctx.log.info("  CI synthetic mode: fixture data instead of a game directory (NOT a playable bundle)")
            for number in (5, 6, 7):
                ctx.stage(number)
                ctx.log.info("  skipped in CI synthetic mode")
            ctx.stage(8)
            asset_root = asset_pipeline.synthetic_bundle(ctx)
        else:
            stage_game_dir(ctx)
            require_free_space(ctx.work, 26 * 2**30, "asset conversion")
            asset_root = asset_pipeline.build_assets(ctx)  # stages 5-8
        asset_manifest = ctx.work / "bundle" / manifest.MANIFEST_NAME
        assert asset_root is not None
        manifest.write_manifest(asset_root, asset_manifest, {
            "source_revision": manifest.git_info(ROOT)["revision"],
            "conversion_profile": asset_pipeline.PROFILE_NAME,
            "runtime_compat_id": manifest.runtime_compat_id(ROOT),
            "synthetic": bool(args.ci_synthetic)})

    runtime = None
    if not args.assets_only:
        ctx.stage(9)
        assert ctx.chain is not None
        icon = None
        if ctx.game_dir and not args.ci_synthetic:
            icon = runtime_builder.extract_icon(ctx.python, ctx.game_dir, ctx.work / "runtime", ctx.env, ctx.log)
            ctx.log.info("  HOME icon: extracted from DarkSoulsRemastered.exe" if icon else "  HOME icon: devkitPro default")
        else:
            ctx.log.info("  HOME icon: devkitPro default (no game directory given)")
        runtime = runtime_builder.build(ROOT, ctx.chain, ctx.work / "runtime" / "3ds", ctx.jobs, icon, ctx.python,
                                        source_date_epoch(), ctx.log)
        ctx.results["runtime"] = {name: {"bytes": p.stat().st_size, "sha256": sha256_file(p)}
                                  for name, p in runtime.items()}
        # The ELF file embeds build-directory paths in its debug info; the loaded image does not.
        loads = validation.elf_load_segments(runtime["DarkSouls3DS.elf"].read_bytes())
        digest = hashlib.sha256()
        for address in sorted(loads):
            digest.update(address.to_bytes(4, "little") + loads[address])
        ctx.results["runtime"]["DarkSouls3DS.elf"]["load_segments_sha256"] = digest.hexdigest()
        ctx.results["runtime_icon"] = "DarkSoulsRemastered.exe RT_GROUP_ICON" if icon else "devkitPro default"
        ctx.log.info(f"  DarkSouls3DS.elf SHA-256 {ctx.results['runtime']['DarkSouls3DS.elf']['sha256']}")

        ctx.stage(10)
        title_id, product_code = packaging.rsf_identity(ROOT / "packaging" / "app.rsf")
        assert ctx.chain.makerom is not None
        cia = packaging.build_cia(ctx.chain.makerom, runtime["DarkSouls3DS.elf"], runtime["DarkSouls3DS.smdh"],
                                  ROOT / "packaging" / "app.rsf", ROOT / "packaging" / "config.ini",
                                  ctx.work / "runtime", ctx.work / "runtime" / "DarkSouls3DS.cia", ctx.log,
                                  args.banner)
        runtime["DarkSouls3DS.cia"] = cia
        ctx.log.info(f"  CIA: title {title_id}, {product_code}, {cia.stat().st_size} bytes")

    ctx.stage(11)
    staging = output.with_name(output.name + ".staging")
    if staging.exists():
        remove_tree(staging)
    staging.mkdir(parents=True)
    if runtime:
        title_id, product_code = packaging.rsf_identity(ROOT / "packaging" / "app.rsf")
        cia_check = validation.verify_cia(runtime["DarkSouls3DS.cia"], runtime["DarkSouls3DS.elf"],
                                          runtime["DarkSouls3DS.smdh"], ROOT / "packaging" / "config.ini",
                                          title_id, product_code, args.banner)
        validation.require(cia_check, "CIA")
        ctx.results["cia_verification"] = cia_check
        ctx.log.info(f"  CIA static checks: {cia_check['status']} ({len(cia_check['checks'])} checks, "
                     f"RomFS {sorted(cia_check['romfs_files'])}, no game resources)")
        dsx_check = validation.verify_3dsx(runtime["DarkSouls3DS.3dsx"], runtime["DarkSouls3DS.smdh"])
        validation.require(dsx_check, "3DSX")
        ctx.results["3dsx_verification"] = dsx_check
        ctx.log.info(f"  3DSX checks: {dsx_check['status']}")
    if asset_root is not None and asset_manifest is not None:
        ctx.results["asset_validation"] = asset_pipeline.validate_bundle(ctx, asset_root, asset_manifest)

    ctx.stage(12)
    publish(ctx, staging, runtime, asset_root, asset_manifest)
    replace_directory(staging, output)
    minutes = (time.monotonic() - ctx.started) / 60
    ctx.log.info(f"\nBUILD SUCCEEDED in {minutes:.1f} min -> {output}")
    for name in sorted(p.name for p in output.iterdir()):
        ctx.log.info(f"  {name}")
    return 0


def publish(ctx: Context, staging: Path, runtime: dict | None, asset_root: Path | None, asset_manifest: Path | None) -> None:
    names: list[str] = []
    config = ROOT / "packaging" / "config.ini"
    if runtime:
        for src, dst in (("DarkSouls3DS.cia", "DarkSouls3DS.cia"), ("DarkSouls3DS.3dsx", "DarkSouls3DS.3dsx")):
            shutil.copyfile(runtime[src], staging / dst)
            names.append(dst)
        debug = staging / "debug"
        debug.mkdir()
        for name in ("DarkSouls3DS.elf", "DarkSouls3DS.smdh"):
            shutil.copyfile(runtime[name], debug / name)
    if asset_root is not None and asset_manifest is not None:
        three_dsx = runtime["DarkSouls3DS.3dsx"] if runtime else None
        tree = staging / "sdmc"
        app = packaging.stage_sd_tree(asset_root, tree, config, three_dsx, asset_manifest) if three_dsx else None
        if app is None:  # assets only: SD tree without the executable
            app = tree / packaging.SD_APP_DIR
            shutil.copytree(asset_root, app)
            shutil.copyfile(config, app / "config.ini")
            shutil.copyfile(asset_manifest, app / "asset-manifest.json")
        shutil.copyfile(asset_manifest, staging / "asset-manifest.json")
        names.append("asset-manifest.json")
        if not ctx.args.no_zip:
            ctx.log.info("  writing DarkSouls3DS-AssetBundle.zip")
            zip_path = packaging.write_zip(tree, staging / packaging.ZIP_NAME, ctx.log)
            zip_check = validation.verify_zip_against_tree(zip_path, tree, "")
            validation.require(zip_check, "asset bundle ZIP")
            ctx.results["zip_verification"] = zip_check
            ctx.log.info(f"  ZIP == SD tree: {zip_check['status']} ({zip_check['files']} files)")
            names.append(packaging.ZIP_NAME)
    template = ROOT / "docs" / "INSTALL.md"
    if template.is_file():
        shutil.copyfile(template, staging / "INSTALL.md")
        names.append("INSTALL.md")
    info = build_info(ctx, staging, asset_manifest)
    (staging / OUTPUT_MARKER).write_text(json.dumps(info, indent=2) + "\n", encoding="utf-8", newline="\n")
    names.append(OUTPUT_MARKER)
    packaging.write_sha256sums(staging, sorted(names + ["debug/DarkSouls3DS.elf", "debug/DarkSouls3DS.smdh"]
                                               if runtime else sorted(names)))


def build_info(ctx: Context, staging: Path, asset_manifest: Path | None) -> dict:
    args = ctx.args
    mode = ("ci-synthetic" if args.ci_synthetic else "assets-only" if args.assets_only else
            "runtime-only" if args.runtime_only else "full")
    assets = None
    if asset_manifest is not None:
        m = json.loads(asset_manifest.read_text(encoding="utf-8"))
        assets = {k: m[k] for k in ("format", "dataset", "dataset_sha1", "file_count", "total_bytes",
                                    "conversion_profile", "runtime_compat_id")}
        assets["maps"] = sorted({f["path"].split("/")[1] for f in m["files"] if f["path"].startswith("maps/")})
    return {
        "build_system": BUILD_SYSTEM_VERSION,
        "mode": mode,
        "status": "synthetic-test-only (not playable)" if args.ci_synthetic else "complete",
        "created_utc": dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "source": manifest.git_info(ROOT),
        "host": host_description(),
        "toolchain": ctx.chain.describe() if ctx.chain else None,
        "python": ctx.python_info,
        "runtime_compat_id": manifest.runtime_compat_id(ROOT),
        "asset_format_constants": manifest.format_constants(ROOT),
        "conversion_profile": asset_pipeline.PROFILE_NAME,
        "game": ctx.game_info or None,
        "assets": assets,
        "results": ctx.results,
        "config": {"file": "config.ini", "sha256": sha256_file(ROOT / "packaging" / "config.ini")},
    }


def _write_failure_report(ctx: Context, error: str) -> None:
    """A failed build publishes nothing; its findings (blocked steps, validation) go to <work>/build-report.json."""
    report = {"status": "failed", "stage": ctx.stage_index, "stage_name": STAGES[ctx.stage_index - 1]
              if 0 < ctx.stage_index <= len(STAGES) else "", "error": error, "results": ctx.results}
    try:
        (ctx.work / "build-report.json").write_text(json.dumps(report, indent=1, default=str) + "\n",
                                                     encoding="utf-8", newline="\n")
        ctx.log.info(f"  report: {ctx.work / 'build-report.json'}")
    except OSError:
        pass


def main(argv: list[str]) -> int:
    args = parse_args(argv)
    work = args.work_dir.resolve()
    work.mkdir(parents=True, exist_ok=True)
    stamp = dt.datetime.now().strftime("%Y%m%d-%H%M%S")
    log = Logger(work / "logs" / f"build-{stamp}.log", verbose=args.verbose)
    jobs = args.jobs if args.jobs > 0 else default_jobs()
    ctx = Context(args=args, log=log, work=work, jobs=jobs,
                  game_dir=args.game_dir.expanduser().resolve() if args.game_dir else None)
    log.info(f"DarkSouls3DS build system {BUILD_SYSTEM_VERSION} on {host_description()['system']} "
             f"(Python {sys.version.split()[0]}), {jobs} jobs, log: {log.path}")
    try:
        return run_build(ctx)
    except BuildError as exc:
        log.error(str(exc))
        _write_failure_report(ctx, str(exc))
        log.info(f"BUILD FAILED at stage {ctx.stage_index}/{len(STAGES)}. Log: {log.path}")
        log.info("Rerun with --resume to continue from the last completed step.")
        return 1
    except KeyboardInterrupt:
        log.error("interrupted; completed steps are kept. Rerun with --resume to continue.")
        return 130
    except Exception:  # an internal error: keep the traceback in the log and on the console
        import traceback

        log.error("internal build-system error:\n" + traceback.format_exc())
        log.info(f"BUILD FAILED at stage {ctx.stage_index}/{len(STAGES)}. Log: {log.path}")
        return 1
    finally:
        log.close()
