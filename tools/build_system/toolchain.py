"""devkitPro / devkitARM / makerom discovery and the pinned SDK the production build was made with.

Windows: devkitPro's CMake toolchain refuses a native Windows CMake ("CMake must be installed and
launched from msys2"), so the runtime is configured and built inside the MSYS2 that ships with
devkitPro (or an existing MSYS2 that has the devkitPro repositories). The converter's tools
(tex3ds.exe, smdhtool.exe) and makerom.exe are native Windows programs and run directly.
"""
from __future__ import annotations

import hashlib
import os
import re
from dataclasses import dataclass, field
from pathlib import Path

from .platform_utils import IS_WINDOWS, BuildError, capture, exe_name, find_executable, msys_path

# The exact SDK of production r4 (devkitPro pacman database of the production build host).
# citro3d is a hard pin: CMakeLists.txt verifies the archive/header hashes because the renderer
# relies on a private citro3d 1.7.1-2 invariant. The others are recorded and compared.
PRODUCTION_PACKAGES = {
    "devkitARM": "r66-1",
    "libctru": "2.6.2-1",
    "citro3d": "1.7.1-2",
    "citro2d": "1.6.0-1",
    "3dstools": "1.3.1-3",
    "tex3ds": "2.3.0-4",
    "picasso": "2.7.2-3",
    "general-tools": "1.4.4-1",
    "devkitarm-rules": "1.6.0-4",
    "devkitarm-crtls": "1.2.6-1",
    "devkitarm-cmake": "1.2.3-1",
    "3ds-cmake": "1.5.2-1",
    "dkp-cmake-common-utils": "1.5.2-1",
}
CITRO3D_LIBRARY_SHA256 = "3f34eff859c1f1e60ebe597b6df9cf5e5e74563d9e64ca01a7b3292fde63016a"
CITRO3D_HEADER_SHA256 = "f2fe17a4af1f0ab4848db1638b9de55f12cd1421f0a571d116cfa576ad9b01c1"
PACKAGE_ARCHIVE_URL = "https://pkg.devkitpro.org/packages/"

REQUIRED_DEVKITPRO_FILES = (
    "devkitARM/bin/{arm-none-eabi-g++}",
    "devkitARM/bin/{arm-none-eabi-gcc}",
    "tools/bin/{picasso}",
    "tools/bin/{3dsxtool}",
    "tools/bin/{smdhtool}",
    "tools/bin/{tex3ds}",
    "libctru/lib/libctru.a",
    "libctru/lib/libcitro3d.a",
    "libctru/lib/libcitro2d.a",
    "libctru/include/c3d/uniforms.h",
    "cmake/3DS.cmake",
)


@dataclass
class Toolchain:
    devkitpro: Path
    msys_root: Path | None = None          # Windows only: MSYS2 that runs make/cmake
    makerom: Path | None = None
    gcc_version: str = ""
    packages: dict[str, str] = field(default_factory=dict)
    citro3d_pinned: bool = False

    @property
    def devkitarm(self) -> Path:
        return self.devkitpro / "devkitARM"

    def tool(self, name: str) -> Path:
        return self.devkitpro / "tools" / "bin" / exe_name(name)

    @property
    def tex3ds(self) -> Path:
        return self.tool("tex3ds")

    @property
    def smdhtool(self) -> Path:
        return self.tool("smdhtool")

    @property
    def bash(self) -> Path | None:
        return self.msys_root / "usr" / "bin" / "bash.exe" if self.msys_root else None

    def env(self, base: dict[str, str] | None = None) -> dict[str, str]:
        """Environment for native child processes (converter, makerom)."""
        env = dict(os.environ if base is None else base)
        env["DEVKITPRO"] = str(self.devkitpro)
        env["DEVKITARM"] = str(self.devkitarm)
        env["PATH"] = os.pathsep.join([str(self.devkitarm / "bin"), str(self.devkitpro / "tools" / "bin"),
                                       env.get("PATH", "")])
        return env

    def describe(self) -> dict:
        return {
            "devkitpro": "<local>",  # never record the developer's absolute path
            "gcc": self.gcc_version,
            "packages": dict(sorted(self.packages.items())),
            "production_packages": PRODUCTION_PACKAGES,
            "matches_production": {k: self.packages.get(k) == v for k, v in PRODUCTION_PACKAGES.items()},
            "citro3d_pinned_archive": self.citro3d_pinned,
            "makerom": makerom_version(self.makerom) if self.makerom else None,
            "msys2": bool(self.msys_root),
        }


