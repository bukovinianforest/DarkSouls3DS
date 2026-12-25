"""One unattended in-game tour (dev_tour, src/runtime/map_tour.h) of a converted map in Azahar.

    xvfb-run -a -s "-screen 0 1280x1024x24" python tools/roadmap/azahar_tour.py --map m10_00_00_00 --cxi <cxi>
        --bundle <folder holding maps/> --profile <Azahar run folder> --out <new folder> [--seconds 6] [--shots]

`--profile` is any earlier Azahar run folder: its settings, NAND, sysdata and dspfirm.cdc are copied, never changed.
The copy runs an Old 3DS at 40 % CPU clock with GPU timings, the setting that matched measured Old 3DS frames, and
without any key binding. The bundle is linked read-only by name; the map's tour.txt must already be in it. The guest's
logs land in <out>/logs. Exit 0 = the game finished the tour and stopped cleanly.
"""
from __future__ import annotations

import argparse
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import time
from pathlib import Path

LINK = "DarkSouls3ds"  # the SD config lives in DarkSouls3DS; Azahar's SD card is case-sensitive
CONFIG = dict(game=1, title_screen=0, original_ai=1, ui_style="adapted", sound=1, ui=1, fps=30, csv=1,
              data_root=f"sdmc:/3ds/{LINK}", save_dir="sdmc:/3ds/af02/saves", log_dir="sdmc:/3ds/af02/logs",
              character_vram=0, combat_pressure=0, background_textures=1, source_tone=1, atmospheric_fog=1, fog_wall=1,
              draw_distance=32, ai_garbage_kb=1024, full_roster=1, ai_backread_m=55)
SETTINGS = {"is_new_3ds": "false", "cpu_clock_percentage": "40", "simulate_3ds_gpu_timings": "true", "volume": "0",
            "check_for_update_on_start": "false"}


def prepare(profile: Path, bundle: Path, run: Path, config: dict) -> None:
    run.mkdir(parents=True)
    for name in ("xdg-config", "xdg-cache"):
        shutil.copytree(profile / name, run / name)
    qt = run / "xdg-config/azahar-emu/qt-config.ini"
    lines = []
    for line in qt.read_text().splitlines():
        key, _, value = line.partition("=")
        if key in SETTINGS:
            line = f"{key}={SETTINGS[key]}"
        elif key.endswith("\\default") and key[:-len("\\default")] in SETTINGS:
            line = key + "=false"
        elif key.startswith("profiles\\1\\") and not key.endswith("\\default"):
            line = re.sub(r"code(:|\$0)\d+", lambda m: "code" + m[1] + "16777298", line)  # F35: no pad input
        lines.append(line)
    qt.write_text("\n".join(lines) + "\n")
    data = run / "xdg-data/azahar-emu"
    source = profile / "xdg-data/azahar-emu"
    for name in ("nand", "sysdata"):
        shutil.copytree(source / name, data / name)
    sd = data / "sdmc/3ds"
    for folder in ("af02/saves", "af02/logs", "DarkSouls3DS"):
        (sd / folder).mkdir(parents=True)
    shutil.copy2(source / "sdmc/3ds/dspfirm.cdc", sd / "dspfirm.cdc")
    (sd / LINK).symlink_to(bundle.resolve(), target_is_directory=True)
    (sd / "DarkSouls3DS/config.ini").write_text("".join(f"{k}={v}\n" for k, v in config.items()))


def window(pid: int) -> str | None:
    """The emulator's largest visible window on this display."""
    best = (0, None)
    for line in subprocess.run(["xwininfo", "-root", "-tree"], capture_output=True, text=True).stdout.splitlines():
        found = re.search(r"(0x[0-9a-f]+).*?(\d+)x(\d+)\+", line)
        if not found or "azahar" not in line.lower():
            continue
        owner = subprocess.run(["xprop", "-id", found[1], "_NET_WM_PID"], capture_output=True, text=True).stdout
        if owner.strip().endswith(f"= {pid}"):
            best = max(best, (int(found[2]) * int(found[3]), found[1]))
    return best[1]


def shot(pid: int, path: Path) -> bool:
    from PIL import Image
    target = window(pid)
    raw = subprocess.run(["xwd", "-silent", "-id", target], capture_output=True).stdout if target else b""
    if len(raw) < 100:
        return False
    head = struct.unpack_from(">25I", raw)
    mode = ("BGR" if head[7] == 0 else "RGB") if head[11] == 24 else ("BGRX" if head[7] == 0 else "XRGB")
    Image.frombytes("RGB", (head[4], head[5]), raw[head[0] + 12 * head[19]:], "raw", mode, head[12], 1).save(path)
    return True


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--map", required=True)
    for name in ("cxi", "bundle", "profile", "out"):
        ap.add_argument("--" + name, required=True, type=Path)
    ap.add_argument("--azahar", default=shutil.which("azahar") or "azahar")
    ap.add_argument("--seconds", type=float, default=6, help="measured per point: one camera turn")
    ap.add_argument("--timeout", type=float, default=900)
    ap.add_argument("--shots", action="store_true", help="one window capture per point (PNG)")
    args = ap.parse_args(argv)
    run = args.out.resolve()
    config = dict(CONFIG, map=args.map, dev_tour=args.seconds, autoexit=int(args.timeout))
    prepare(args.profile, args.bundle, run, config)
    logs = run / "xdg-data/azahar-emu/sdmc/3ds/af02/logs"

    def text() -> str:
        files = sorted(logs.rglob("ds3ds.log"), key=lambda p: p.stat().st_mtime)
        return files[-1].read_text(errors="replace") if files else ""

    env = dict(os.environ, QT_QPA_PLATFORM="xcb", QT_X11_NO_MITSHM="1", LIBGL_ALWAYS_SOFTWARE="1",
               XDG_CONFIG_HOME=str(run / "xdg-config"), XDG_DATA_HOME=str(run / "xdg-data"),
               XDG_CACHE_HOME=str(run / "xdg-cache"))
    with (run / "emulator.log").open("w") as handle:
        proc = subprocess.Popen([args.azahar, str(args.cxi.resolve())], cwd=run, stdout=handle,
                                stderr=subprocess.STDOUT, start_new_session=True, env=env)
    end, taken, stopped = time.monotonic() + args.timeout, 0, False
    try:
        while time.monotonic() < end and proc.poll() is None and not stopped:
            time.sleep(0.5)
            log = text()
            stopped = "async writer: stopped:" in log
            if log.count("map tour: ready") > 1:  # a point led into the neighbour map: this map's tour is over
                break
            points = len(re.findall(r"map tour: point \d+/\d+ measuring", log))
            if args.shots and points > taken and not stopped:
                shot(proc.pid, run / f"point{points:02}.png")
                taken = points
    finally:
        if proc.poll() is None:
            os.killpg(proc.pid, signal.SIGTERM)
            try:
                proc.wait(5)
            except subprocess.TimeoutExpired:
                os.killpg(proc.pid, signal.SIGKILL)
    shutil.copytree(logs, run / "logs")
    for name in ("xdg-cache", "xdg-data"):  # gigabytes of copied system files and shader cache
        shutil.rmtree(run / name, ignore_errors=True)
    done = stopped and "map tour: finished" in text_of(run / "logs")
    print(args.map, "finished" if done else "NOT finished")
    return 0 if done else 1


def text_of(logs: Path) -> str:
    return "".join(p.read_text(errors="replace") for p in sorted(logs.rglob("ds3ds.log")))


if __name__ == "__main__":
    sys.exit(main())
