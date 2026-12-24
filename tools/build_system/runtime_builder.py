"""Compile the production Old 3DS runtime (.elf/.3dsx/.smdh) with the production CMake options.

Production r4 configuration (out/production-r4-20261207/ready/build-manifest.json): Release,
DS_RENDER_DIAGNOSTICS=OFF, DS_UI_DEMO=OFF, DS_LIGHTING_PREVIEW=OFF, DS_APP_ICON=<icon extracted
from DarkSoulsRemastered.exe>, target DarkSouls3DS_3dsx. SOURCE_DATE_EPOCH pins the single
__DATE__/__TIME__ use (the startup log line), so two builds of one revision are byte-identical.
"""
from __future__ import annotations

import shlex
import shutil
from pathlib import Path

from . import toolchain as tc
from .platform_utils import IS_WINDOWS, BuildError, Logger, msys_path, run

OUTPUTS = ("DarkSouls3DS.elf", "DarkSouls3DS.3dsx", "DarkSouls3DS.smdh")
PRODUCTION_CMAKE = {
    "CMAKE_BUILD_TYPE": "Release",
    "DS_RENDER_DIAGNOSTICS": "OFF",
    "DS_UI_DEMO": "OFF",
    "DS_LIGHTING_PREVIEW": "OFF",
}


def extract_icon(python: Path, game_dir: Path, out_dir: Path, env: dict[str, str], log: Logger) -> Path | None:
    exe = game_dir / "DarkSoulsRemastered.exe"
    if not exe.is_file():
        return None
    icon = out_dir / "home-icon.png"
    run([python, "-m", "build_system.home_icon", exe, icon, out_dir / "home-icon.provenance.json"], log,
        env=env, what="HOME icon extraction")
    return icon


def cmake_options(icon: Path | None, python: Path | None) -> dict[str, str]:
    options = dict(PRODUCTION_CMAKE)
    if icon:
        options["DS_APP_ICON"] = msys_path(icon) if IS_WINDOWS else str(icon)
    if python:
        options["Python3_EXECUTABLE"] = msys_path(python) if IS_WINDOWS else str(python)
    return options


def build(root: Path, chain: tc.Toolchain, build_dir: Path, jobs: int, icon: Path | None, python: Path | None,
          source_date_epoch: str, log: Logger, clean: bool = False) -> dict[str, Path]:
    if not chain.citro3d_pinned:
        raise BuildError(tc.install_hint_for_pin())
    options = cmake_options(icon, python)
    # make does not notice a new SOURCE_DATE_EPOCH or icon: rebuild from scratch when either changes,
    # so an incremental build is byte-identical to a clean one.
    stamp = build_dir / "ds3ds-build-stamp.txt"
    wanted = f"epoch={source_date_epoch}\noptions={sorted(options.items())}\ntoolchain={chain.gcc_version}\n"
    if build_dir.exists() and (clean or not stamp.is_file() or stamp.read_text(encoding="utf-8") != wanted):
        log.info("  fresh runtime build directory (inputs changed)" if not clean else "  clean runtime build")
        shutil.rmtree(build_dir)
    build_dir.mkdir(parents=True, exist_ok=True)
    stamp.write_text(wanted, encoding="utf-8")
    toolchain_file = chain.devkitpro / "cmake" / "3DS.cmake"
    if IS_WINDOWS:
        assert chain.msys_root is not None
        if not (chain.msys_root / "usr" / "bin" / "cmake.exe").is_file():
            raise BuildError("CMake is missing from devkitPro's MSYS2. Open 'MSYS2' from the devkitPro start menu "
                             "folder and run:\n         pacman -S --needed cmake make")
        defines = " ".join(shlex.quote(f"-D{k}={v}") for k, v in options.items())
        # Name MSYS2's make: CMake looks for gmake first, and a native one on the inherited Windows PATH
        # (Strawberry Perl ships it) cannot read /c/... paths.
        script = " && ".join([
            "set -e",
            f"cmake -S {shlex.quote(msys_path(root))} -B {shlex.quote(msys_path(build_dir))} -G 'Unix Makefiles' "
            f"-DCMAKE_MAKE_PROGRAM=/usr/bin/make "
            f"-DCMAKE_TOOLCHAIN_FILE={shlex.quote(msys_path(toolchain_file))} {defines}",
            f"cmake --build {shlex.quote(msys_path(build_dir))} --target DarkSouls3DS_3dsx -j{jobs}",
        ])
        cmd, env = tc.msys_command(chain, script, {"SOURCE_DATE_EPOCH": source_date_epoch})
        run(cmd, log, env=env, what="runtime build (MSYS2)")
    else:
        env = chain.env()
        env["SOURCE_DATE_EPOCH"] = source_date_epoch
        cmake = shutil.which("cmake")
        if not cmake:
            raise BuildError("cmake not found. Install it: sudo apt install cmake")
        run([cmake, "-S", root, "-B", build_dir, "-G", "Unix Makefiles", f"-DCMAKE_TOOLCHAIN_FILE={toolchain_file}",
             *[f"-D{k}={v}" for k, v in options.items()]], log, env=env, what="cmake configure")
        run([cmake, "--build", build_dir, "--target", "DarkSouls3DS_3dsx", f"-j{jobs}"], log, env=env,
            what="runtime build")
    outputs = {name: build_dir / name for name in OUTPUTS}
    for name, path in outputs.items():
        if not path.is_file() or path.stat().st_size == 0:
            raise BuildError(f"runtime build finished but {name} is missing in {build_dir}")
    return outputs
