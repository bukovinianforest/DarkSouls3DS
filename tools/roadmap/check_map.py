"""Checks converted maps in one command: frames and memory of a tour through the whole map, and what is still missing.

    python tools/roadmap/check_map.py --game-dir <DSR> --bundle <folder holding maps/> --out <dir> [--maps m10_00_00_00]
        --walker build/runtime-tests/roadmap_walk --cxi <cxi> --profile <Azahar run folder> [--points 24] [--jobs 3]

For each map the host walker spreads points over everything a character can stand on (tour.txt, written into the
map's bundle folder), azahar_tour.py plays them in the ordinary game with enemies, and the profile is split by point.
Without --cxi the last tour in --out is read again. The second half is static: what the original map holds (events,
treasures, enemies, bosses, talkers) against what the port has. Results: summary.json, summary.md, events.md (the
script's events the port does not run yet, and the command that stops each) and one contact sheet per map; they hold
ids, counts and times only. --logs reads those events from game logs named <map>.log instead of the tours. Azahar
times compare maps and builds; only a console run proves a frame rate. Exit 1 = a map did not finish its tour;
"left the map" = a point lies behind a map transition, and the points before it are measured.
"""
from __future__ import annotations

import argparse
import csv
import json
import re
import subprocess
import sys
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
FRAME = 34.5  # ms: a 30 FPS frame plus timer noise
WHOLE = 0.98  # of the cells in view, drawn over a point's turn: less leaves holes, and a picture with holes is quick
MEASURING = 2  # MapTour::Phase
PHASES = ("update_ms", "anim_ms", "ai_ms", "submit_ms", "stream_ms", "gpu_ms")


def percentile(values: list[float], p: float) -> float:
    s = sorted(values)
    k = (len(s) - 1) * p / 100
    low = int(k)
    return s[low] + (s[min(low + 1, len(s) - 1)] - s[low]) * (k - low)


def points(profile: Path, log: str) -> list[dict]:
    """One row per tour point: frame percentiles and phase medians of its measured frames."""
    frames: dict[int, list[dict]] = {}
    waking: dict[int, float] = {}
    with profile.open() as f:
        for row in csv.DictReader(f):
            if None in row.values() or not row["point"].isdigit() or int(row["point"]) == 0:
                continue  # a line cut by a stopped emulator, or before the tour
            n = int(row["point"])
            if int(row["phase"]) == MEASURING:
                frames.setdefault(n, []).append(row)
            else:
                waking[n] = max(waking.get(n, 0), float(row["frame_ms"]))
    where = {int(m[1]): m for m in re.finditer(
        r"map tour: point (\d+)/\d+ measuring at=(\S+) moved=(\S+) grounded=(\d) settle_s=(\S+)", log)}
    dead = {int(n) for n in re.findall(r"map tour: point (\d+) player died", log)}
    out = []
    for n, rows in sorted(frames.items()):
        column = lambda key: [float(r[key]) for r in rows]
        ms = column("frame_ms")
        at = where.get(n)
        # A profile from before 25 December 2026 does not tell.
        drawn = [int(r["resident_cells"]) / max(1, int(r["visible_cells"])) if int(r["visible_cells"]) else 1.0
                 for r in rows if r.get("visible_cells") is not None]
        out.append(dict(point=n, at=at[2] if at else "", moved=float(at[3]) if at else None,
                        settle_s=float(at[5]) if at else None, died=n in dead, frames=len(ms),
                        mean=round(sum(ms) / len(ms), 1), p50=round(percentile(ms, 50), 1), p95=round(percentile(ms, 95), 1), max=round(max(ms), 1),
                        arrival_max=round(waking.get(n, 0), 1), characters=max(map(int, column("chars_visible"))),
                        linear_free_kb=int(min(column("linear_free_kb"))),
                        drawn=round(sum(drawn) / len(drawn), 3) if drawn else None,
                        **{key: round(percentile(column(key), 50), 1) for key in PHASES}))
    return out


