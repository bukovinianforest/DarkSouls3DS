"""Synthetic inputs for the roadmap coverage tools (no game data, no research database)."""
from pathlib import Path
import struct
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tools" / "asset_converter")]

from dsconv import formats as F  # noqa: E402


def write_dsa(path: Path, clips=(0,), instances=(), attacks=(), sounds=(), parent=-1, model=b"c2540") -> Path:
    """One-bone DSA1: `clips` ids (one key each), INST (part, entity), ATK1 (judge, behavior, ref_type, hits),
    PlaySound 128 events (type, id) on the first clip."""
    path.parent.mkdir(parents=True, exist_ok=True)
    w = F.ContainerWriter(F.CHAR_MAGIC, F.CHAR_VERSION)
    w.add_section("INFO", F.CHAR_INFO.pack(model, 1, 1, *([0.0] * 13), *([0] * 5)), 1)
    w.add_section("BONE", F.CHAR_BONE.pack(parent, 0, *([0.0] * 15), 0.0, 0.0, 0.0, 1.0, b"root"), 1)
    for tag in ("TEXT", "MATL", "SBAT", "VDAT"):
        w.add_section(tag, b"", 0)
    w.add_section("KEYS", F.ANIM_KEY.pack(0, 0, 0, 32767, 0, 0, 0, 0), 1)
    events = [F.TAE_EVENT.pack(128, 0.0, 0.1, 8, 0, struct.pack("<ii", t, i).ljust(16, b"\0")) for t, i in sounds]
    w.add_section("ANIM", b"".join(F.CHAR_ANIM.pack(c, 1, 0, 30.0, 1 / 30, 1.0, 0, 0, len(events) if k == 0 else 0, b"t")
                                   for k, c in enumerate(clips)), len(clips))
    w.add_section("EVNT", b"".join(events), len(events))
    w.add_section("INST", b"".join(F.CHAR_INSTANCE.pack(p.encode(), 0, 0, 0, 0, 0, 0, 0, 0, e, 0) for p, e in instances),
                  len(instances))
    if attacks:
        w.add_section("ATK1", b"".join(F.CHAR_ATTACK.pack(j, b, 0, rt, h, 0, 0, 0, 0, 0, *([0, 0, 0.0, 0] * 4))
                                       for j, b, rt, h in attacks), len(attacks))
    path.write_bytes(w.build())
    return path