def _windows_msys_devkitpro(value: str) -> list[Path]:
    """The devkitPro Windows installer sets DEVKITPRO=/opt/devkitpro (an MSYS path)."""
    candidates = []
    if value.startswith("/opt/devkitpro"):
        for root in (Path("C:/devkitPro"), Path("C:/msys64/opt/devkitpro"), Path("D:/devkitPro")):
            candidates.append(root)
    elif re.match(r"^/[a-zA-Z]/", value):
        candidates.append(Path(f"{value[1].upper()}:/{value[3:]}"))
    return candidates


def devkitpro_candidates(root: Path, explicit: Path | None) -> list[Path]:
    if explicit:
        return [explicit]
    out: list[Path] = []
    env = os.environ.get("DEVKITPRO", "")
    if env:
        out += _windows_msys_devkitpro(env) if IS_WINDOWS else []
        out.append(Path(env))
    out.append(root / "third_party" / "devkitpro")
    if IS_WINDOWS:
        drive = os.environ.get("SystemDrive", "C:")
        out += [Path(f"{drive}/devkitPro"), Path(f"{drive}/msys64/opt/devkitpro")]
    else:
        out.append(Path("/opt/devkitpro"))
    seen, unique = set(), []
    for path in out:
        key = str(path).lower() if IS_WINDOWS else str(path)
        if key not in seen:
            seen.add(key)
            unique.append(path)
    return unique


def missing_components(devkitpro: Path) -> list[str]:
    missing = []
    for pattern in REQUIRED_DEVKITPRO_FILES:
        rel = re.sub(r"\{([^}]+)\}", lambda m: exe_name(m.group(1)), pattern)
        if not (devkitpro / rel).exists():
            missing.append(rel)
    return missing


def find_msys_root(devkitpro: Path) -> Path | None:
    """MSYS2 root that provides bash/make/cmake for devkitPro on Windows."""
    for candidate in (devkitpro / "msys2", devkitpro.parent.parent, Path("C:/devkitPro/msys2"), Path("C:/msys64")):
        if (candidate / "usr" / "bin" / "bash.exe").is_file():
            return candidate
    return None


def pacman_packages(devkitpro: Path, msys_root: Path | None) -> dict[str, str]:
    """Installed package versions from the devkitPro pacman database (Linux or MSYS2)."""
    databases = [devkitpro / "pacman" / "var" / "lib" / "pacman" / "local",
                 Path("/opt/devkitpro/pacman/var/lib/pacman/local")]
    if msys_root:
        databases.insert(0, msys_root / "var" / "lib" / "pacman" / "local")
    packages: dict[str, str] = {}
    for database in databases:
        if not database.is_dir():
            continue
        for entry in database.iterdir():
            desc = entry / "desc"
            if not desc.is_file():
                continue
            text = desc.read_text(encoding="utf-8", errors="replace")
            name = re.search(r"%NAME%\n([^\n]+)", text)
            version = re.search(r"%VERSION%\n([^\n]+)", text)
            if name and version:
                packages.setdefault(name.group(1), version.group(1))
        if packages:
            break
    return packages


def gcc_version(devkitpro: Path) -> str:
    code, out = capture([devkitpro / "devkitARM" / "bin" / exe_name("arm-none-eabi-gcc"), "--version"])
    return out.splitlines()[0].strip() if code == 0 and out else ""


