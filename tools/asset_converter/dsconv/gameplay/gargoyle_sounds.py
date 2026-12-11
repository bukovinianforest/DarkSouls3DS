"""Bell Gargoyles sound bank (gargoyle_sounds.dsb): the cues only the Parish roof plays.

The runtime loads this bank as an overlay near the roof (it is kept out of the Burg main bank).
Provenance of the cue set:
- the TAE PlaySound cues (128/129/130) of the converted c5350 clips and, when exported, c5352 (read from the
  .dsa, `sound.tae_sounds_of`; c5350 carries (1,535000000..) cues, the c5352 tail clip 8100 its own);
- (5,535099999) and (1,888888888) and (3,130300002): ids recorded in ports/sound_banks.json, key
  "gargoyle" (EMEVD 11015170 PlaySoundEffect on the bell o1303 is the type-3 cue). The other two are also
  TAE cues once the tail cut is exported: 535099999 = c5350 clip 8000 TAE 128 at 0.0 s, frpg_c5352's only
  event (s535099999 -> c5350_cut.wav); 888888888 = c5352 clip 8100 TAE 128 at 1.433 s, which no character
  project defines: it resolves in frpg_main (c888888888 'eraserM' -> eraser.wav).
FEV lookup order: frpg_c5350, frpg_c5352, frpg_m10, frpg_main.
Sample rate: the "sample_rate" of the same record (owner 2026-12-11: 16 kHz for the whole bank, the bell
included); every other bank keeps sound.SAMPLE_RATE.
"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

from .. import sound as SD
from ..validate import validate_sound_bytes

RECORD = Path(__file__).resolve().parents[3] / "build_system" / "ports" / "sound_banks.json"
MAIN_BANK_RANGE = (535000000, 535099999)     # c5350/c5352 type-1/type-5 cues, kept out of the Burg main bank
BELL_CUE = 130300002


def record() -> dict:
    return json.loads(RECORD.read_text(encoding="utf-8"))["gargoyle"]


def gargoyle_cues(dsa_paths: list[Path]) -> set[tuple[int, int]]:
    """(type, id) TAE sound cues of the given converted .dsa files."""
    cues: set[tuple[int, int]] = set()
    for p in dsa_paths:
        cues |= SD.tae_sounds_of(Path(p).read_bytes())
    return cues


def build(game: Path, map_dir: Path, out: Path, report: Path, cache: Path | None = None) -> dict:
    rec = record()
    dsas = sorted(p for model in ("c5350", "c5352") for p in (map_dir / "chars" / model).glob("*.dsa"))
    if not any(p.parent.name == "c5350" for p in dsas):
        raise FileNotFoundError(f"no converted c5350 .dsa under {map_dir / 'chars'}")  # c5352 may be absent
    cues = gargoyle_cues(dsas) | {(int(a), int(b)) for a, b in rec["cues"]}
    out.parent.mkdir(parents=True, exist_ok=True)
    stats = SD.build_sound_bank(game / "sound", list(rec["fevs"]), cues, {1}, 0, out,
                                cache or report.parent / "gargoyle_sound_cache", sample_rate=int(rec["sample_rate"]))
    errors = validate_sound_bytes(out.read_bytes())["errors"]
    if errors:
        raise ValueError(f"gargoyle sound bank invalid: {errors}")
    result = {"bytes": out.stat().st_size, "events": stats["events"], "samples": stats["samples"],
              "cues": len(cues), "sample_rate": int(rec["sample_rate"]), "missing": stats["missing_count"]}
    report.parent.mkdir(parents=True, exist_ok=True)
    report.write_text(json.dumps(result, sort_keys=True, indent=1), encoding="utf-8")
    return result


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--game", type=Path, required=True)
    ap.add_argument("--map-dir", type=Path, required=True, help="converted m10_01_00_00 folder (chars/c5350)")
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--report", type=Path, required=True)
    a = ap.parse_args(argv)
    print(json.dumps(build(a.game, a.map_dir, a.out, a.report), sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