def script(text: str) -> dict:
    """The map's event script as the runtime judged it: starts, and the ones left out by the command that stops them."""
    total = re.search(r"event script: map=\d+ events=\d+ starts=(\d+) refused=(\d+) partial=(\d+)", text)
    if not total:
        return {}
    stopped = {}
    for event, slot, why, kind in re.findall(
            r"event script: event=(\d+) slot=(-?\d+) (instruction|entity) line=\d+ kind=(\d+\[\d+\])", text):
        stopped.setdefault(kind if why == "instruction" else f"{kind} entity", {}).setdefault(int(event), set()).add(int(slot))
    return dict(event_starts=int(total[1]), starts_left_out=int(total[2]), starts_in_part=int(total[3]),
                left_out={kind: {e: len(s) for e, s in sorted(events.items())} for kind, events in sorted(stopped.items())})


def tour(folder: Path) -> dict:
    """The dynamic half of one map's row."""
    logs = sorted((folder / "logs").rglob("ds3ds.log")) if folder.exists() else []
    if not logs:
        return {"tour": "no run"}
    # A point behind a map transition loads the neighbour, whose log and point numbers are not this map's.
    text, *neighbour = re.split(r"(?m)^(?=scene: )", logs[-1].read_text(errors="replace"))
    text, neighbour = text + "".join(neighbour[:1]), neighbour[1:]
    profile = next(iter(sorted(logs[-1].parent.glob("profile_*.csv"))), None)
    rows = points(profile, text) if profile else []
    planned = re.search(r"map tour: ready points=(\d+)", text)
    row = {"tour": "left the map" if neighbour else "finished" if "map tour: finished" in text else "stopped early",
           "planned": int(planned[1]) if planned else 0, "points": rows,
           "out_of_memory": len(re.findall(r"out of memory", text, re.I)),
           "exceptions": len(re.findall(r"exception", text, re.I)), **script(text)}
    placed = re.search(r"map encounters: placed=(\d+) actors=(\d+) controllers=(\d+)", text)
    if placed:
        row.update(enemies_running=int(placed[2]), enemies_with_ai=int(placed[3]))
    if rows:
        # By the mean: with half of the frames in time the median says 33 ms while the game runs at 24 frames a second.
        worst = max(rows, key=lambda r: (r["mean"], r["p95"]))
        row.update(full_speed=sum(r["mean"] <= FRAME and (r["drawn"] is None or r["drawn"] >= WHOLE) for r in rows),
                   holes=sum(r["drawn"] is not None and r["drawn"] < WHOLE for r in rows),
                   drawn_least=min((r["drawn"] for r in rows if r["drawn"] is not None), default="-"), median=round(percentile([r["mean"] for r in rows], 50), 1),
                   worst=worst["mean"], worst_at=worst["at"], longest=max(r["max"] for r in rows),
                   longest_arrival=max(r["arrival_max"] for r in rows),
                   linear_free_kb=min(r["linear_free_kb"] for r in rows), fell=sum((r["moved"] or 0) > 3 for r in rows),
                   died=sum(r["died"] for r in rows))
    return row