def citro3d_matches_pin(devkitpro: Path) -> bool:
    lib = devkitpro / "libctru" / "lib" / "libcitro3d.a"
    header = devkitpro / "libctru" / "include" / "c3d" / "uniforms.h"
    if not lib.is_file() or not header.is_file():
        return False
    return (hashlib.sha256(lib.read_bytes()).hexdigest() == CITRO3D_LIBRARY_SHA256 and
            hashlib.sha256(header.read_bytes()).hexdigest() == CITRO3D_HEADER_SHA256)


def find_makerom(root: Path, devkitpro: Path, explicit: Path | None) -> Path | None:
    if explicit:
        return explicit if explicit.is_file() else None
    env = os.environ.get("MAKEROM")
    if env and Path(env).is_file():
        return Path(env)
    dirs = [root / "third_party" / "makerom", root / "tools" / "bin", devkitpro / "tools" / "bin",
            devkitpro.parent.parent / "usr" / "local" / "bin"]
    return find_executable("makerom", dirs)


def makerom_version(makerom: Path) -> str:
    code, out = capture([makerom])
    match = re.search(r"MAKEROM\s+v?([0-9][0-9.]*)", out)
    return match.group(1) if match else ("unknown" if code != 127 else "")


def detect(root: Path, explicit_devkitpro: Path | None = None, explicit_makerom: Path | None = None) -> Toolchain:
    """Find a complete devkitPro installation or raise BuildError with installation steps."""
    tried = []
    for candidate in devkitpro_candidates(root, explicit_devkitpro):
        if not candidate.is_dir():
            tried.append(f"{candidate} (absent)")
            continue
        missing = missing_components(candidate)
        if missing:
            tried.append(f"{candidate} (missing {', '.join(missing[:4])}{'...' if len(missing) > 4 else ''})")
            continue
        devkitpro = candidate.resolve()
        msys_root = find_msys_root(devkitpro) if IS_WINDOWS else None
        chain = Toolchain(devkitpro=devkitpro, msys_root=msys_root,
                          makerom=find_makerom(root, devkitpro, explicit_makerom))
        chain.gcc_version = gcc_version(devkitpro)
        chain.packages = pacman_packages(devkitpro, msys_root)
        chain.citro3d_pinned = citro3d_matches_pin(devkitpro)
        return chain
    hint = ("Install devkitPro with the 3ds-dev group (docs/BUILD_WINDOWS.md), or pass --devkitpro C:\\devkitPro"
            if IS_WINDOWS else
            "Install devkitPro with the 3ds-dev group (docs/BUILD_LINUX.md), or pass --devkitpro /opt/devkitpro")
    raise BuildError("devkitPro with 3ds-dev was not found. Looked at:\n" +
                     "\n".join("         " + t for t in tried) + f"\n       {hint}")


def msys_command(chain: Toolchain, script: str, env_extra: dict[str, str] | None = None) -> tuple[list[str], dict[str, str]]:
    """Command line + environment that runs `script` in devkitPro's MSYS2 bash (Windows only)."""
    if not chain.bash:
        raise BuildError("devkitPro's MSYS2 was not found (expected <devkitPro>\\msys2\\usr\\bin\\bash.exe).\n"
                         "       Reinstall devkitPro with the installer from https://github.com/devkitPro/installer/releases")
    env = dict(os.environ)
    env.update({"MSYSTEM": "MSYS", "CHERE_INVOKING": "1", "MSYS2_PATH_TYPE": "inherit",
                "DEVKITPRO": msys_path(chain.devkitpro), "DEVKITARM": msys_path(chain.devkitarm)})
    if env_extra:
        env.update(env_extra)
    return [str(chain.bash), "-lc", script], env


def install_hint_for_pin() -> str:
    return ("The renderer requires citro3d 1.7.1-2 exactly (CMakeLists.txt verifies its archive and header).\n"
            "       Your devkitPro has a different citro3d. Install the 1.7.1-2 package file with\n"
            "         dkp-pacman -U citro3d-1.7.1-2-any.pkg.tar.zst\n"
            "       (Windows: `pacman -U ...` in the devkitPro MSYS2 shell). devkitPro keeps old packages at\n"
            f"       {PACKAGE_ARCHIVE_URL}; see docs/TROUBLESHOOTING.md.")
