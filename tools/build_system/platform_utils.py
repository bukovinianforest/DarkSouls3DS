"""Host-platform helpers shared by every build stage.

Only the standard library is used here: the orchestrator runs before the converter's Python 3.13
environment exists. Everything that differs between Windows and Linux (executable suffixes, MSYS2
path spelling, directory replacement, long paths, process groups) is concentrated in this module.
"""
from __future__ import annotations

import hashlib
import os
import queue
import platform
import re
import shutil
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path, PureWindowsPath
from typing import IO, Iterable, Mapping, Sequence

IS_WINDOWS = os.name == "nt"
EXE = ".exe" if IS_WINDOWS else ""


class BuildError(RuntimeError):
    """A failure the user can act on. The message says what failed and what to do."""


def host_description() -> dict:
    return {
        "system": platform.system(),
        "release": platform.release(),
        "version": platform.version(),
        "machine": platform.machine(),
        "python": sys.version.split()[0],
    }


def exe_name(name: str) -> str:
    """`tex3ds` -> `tex3ds.exe` on Windows."""
    return name if not IS_WINDOWS or name.lower().endswith(".exe") else name + ".exe"


def find_executable(name: str, extra_dirs: Iterable[Path] = ()) -> Path | None:
    """First match in `extra_dirs`, then PATH; honours the Windows `.exe` suffix."""
    for directory in extra_dirs:
        candidate = Path(directory) / exe_name(name)
        if candidate.is_file():
            return candidate
    found = shutil.which(name)
    return Path(found) if found else None


def msys_path(path: Path | str) -> str:
    """Spell a native path for MSYS2/devkitPro tools: ``C:\\a b\\c`` -> ``/c/a b/c``.

    POSIX paths are returned unchanged, so the same call is safe on Linux. UNC paths are not
    supported by devkitPro's make and are rejected with an explanation.
    """
    text = str(path)
    if not re.match(r"^[A-Za-z]:[\\/]", text) and not text.startswith("\\\\"):
        return text.replace("\\", "/") if IS_WINDOWS else text
    win = PureWindowsPath(text)
    if not win.drive or win.drive.startswith("\\\\"):
        raise BuildError(f"network (UNC) paths are not supported by devkitPro's make: {text}\n"
                         "       Move the checkout to a local drive such as C:\\DarkSouls3DS.")
    drive = win.drive[0].lower()
    rest = "/".join(win.parts[1:])
    return f"/{drive}/{rest}" if rest else f"/{drive}"


