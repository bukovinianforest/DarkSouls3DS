"""`--check-dependencies`: one table of everything the build needs, with install hints."""
from __future__ import annotations

import shutil
import sys
from dataclasses import dataclass
from pathlib import Path

from . import environment, toolchain
from .platform_utils import IS_WINDOWS, BuildError, capture, find_executable, windows_long_paths_enabled

MIN_ORCHESTRATOR_PYTHON = (3, 10)


@dataclass
class Check:
    name: str
    ok: bool
    detail: str
    hint: str = ""
    required: bool = True


def _version_line(cmd: list) -> str:
    code, out = capture(cmd)
    return out.strip().splitlines()[0] if code == 0 and out.strip() else ""


def cxx_compiler_check() -> Check:
    """meshoptimizer is source-only on PyPI: pip/uv compile it on install."""
    if IS_WINDOWS:
        vswhere = Path(r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe")
        found = ""
        if vswhere.is_file():
            code, out = capture([vswhere, "-latest", "-products", "*", "-requires",
                                 "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"])
            found = out.strip() if code == 0 else ""
        return Check("C++ compiler (meshoptimizer)", bool(found), found or "MSVC Build Tools not found",
                     "Install 'Build Tools for Visual Studio' with 'Desktop development with C++' "
                     "(only needed the first time the Python environment is created)")
    compiler = find_executable("c++") or find_executable("g++") or find_executable("clang++")
    return Check("C++ compiler (meshoptimizer)", compiler is not None, str(compiler or "not found"),
                 "sudo apt install build-essential")


def collect(root: Path, devkitpro: Path | None, makerom: Path | None, game_dir: Path | None,
            venv: Path) -> list[Check]:
    checks: list[Check] = []
    py_ok = sys.version_info[:2] >= MIN_ORCHESTRATOR_PYTHON
    checks.append(Check("Python (orchestrator)", py_ok, f"{sys.version.split()[0]} at {sys.executable}",
                        "Python 3.10 or newer, or install uv and let build.sh/build.ps1 use it"))
    uv = environment.find_uv()
    py313 = environment.find_python313()
    venv_py = environment.venv_python(venv)
    checks.append(Check("uv", uv is not None, str(uv or "not found"),
                        "https://docs.astral.sh/uv/getting-started/installation/ (recommended)",
                        required=py313 is None and not venv_py.is_file()))
    checks.append(Check("Python 3.13 (converter)", bool(uv or py313 or venv_py.is_file()),
                        str(py313 or ("provided by uv" if uv else "") or (venv_py if venv_py.is_file() else "not found")),
                        "install uv (it downloads Python 3.13), or Python 3.13 from python.org"))
    if venv_py.is_file():
        ok, info, problems = environment.environment_ok(root, venv_py)
        checks.append(Check("converter packages", ok,
                            "locked set installed" if ok else "; ".join(problems[:3]),
                            "rerun the build: the environment is repaired automatically"))
    else:
        checks.append(cxx_compiler_check())
    try:
        chain = toolchain.detect(root, devkitpro, makerom)
        checks.append(Check("devkitPro (3ds-dev)", True, "found: " + chain.gcc_version))
        checks.append(Check("citro3d 1.7.1-2 (pinned)", chain.citro3d_pinned,
                            chain.packages.get("citro3d", "archive hash differs" if not chain.citro3d_pinned else "ok"),
                            toolchain.install_hint_for_pin()))
        differing = {k: (chain.packages.get(k), v) for k, v in toolchain.PRODUCTION_PACKAGES.items()
                     if chain.packages and chain.packages.get(k) != v}
        checks.append(Check("SDK equals production r4", not differing,
                            "identical" if not differing else
                            ", ".join(f"{k} {have or '?'} (production {want})" for k, (have, want) in differing.items()),
                            "different versions still build; the .elf then differs from production bytes",
                            required=False))
        checks.append(Check("makerom", chain.makerom is not None, str(chain.makerom or "not found"),
                            "download makerom from https://github.com/3DSGuy/Project_CTR/releases and pass --makerom PATH"))
        if IS_WINDOWS:
            msys_ok = chain.msys_root is not None
            checks.append(Check("devkitPro MSYS2", msys_ok, str(chain.msys_root or "not found"),
                                "reinstall devkitPro with the Windows installer"))
            if msys_ok:
                assert chain.msys_root is not None
                cmake_ok = (chain.msys_root / "usr" / "bin" / "cmake.exe").is_file()
                make_ok = (chain.msys_root / "usr" / "bin" / "make.exe").is_file()
                checks.append(Check("CMake + make in MSYS2", cmake_ok and make_ok,
                                    f"cmake {'yes' if cmake_ok else 'missing'}, make {'yes' if make_ok else 'missing'}",
                                    "in the devkitPro MSYS2 shell: pacman -S --needed cmake make"))
    except BuildError as exc:
        checks.append(Check("devkitPro (3ds-dev)", False, str(exc).splitlines()[0],
                            "see docs/BUILD_WINDOWS.md or docs/BUILD_LINUX.md"))
    if not IS_WINDOWS:
        cmake = shutil.which("cmake")
        line = _version_line([cmake, "--version"]) if cmake else ""
        checks.append(Check("CMake >= 3.13", bool(line), line or "not found", "sudo apt install cmake"))
        make = shutil.which("make")
        checks.append(Check("GNU make", make is not None, str(make or "not found"), "sudo apt install make"))
    git = shutil.which("git")
    checks.append(Check("git", git is not None, str(git or "not found"),
                        "the build records the source revision; install Git", required=False))
    if IS_WINDOWS:
        long_paths = windows_long_paths_enabled()
        short_root = len(str(root)) <= 60
        checks.append(Check("path length", bool(long_paths) or short_root,
                            f"LongPathsEnabled={long_paths}, checkout path {len(str(root))} characters",
                            "clone into a short path such as C:\\DS3DS, or enable Win32 long paths",
                            required=not short_root))
    if game_dir is not None:
        from .asset_pipeline import check_game_dir

        problems = check_game_dir(game_dir)
        checks.append(Check("Dark Souls Remastered", not problems, str(game_dir) if not problems else problems[0],
                            "pass the folder that contains DarkSoulsRemastered.exe"))
    return checks


def report(checks: list[Check]) -> tuple[str, bool]:
    width = max(len(c.name) for c in checks)
    lines = []
    ok = True
    for c in checks:
        mark = "ok  " if c.ok else ("FAIL" if c.required else "warn")
        lines.append(f"  [{mark}] {c.name.ljust(width)}  {c.detail}")
        if not c.ok and c.hint:
            lines.append(f"         {' ' * width}  -> {c.hint}")
        ok &= c.ok or not c.required
    return "\n".join(lines), ok
