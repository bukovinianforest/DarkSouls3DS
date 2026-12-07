"""Build a compact runtime bank for Oscar's source FMG conversations.

The binary is generated from the local DSR installation and deliberately keeps dialogue text out
of tracked source/data files. The runtime only receives the lines referenced by Oscar's TalkParam
rows in the already source-derived `oscar.json` dataset.
"""
from __future__ import annotations

import argparse
import json
import struct
from pathlib import Path

from .sources import Sources, fmg_tables

MAGIC = b"ODLG"
VERSION = 1
HEADER = struct.Struct("<4sHHII")  # magic, version, records, payload bytes, FNV-1a
RECORD = struct.Struct("<HIIIH")   # talk state, TalkParam row, FMG id, voice id, UTF-8 bytes
MAX_RECORDS = 64
MAX_TEXT_BYTES = 512


def fnv1a(data: bytes) -> int:
    h = 2166136261
    for byte in data:
        h = ((h ^ byte) * 16777619) & 0xFFFFFFFF
    return h


def encode(dataset: dict, conversation_text: dict[int, str], event_text: dict[int, str] | None = None) -> bytes:
    records = []
    for conv in sorted(dataset["talk"]["conversations"], key=lambda x: (x["state"], x["talk_param"])):
        if not conv["exists"]:
            continue
        for row in conv["rows"]:
            msg_id = int(row["msg"]["id"])
            text = conversation_text.get(msg_id)
            if text is None:
                raise ValueError(f"Oscar talk state {conv['state']} references missing Conversation FMG {msg_id}")
            raw = text.encode("utf-8")
            if not raw or len(raw) > MAX_TEXT_BYTES or b"\0" in raw:
                raise ValueError(f"Oscar Conversation FMG {msg_id} has invalid text length/content")
            records.append((int(conv["state"]), int(row["row"]), msg_id, int(row["voice_id"]), raw))
    # State 20 opens the original generic dialog from Event_text[10020040]. It is not a TalkParam
    # line, so store it as a state-scoped prompt with talk_param=0 and no voice binding.
    for dialog in dataset["talk"].get("generic_dialogs", []):
        msg_id = int(dialog["text"]["id"])
        if msg_id != 10020040:
            continue
        text = (event_text or {}).get(msg_id)
        if text is None:
            raise ValueError(f"Oscar generic dialog references missing Event_text FMG {msg_id}")
        raw = text.encode("utf-8")
        if not raw or len(raw) > MAX_TEXT_BYTES or b"\0" in raw:
            raise ValueError(f"Oscar Event_text FMG {msg_id} has invalid text length/content")
        records.append((int(dialog["state"]), 0, msg_id, 0, raw))
    records.sort(key=lambda r: (r[0], r[1]))
    if not records or len(records) > MAX_RECORDS:
        raise ValueError(f"Oscar dialogue record count out of bounds: {len(records)}")
    payload = bytearray()
    for state, row_id, msg_id, voice_id, raw in records:
        payload += RECORD.pack(state, row_id, msg_id, voice_id, len(raw))
        payload += raw
    return HEADER.pack(MAGIC, VERSION, len(records), len(payload), fnv1a(payload)) + payload


def convert(game_dir: Path, dataset_path: Path, out_path: Path) -> None:
    dataset = json.loads(dataset_path.read_text(encoding="utf-8"))
    source = Sources.open(game_dir)
    tables, _ = fmg_tables(source)
    text = tables.get("Conversation", {})
    events = tables.get("Event_text", {})
    blob = encode(dataset, {int(k): v for k, v in text.items()}, {int(k): v for k, v in events.items()})
    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(blob)


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    repo = Path(__file__).resolve().parents[4]
    ap.add_argument("--game-dir", type=Path, default=repo / "content" / "Dark Souls Remastered")
    ap.add_argument("--dataset", type=Path, default=repo / "data" / "gameplay" / "asylum" / "oscar.json")
    ap.add_argument("--out", type=Path, required=True)
    args = ap.parse_args(argv)
    convert(args.game_dir, args.dataset, args.out)
    print(f"wrote {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
