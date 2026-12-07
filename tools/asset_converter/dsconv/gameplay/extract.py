"""Extract the Undead Asylum gameplay datasets.

    python -m dsconv.gameplay.extract --game-dir <DSR install> [--out DIR] [--local-out DIR] [--check]

Writes to --out (default data/gameplay/asylum, committed): progression, oscar, enemies, items, bonfires,
asylum_demon_events and level_exit (.json) - ids, numbers, positions and provenance, no game text.

Writes to --local-out (default assets/generated/gameplay_data, git-ignored), for the developer's
own reading only: the text of every referenced FMG id, the conversations with their lines, the
decompiled event and talk scripts, and the validator report.

--check regenerates in memory and compares with the files in --out (exit 1 on a difference) and
validates the progression graph (exit 1 on a validator error).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

from . import LABELS, SCHEMA
from . import asylum as A
from . import asylum_progression as P
from . import validate as V
from .sources import tool_versions

DATASETS = {
    "progression": P.build_progression,
    "oscar": A.build_oscar,
    "enemies": A.build_enemies,
    "items": A.build_items,
    "bonfires": A.build_bonfires,
    "asylum_demon_events": A.build_boss,
    "level_exit": A.build_exit,
}
REPO = Path(__file__).resolve().parents[4]
GAME_EXE = "DarkSoulsRemastered.exe"


def dump(data) -> str:
    return json.dumps(data, indent=1, ensure_ascii=False) + "\n"


def localize(data, table: dict):
    """Replace strings with non-ASCII characters (Japanese developer names of MSB entries) by
    `local:<hash>`; `table` collects the originals for the local output."""
    if isinstance(data, dict):
        return {k: localize(v, table) for k, v in data.items()}
    if isinstance(data, list):
        return [localize(v, table) for v in data]
    if isinstance(data, str) and not data.isascii():
        token = "local:" + hashlib.sha1(data.encode("utf-8")).hexdigest()[:10]
        table[token] = data
        return token
    return data


def build_all(ctx: A.Context, local_strings: dict | None = None) -> dict[str, dict]:
    ctx.src.path(GAME_EXE)                      # identifies the game revision in the manifest
    bodies = {name: fn(ctx) for name, fn in DATASETS.items()}
    manifest = ctx.src.manifest()
    out = {}
    for name, body in bodies.items():
        out[name] = localize(json.loads(json.dumps({
            "schema": SCHEMA, "dataset": name, "map": A.MAP,
            "generator": tool_versions(), "sources": manifest,
            "text_policy": A.TEXT_POLICY, "labels": list(LABELS), "rules": A.RULES,
            **body})), local_strings if local_strings is not None else {})
    return out


def text_refs(data, out=None) -> set[tuple[str, int]]:
    out = set() if out is None else out
    if isinstance(data, dict):
        if {"fmg", "id"} <= data.keys() and isinstance(data["id"], int):
            out.add((data["fmg"], data["id"]))
        for v in data.values():
            text_refs(v, out)
    elif isinstance(data, list):
        for v in data:
            text_refs(v, out)
    return out


def write_local(ctx: A.Context, datasets: dict, report: dict, root: Path, local_strings: dict) -> list[Path]:
    """Text and decompiled scripts for local reading; never committed (assets/generated/)."""
    d = root / A.MAP
    (d / "scripts").mkdir(parents=True, exist_ok=True)
    (d / "talk").mkdir(parents=True, exist_ok=True)
    refs = set()
    for data in datasets.values():
        text_refs(data, refs)
    text: dict[str, dict[str, str | None]] = {}
    for table, tid in sorted(refs):
        text.setdefault(table, {})[str(tid)] = ctx.name(table, tid)
    written = [d / "text.json", d / "validation.json", d / "conversations.txt"]
    labels = {f"t{tid}": {str(sid): c.args["message"] for sid, c in t.commands("DebugEvent")}
              for tid, t in sorted(ctx.talk.items())}
    (d / "text.json").write_text(dump({"fmg": text, "local_strings": dict(sorted(local_strings.items())),
                                       "talk_debug_labels": labels}), encoding="utf-8")
    (d / "validation.json").write_text(dump(report), encoding="utf-8")
    lines = []
    for conv in datasets["oscar"]["talk"]["conversations"]:
        lines.append(f"t{A.OSCAR_TALK} state {conv['state']}  TalkParam {conv['talk_param']}"
                     + ("" if conv["exists"] else "  (row missing)"))
        for r in conv["rows"]:
            lines.append(f"  {r['row']}  msg {r['msg']['id']}: {ctx.name('Conversation', r['msg']['id'])}")
    (d / "conversations.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")
    for script in (ctx.ev, ctx.common):
        p = d / "scripts" / f"{script.name}.evs.py"
        p.write_text(script.evs, encoding="utf-8")
        written.append(p)
    for tid, t in sorted(ctx.talk.items()):
        p = d / "talk" / f"t{tid}.esp.py"
        p.write_text(t.esp, encoding="utf-8")
        written.append(p)
    (d / "README.txt").write_text(
        "Local output of dsconv.gameplay.extract: game text and decompiled scripts from your own Dark Souls\n"
        "Remastered files. Do not commit or redistribute (the repository ignores assets/generated/).\n",
        encoding="utf-8")
    return written


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--game-dir", type=Path, default=REPO / "content" / "Dark Souls Remastered")
    ap.add_argument("--out", type=Path, default=REPO / "data" / "gameplay" / "asylum")
    ap.add_argument("--local-out", type=Path, default=REPO / "assets" / "generated" / "gameplay_data")
    ap.add_argument("--no-local", action="store_true", help="do not write the local text / script output")
    ap.add_argument("--check", action="store_true", help="compare with --out instead of writing it")
    args = ap.parse_args(argv)
    ctx = A.Context.load(args.game_dir)
    local_strings: dict = {}
    datasets = build_all(ctx, local_strings)
    report = V.validate(datasets["progression"])
    status = 0
    for name, data in datasets.items():
        path = args.out / f"{name}.json"
        if args.check:
            if not path.is_file() or path.read_text(encoding="utf-8") != dump(data):
                print(f"DIFFERS {path}")
                status = 1
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(dump(data), encoding="utf-8")
            print(f"wrote {path}")
    if not args.no_local and not args.check:
        for p in write_local(ctx, datasets, report, args.local_out, local_strings):
            print(f"wrote {p} (local only)")
    s = report["stats"]
    print(f"validator: {len(report['errors'])} errors, {len(report['warnings'])} warnings, "
          f"{s.get('states')} states, {s.get('dead_end_states')} dead-end states")
    for e in report["errors"]:
        print(f"  ERROR {e['code']}: {e['message']}")
    return 1 if report["errors"] else status


if __name__ == "__main__":
    sys.exit(main())