def sha256_file(path: Path, algorithm: str = "sha256") -> str:
    digest = hashlib.new(algorithm)
    with open(path, "rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            digest.update(block)
    return digest.hexdigest()


def free_bytes(path: Path) -> int:
    probe = Path(path)
    while not probe.exists() and probe != probe.parent:
        probe = probe.parent
    return shutil.disk_usage(probe).free


def require_free_space(path: Path, needed: int, what: str) -> None:
    free = free_bytes(path)
    if free < needed:
        raise BuildError(f"not enough free disk space for {what}: {free / 2**30:.1f} GiB free on the drive of "
                         f"{path}, about {needed / 2**30:.1f} GiB needed.\n"
                         "       Free some space or choose another --output / --work-dir.")


def default_jobs() -> int:
    """Parallel jobs bounded by CPU count and memory (each converter job peaks near 1.5 GiB)."""
    cpus = os.cpu_count() or 2
    memory = total_memory_bytes()
    by_memory = max(1, int(memory // (1536 * 2**20))) if memory else cpus
    return max(1, min(cpus, by_memory, 16))


def total_memory_bytes() -> int | None:
    try:
        if IS_WINDOWS:
            import ctypes

            class MemoryStatus(ctypes.Structure):
                _fields_ = [("length", ctypes.c_ulong), ("load", ctypes.c_ulong),
                            ("total_phys", ctypes.c_ulonglong), ("avail_phys", ctypes.c_ulonglong),
                            ("total_page", ctypes.c_ulonglong), ("avail_page", ctypes.c_ulonglong),
                            ("total_virtual", ctypes.c_ulonglong), ("avail_virtual", ctypes.c_ulonglong),
                            ("avail_extended", ctypes.c_ulonglong)]

            status = MemoryStatus()
            status.length = ctypes.sizeof(MemoryStatus)
            if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(status)):  # type: ignore[attr-defined]
                return int(status.total_phys)
            return None
        pages = os.sysconf("SC_PHYS_PAGES")
        size = os.sysconf("SC_PAGE_SIZE")
        return int(pages * size)
    except (OSError, ValueError, AttributeError):
        return None


def windows_long_paths_enabled() -> bool | None:
    """True/False from the registry on Windows; None elsewhere or when unreadable."""
    if not IS_WINDOWS:
        return None
    try:
        import winreg

        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"SYSTEM\CurrentControlSet\Control\FileSystem") as key:
            value, _ = winreg.QueryValueEx(key, "LongPathsEnabled")
            return bool(value)
    except OSError:
        return False


def remove_tree(path: Path) -> None:
    """Delete a directory tree we created, including read-only files (Windows)."""
    if not path.exists():
        return

    def make_writable(function, target, _exc_info):  # noqa: ANN001 - shutil callback signature
        os.chmod(target, 0o700)
        function(target)

    if sys.version_info >= (3, 12):
        shutil.rmtree(path, onexc=lambda f, p, e: make_writable(f, p, None))
    else:  # pragma: no cover - exercised on Python < 3.12 only
        shutil.rmtree(path, onerror=make_writable)


def replace_directory(staged: Path, final: Path) -> None:
    """Publish a finished directory: `final` is either the old tree or the new one, never a mix.

    Windows cannot rename over an existing directory, so the old tree is moved aside first and
    restored if the second rename fails.
    """
    backup = final.with_name(final.name + ".previous")
    if backup.exists():
        remove_tree(backup)
    if final.exists():
        os.replace(final, backup)
    try:
        os.replace(staged, final)
    except OSError:
        if backup.exists() and not final.exists():
            os.replace(backup, final)
        raise
    if backup.exists():
        remove_tree(backup)


def replace_file(staged: Path, final: Path) -> None:
    os.replace(staged, final)  # atomic on the same volume on both platforms


class Logger:
    """Console + log-file output. Every line written to the console also lands in the file."""

    def __init__(self, log_file: Path | None = None, verbose: bool = False):
        self.verbose = verbose
        self._lock = threading.Lock()
        self._file: IO[str] | None = None
        if log_file is not None:
            log_file.parent.mkdir(parents=True, exist_ok=True)
            self._file = open(log_file, "a", encoding="utf-8", errors="replace", newline="\n")
            self.path = log_file

    def _emit(self, text: str, console: bool = True) -> None:
        with self._lock:
            if console:
                try:
                    print(text, flush=True)
                except UnicodeEncodeError:  # legacy Windows console code page
                    print(text.encode("ascii", "replace").decode("ascii"), flush=True)
            if self._file:
                self._file.write(text + "\n")
                self._file.flush()

    def info(self, text: str) -> None:
        self._emit(text)

    def detail(self, text: str) -> None:
        self._emit(text, console=self.verbose)

    def stage(self, index: int, total: int, title: str) -> None:
        self._emit("")
        self._emit(f"[{index}/{total}] {title}")

    def warn(self, text: str) -> None:
        self._emit(f"warning: {text}")

    def error(self, text: str) -> None:
        self._emit(f"error: {text}")

    def close(self) -> None:
        if self._file:
            self._file.close()
            self._file = None


def run(cmd: Sequence[str | os.PathLike], log: Logger, *, cwd: Path | None = None,
        env: Mapping[str, str] | None = None, what: str | None = None, quiet: bool = True,
        timeout: float | None = None) -> str:
    """Run a child process, stream its output to the log, raise BuildError on failure.

    With `quiet`, child output goes to the log file only (the console gets a heartbeat for long
    steps). The last 40 lines are shown on failure. Ctrl+C terminates the child process group.
    """
    args = [str(c) for c in cmd]
    label = what or Path(args[0]).name
    log.detail("$ " + " ".join(_quote(a) for a in args))
    kwargs: dict = {}
    if IS_WINDOWS:
        kwargs["creationflags"] = subprocess.CREATE_NEW_PROCESS_GROUP  # type: ignore[attr-defined]
    else:
        kwargs["start_new_session"] = True
    try:
        process = subprocess.Popen(args, cwd=str(cwd) if cwd else None, env=dict(env) if env else None,
                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL,
                                   **kwargs)
    except FileNotFoundError as exc:
        raise BuildError(f"{label}: cannot start {args[0]} ({exc.strerror})") from exc
    tail: list[str] = []
    output: list[str] = []
    lines: queue.Queue = queue.Queue()

    def reader() -> None:
        assert process.stdout is not None
        for raw in iter(process.stdout.readline, b""):
            lines.put(raw)
        lines.put(None)

    threading.Thread(target=reader, daemon=True).start()
    started = time.monotonic()
    last_beat = started
    try:
        while True:
            try:
                raw = lines.get(timeout=2)
            except queue.Empty:
                raw = b""
            if raw is None:
                break
            now = time.monotonic()
            if raw:
                line = raw.decode("utf-8", "replace").rstrip("\r\n")
                output.append(line)
                tail.append(line)
                if len(tail) > 40:
                    tail.pop(0)
                if quiet:
                    log.detail("  " + line)
                else:
                    log.info("  " + line)
            if quiet and now - last_beat >= 60:
                log.info(f"      ... {label}: running for {int(now - started) // 60} min")
                last_beat = now
            if timeout and now - started > timeout:
                terminate(process)
                raise BuildError(f"{label}: timed out after {int(timeout)} s")
        code = process.wait()
    except KeyboardInterrupt:
        terminate(process)
        raise
    if code != 0:
        shown = "\n".join("    " + t for t in tail)
        raise BuildError(f"{label} failed with exit code {code}. Last output:\n{shown}\n"
                         f"       Full log: {getattr(log, 'path', 'console')}")
    return "\n".join(output)


def capture(cmd: Sequence[str | os.PathLike], *, cwd: Path | None = None,
            env: Mapping[str, str] | None = None, timeout: float = 120) -> tuple[int, str]:
    """Run a short probe; returns (exit code, combined output). Never raises for a missing tool."""
    try:
        result = subprocess.run([str(c) for c in cmd], cwd=str(cwd) if cwd else None,
                                env=dict(env) if env else None, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL, timeout=timeout)
    except (OSError, subprocess.TimeoutExpired) as exc:
        return 127, str(exc)
    return result.returncode, result.stdout.decode("utf-8", "replace")


def terminate(process: subprocess.Popen) -> None:
    if process.poll() is not None:
        return
    try:
        if IS_WINDOWS:
            process.send_signal(signal.CTRL_BREAK_EVENT)  # type: ignore[attr-defined]
        else:
            os.killpg(process.pid, signal.SIGTERM)
        process.wait(timeout=10)
    except (OSError, subprocess.TimeoutExpired):
        process.kill()
        process.wait()


def _quote(text: str) -> str:
    return text if re.fullmatch(r"[\w@%+=:,./\\-]+", text) else '"' + text.replace('"', '\\"') + '"'