def sheet(folder: Path, out: Path, rows: list[dict]) -> None:
    from PIL import Image, ImageDraw
    measured = {r["point"] for r in rows}
    shots = [p for p in sorted(folder.glob("point*.png")) if int(p.stem[5:]) in measured]
    if not shots:
        return
    page = Image.new("RGB", (6 * 340, -(-len(shots) // 6) * 222))
    times = {r["point"]: r for r in rows}
    for i, path in enumerate(shots):
        with Image.open(path) as image:  # the top screen: under the menu bar, the upper half of the window
            w, h = image.size
            top = image.crop((0, h * 22 // 860, w, h * 430 // 860)).resize((340, 204))
        x, y = i % 6 * 340, i // 6 * 222
        page.paste(top, (x, y))
        r = times.get(int(path.stem[5:]), {})
        ImageDraw.Draw(page).text((x + 4, y + 206), f"{path.stem[5:]}  {r.get('mean', '-')} ms  {r.get('at', '')}", "white")
    page.save(out)


def item_file(path: Path) -> dict[str, set[int]]:
    """Item ids the port can name, from the converted catalogue of the bundle (dsconv.gameplay.item_catalog)."""
    from dsconv import formats as F
    rows = F.read_container(path.read_bytes(), F.ITEM_MAGIC, F.ITEM_VERSION).section("ITEM", F.ITEM_ROW)
    kinds = ("goods", "weapon", "protector", "accessory")
    out = {kind: {r[0] & 0x0FFFFFFF for r in rows if r[0] >> 28 == i} for i, kind in enumerate(kinds)}
    for kind in ("weapon", "protector"):  # an improved piece is named by its unimproved row
        out[kind] = {ident + n for ident in out[kind] for n in range(1000)}
    return out


def catalogue(text: str) -> dict[str, set[int]]:
    """Item ids a bundle without a catalogue can name, from the hand-written rows of ui_catalog.cpp."""
    out = {kind: {int(i) for i in re.findall(r"\{\{ItemSpace::%s, *(\d+)\}" % space, text)}
           for kind, space in (("weapon", "Weapon"), ("protector", "Armor"), ("accessory", "Ring"))}
    out["goods"] = {int(i) for i in re.findall(r"\{goods\((\d+)\)", text)}
    return out


class Original:
    """What the original map holds, against what the port has."""

    def __init__(self, game: Path, bundle: Path):
        sys.path.insert(0, str(ROOT / "tools" / "asset_converter"))
        from dsconv.gameparam import scan_gameparam
        self.game, self.tables = game, scan_gameparam(game)[0]
        items = bundle / "items" / "catalog.dsi"
        self.known = item_file(items) if items.is_file() else catalogue((ROOT / "src/ui/ui_catalog.cpp").read_text())

    def row(self, map_id: str) -> dict:
        from dsconv.gamedir import map_file
        from dsconv.gameplay.item_data import lot_chain, read_lot
        from soulstruct.darksouls1r.events import EMEVD
        from soulstruct.darksouls1r.maps import MSB
        out = {}
        script = self.game / "event" / f"{map_id}.emevd.dcx"
        if script.exists():
            events = EMEVD.from_path(script).events
            events = list(events.values() if isinstance(events, dict) else events)
            commands = Counter(f"{i.category}[{i.index}]" for e in events for i in e.instructions)
            out.update(events=len(events), event_commands=len(commands), commands=dict(commands.most_common()))
        msb = MSB.from_path(self.game / map_file(map_id))
        npc = self.tables["NpcParam"].rows
        items = {}
        for treasure in msb.treasures:
            for n in range(1, 6):
                first = getattr(treasure, f"item_lot_{n}", -1)
                for lot in lot_chain(self.tables, first) if first and first > 0 else ():
                    for slot in read_lot(self.tables, lot).slots:
                        if slot.category in self.known and slot.item_id > 0:
                            items.setdefault(slot.category, set()).add(slot.item_id)
        missing = {kind: sorted(ids - self.known[kind]) for kind, ids in items.items()}
        out.update(treasures=len(msb.treasures), treasure_items=sum(map(len, items.values())),
                   unknown_items=sum(map(len, missing.values())), unknown_item_ids={k: v for k, v in missing.items() if v},
                   talkers=sum(int(getattr(c, "talk_id", 0) or 0) > 0 for c in msb.characters),
                   bosses=sorted({c.model.name for c in msb.characters
                                  if c.character_id in npc and int(npc[c.character_id]["npcType"]) == 1}))
        return out


def markdown(rows: list[dict]) -> str:
    keys = ("map", "tour", "full_speed", "holes", "drawn_least", "median", "worst", "worst_at", "longest", "longest_arrival", "linear_free_kb",
            "fell", "died", "out_of_memory", "exceptions", "enemies_running", "enemies_with_ai", "events",
            "event_commands", "event_starts", "starts_left_out", "treasures", "treasure_items", "unknown_items", "talkers", "bosses")
    lines = ["| " + " | ".join(keys) + " |", "|" + "---|" * len(keys)]
    for r in rows:
        r = dict(r, full_speed=f"{r['full_speed']}/{r['planned']}" if "full_speed" in r else "-",
                 bosses=" ".join(r.get("bosses", ())))
        lines.append("| " + " | ".join(str(r.get(k, "-")) for k in keys) + " |")
    return "\n".join(lines) + "\n"


def left_out(rows: list[dict]) -> str:
    """Which events of each map do not run: by the first command (or missing actor or object) that stops them."""
    from dsconv import emevd  # noqa: F401  (Original put the converter on the path)
    from soulstruct.darksouls1r.events.emevd.emedf import EMEDF
    lines = ["# Events the port leaves out", "", "`entity`: the command runs, but the actor, object or region it names is not "
             "in the converted map. A number after x: how many starts of the event."]
    for r in rows:
        if "left_out" not in r:
            continue
        lines += ["", f"## {r['map']}: {r['starts_left_out']} of {r['event_starts']} starts", "",
                  "| command | name | events |", "|---|---|---|"]
        for kind, events in sorted(r["left_out"].items(), key=lambda k: -sum(k[1].values())):
            category, index = (int(v) for v in re.match(r"(\d+)\[(\d+)\]", kind).groups())
            name = EMEDF.get((category, index), {}).get("alias", "?")
            named = ", ".join(str(e) + (f" x{n}" if n > 1 else "") for e, n in events.items())
            lines.append(f"| {kind} | {name} | {named} |")
    return "\n".join(lines) + "\n"


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    for name in ("game-dir", "bundle", "out"):
        ap.add_argument("--" + name, required=True, type=Path)
    ap.add_argument("--maps", nargs="*")
    ap.add_argument("--walker", type=Path, default=ROOT / "build/runtime-tests/roadmap_walk")
    ap.add_argument("--cxi", type=Path)
    ap.add_argument("--profile", type=Path)
    ap.add_argument("--azahar")
    ap.add_argument("--logs", type=Path)
    ap.add_argument("--points", type=int, default=24)
    ap.add_argument("--seconds", type=float, default=6)
    ap.add_argument("--jobs", type=int, default=3, help="emulators at the same time; more than 3 distorts the times")
    args = ap.parse_args(argv)
    if args.cxi and not args.profile:
        ap.error("--cxi needs --profile")
    maps = args.maps or sorted(p.name for p in (args.bundle / "maps").iterdir() if (p / "scene.dsm").exists())
    args.out.mkdir(parents=True, exist_ok=True)

    def play(map_id: str) -> None:
        folder = args.out / "tours" / map_id
        if folder.exists():
            folder.rename(folder.with_name(f"{map_id}.{int(folder.stat().st_mtime)}"))  # keep the earlier run
        picked = subprocess.run([str(args.walker), str(args.bundle / "maps" / map_id),
                                 str(args.bundle / "maps" / map_id / "tour.txt"), str(args.points)],
                                capture_output=True, text=True)
        if picked.returncode:
            print(map_id, picked.stdout.strip(), file=sys.stderr)
            return
        subprocess.run(["xvfb-run", "-a", "-s", "-screen 0 1280x1024x24", sys.executable,
                        str(ROOT / "tools/roadmap/azahar_tour.py"), "--map", map_id, "--cxi", str(args.cxi), "--bundle",
                        str(args.bundle), "--profile", str(args.profile), "--out", str(folder), "--seconds",
                        str(args.seconds), "--shots", *(("--azahar", args.azahar) if args.azahar else ())])

    if args.cxi:
        with ThreadPoolExecutor(args.jobs) as pool:
            list(pool.map(play, maps))
    original = Original(args.game_dir, args.bundle)
    summary = args.out / "summary.json"
    done = {r["map"]: r for r in (json.loads(summary.read_text()) if summary.exists() else [])}
    new = []
    for map_id in maps:
        folder = args.out / "tours" / map_id
        row = {"map": map_id, **tour(folder), **original.row(map_id)}
        if args.logs and (args.logs / f"{map_id}.log").exists():
            row.update(script((args.logs / f"{map_id}.log").read_text(errors="replace")))
        sheet(folder, args.out / f"{map_id}.png", row.get("points", []))
        done[map_id] = row
        new.append(row)
    summary.write_text(json.dumps([done[m] for m in sorted(done)], indent=1) + "\n")
    (args.out / "summary.md").write_text(markdown([done[m] for m in sorted(done)]))
    (args.out / "events.md").write_text(left_out([done[m] for m in sorted(done)]))
    print(markdown(new))
    return int(any(r["tour"] != "finished" for r in new))


if __name__ == "__main__":
    sys.exit(main())
