"""How long the player's clips take to blend in: `src/gameplay/character/blend_source_tables.h` from the owner's local game.

TAE event 16 ("Blend" in the community's event list) starts with a clip and ends when the pose is the clip's own. The
converted characters do not hold the event, so the lengths are a table of the program: whole frames of 1/30 s, only
the clips that differ from the usual six.

    python -m dsconv.gameplay.player_blend --game-dir <game> [--output src/gameplay/character/blend_source_tables.h]
"""
from __future__ import annotations

import argparse
import re
from pathlib import Path

BLEND = 16
USUAL = 6                   # frames; 0.2 s


def blends(taes: dict[int, dict[int, list]]) -> dict[int, int]:
    """Clip id -> frames, for the clips with the event. `taes`: motion group -> character.parse_tae_ds1."""
    out = {}
    for group, clips in taes.items():
        for local, events in clips.items():
            event = next((e for e in events if e.type == BLEND), None)
            if event is None:
                continue
            frames = round(event.end * 30)
            if event.start != 0 or not 0 < frames < 256:
                raise ValueError(f"a{group:02d}_{local:04d}: blend {event.start}..{event.end}")
            out[group * 10000 + local] = frames
    return out


def rows(frames: dict[int, int]) -> list[tuple[int, int]]:
    return [(clip, n) for clip, n in sorted(frames.items()) if n != USUAL]


def render(table) -> str:
    lines = ["// Generated from local DSR by dsconv.gameplay.player_blend.", "#pragma once", "#include <cstdint>",
             "namespace ds::gameplay::blend_source {",
             "// TAE event 16 of the player's clips: 1/30 s until the pose is the clip's own. A clip that is not here takes kUsual.",
             "struct Blend { uint32_t clip:24, frames:8; };", f"inline constexpr unsigned kUsual={USUAL};",
             "inline constexpr Blend kBlends[] = {"]
    for i in range(0, len(table), 8):
        lines.append("    " + "".join(f"{{{clip},{n}}}," for clip, n in table[i:i + 8]))
    return "\n".join(lines + ["};", "}  // namespace ds::gameplay::blend_source", ""])


def player_taes(game: Path) -> dict[int, dict[int, list]]:
    from soulstruct.containers import Binder

    from ..character import parse_tae_ds1
    out = {}
    for path in sorted((game / "chr").glob("c0000*.anibnd.dcx")):
        for entry in Binder.from_path(path).entries:
            name = re.fullmatch(r"a(\d+)\.tae", entry.name.replace("\\", "/").rsplit("/", 1)[-1].lower())
            if name:
                out[int(name.group(1))] = parse_tae_ds1(bytes(entry.data))
    return out


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="blend times of the player's clips")
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--output", type=Path,
                    default=Path(__file__).resolve().parents[4] / "src/gameplay/character/blend_source_tables.h")
    args = ap.parse_args(argv)
    table = rows(blends(player_taes(args.game_dir)))
    args.output.write_text(render(table))
    print(args.output, len(table), "clips")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
