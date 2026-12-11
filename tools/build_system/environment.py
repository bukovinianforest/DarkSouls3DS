"""The converter's Python 3.13 environment: create it, install the locked set, prove it imports.

uv is preferred (it can also provide Python 3.13 itself); `python3.13 -m venv` + pip is the fallback.
The environment lives under build/ and is separate from a developer's tools/.venv.
"""
from __future__ import annotations

import json
import os
from pathlib import Path

from .platform_utils import IS_WINDOWS, BuildError, Logger, capture, find_executable, run

REQUIRED_PYTHON = (3, 13)
# Distribution name -> import name probed after installation.
IMPORTS = {
    "soulstruct": "soulstruct",
    "soulstruct-havok": "soulstruct.havok",
    "numpy": "numpy",
    "pillow": "PIL",
    "scipy": "scipy.signal",
    "texture2ddecoder": "texture2ddecoder",
    "meshoptimizer": "meshoptimizer",
    "soundfile": "soundfile",
}

PROBE = r"""
import importlib, importlib.metadata as md, json, sys
names = json.loads(sys.argv[1])
out = {"python": sys.version.split()[0], "packages": {}, "errors": {}}
for dist, module in names.items():
    try:
        importlib.import_module(module)
        out["packages"][dist] = md.version(dist)
    except Exception as exc:  # report every failure, not only the first
        out["errors"][dist] = f"{type(exc).__name__}: {exc}"
import soundfile
out["libsndfile"] = soundfile.__libsndfile_version__
print(json.dumps(out))
"""


def venv_python(venv: Path) -> Path:
    return venv / ("Scripts/python.exe" if IS_WINDOWS else "bin/python")


def find_uv() -> Path | None:
    home = Path.home()
    extra = [home / ".local" / "bin", home / ".cargo" / "bin"]
    if IS_WINDOWS:
        extra.append(Path(os.environ.get("USERPROFILE", str(home))) / ".local" / "bin")
    return find_executable("uv", extra)


def find_python313() -> Path | None:
    if IS_WINDOWS:
        code, out = capture(["py", "-3.13", "-c", "import sys; print(sys.executable)"])
        if code == 0 and out.strip():
            return Path(out.strip().splitlines()[-1])
    return find_executable("python3.13")


def lock_file(root: Path) -> Path:
    return root / "tools" / "requirements.lock"


def read_lock(root: Path) -> dict[str, str]:
    pins = {}
    for line in lock_file(root).read_text(encoding="utf-8").splitlines():
        line = line.split("#", 1)[0].split(";", 1)[0].strip()
        if "==" in line:
            name, version = line.split("==", 1)
            pins[name.strip().lower()] = version.strip()
    return pins


def probe(python: Path) -> dict:
    code, out = capture([python, "-c", PROBE, json.dumps(IMPORTS)], timeout=300)
    if code != 0:
        return {"errors": {"python": out.strip()[-2000:]}, "packages": {}}
    try:
        return json.loads(out.strip().splitlines()[-1])
    except (ValueError, IndexError):
        return {"errors": {"python": out.strip()[-2000:]}, "packages": {}}


def environment_ok(root: Path, python: Path) -> tuple[bool, dict, list[str]]:
    if not python.is_file():
        return False, {}, ["environment not created"]
    info = probe(python)
    problems = [f"{k}: {v}" for k, v in info.get("errors", {}).items()]
    if info.get("python") and tuple(int(x) for x in info["python"].split(".")[:2]) != REQUIRED_PYTHON:
        problems.append(f"Python {info['python']} (need {REQUIRED_PYTHON[0]}.{REQUIRED_PYTHON[1]})")
    pins = read_lock(root)
    for dist, version in info.get("packages", {}).items():
        want = pins.get(dist.lower())
        if want and want != version:
            problems.append(f"{dist} {version} (locked {want})")
    return not problems, info, problems


def ensure(root: Path, venv: Path, log: Logger) -> tuple[Path, dict]:
    """Return the converter interpreter, creating/repairing the environment when needed."""
    python = venv_python(venv)
    ok, info, problems = environment_ok(root, python)
    if ok:
        log.info(f"  Python environment ready: Python {info['python']}, "
                 f"soulstruct {info['packages'].get('soulstruct')}, numpy {info['packages'].get('numpy')}")
        return python, info
    if python.is_file():
        log.info("  Python environment needs repair: " + "; ".join(problems[:4]))
    uv = find_uv()
    lock = lock_file(root)
    try:
        if uv:
            log.info(f"  creating Python 3.13 environment with uv ({venv.name})")
            run([uv, "venv", "--allow-existing", "--python", "3.13", venv], log, what="uv venv")
            run([uv, "pip", "install", "--python", python, "-r", lock], log, what="uv pip install")
        else:
            base = find_python313()
            if not base:
                raise BuildError("Python 3.13 is required for the converter, and neither uv nor Python 3.13 was found.\n"
                                 "       Install uv (https://docs.astral.sh/uv/getting-started/installation/); "
                                 "it downloads Python 3.13 by itself.")
            log.info(f"  creating Python 3.13 environment with {base}")
            run([base, "-m", "venv", venv], log, what="python -m venv")
            run([python, "-m", "pip", "install", "-r", lock], log, what="pip install")
    except BuildError as exc:
        if "meshoptimizer" in str(exc):
            raise BuildError(str(exc) + "\n       meshoptimizer is built from source and needs a C++ compiler: " +
                             ("Visual Studio Build Tools with 'Desktop development with C++' (docs/BUILD_WINDOWS.md)."
                              if IS_WINDOWS else "install build-essential (sudo apt install build-essential).")) from exc
        raise
    ok, info, problems = environment_ok(root, python)
    if not ok:
        raise BuildError("the converter environment is still incomplete:\n" +
                         "\n".join("         " + p for p in problems))
    log.info(f"  Python environment ready: Python {info['python']}")
    return python, info


def converter_env(root: Path, base: dict[str, str]) -> dict[str, str]:
    """Environment for converter processes: no foreign PYTHONPATH/user site, single-threaded BLAS."""
    env = dict(base)
    env.pop("PYTHONHOME", None)
    env["PYTHONPATH"] = str(root / "tools" / "asset_converter")
    env["PYTHONNOUSERSITE"] = "1"
    env["PYTHONDONTWRITEBYTECODE"] = "1"
    env["PYTHONIOENCODING"] = "utf-8"
    env["PYTHONUTF8"] = "1"
    for name in ("OPENBLAS_NUM_THREADS", "OMP_NUM_THREADS", "MKL_NUM_THREADS"):
        env[name] = "1"
    return env
