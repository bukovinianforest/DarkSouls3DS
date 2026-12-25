"""Move the player's files that the maps have in common into one folder of the card.

    python -m dsconv.shared_player <data root> [--check]

Before: every maps/<map>/chars/c0000 folder holds the whole player (c0000*.dsa, wp_aNN.dsa, ar_<id>.dsa and
their textures). After: <data root>/chars/c0000 holds them once, and a map's folder keeps only what differs
there: its action pack wp_a99.dsa, or a c0000 with clips only that map plays (m10_01, the Parish lever). The
runtime looks in the map's folder first (src/runtime/player_files.h), so both layouts work.

A file is shared when more than half of the maps that have it hold the same bytes; no file is ever changed.
--check only reports. Running it again changes nothing.
"""
import argparse
import hashlib
import json
from collections import Counter
from pathlib import Path

PLAYER = "chars/c0000"
PER_MAP = ("wp_a99.dsa",)     # the map's own action pack: never shared, whatever its bytes


def _digest(path: Path, known: dict) -> str:
    """SHA-256 of a file; hard links of one file are read once."""
    st = path.stat()
    key = (st.st_dev, st.st_ino, st.st_size)
    if key not in known:
        with path.open("rb") as f:
            known[key] = hashlib.file_digest(f, "sha256").hexdigest()
    return known[key]


def plan(root: Path) -> tuple[dict[str, Path], list[Path], list[Path]]:
    """({name: the file to share}, the per-map copies to remove, the per-map files that stay)."""
    known: dict = {}
    shared_dir = root / PLAYER
    by_name: dict[str, list[Path]] = {}
    for folder in sorted((root / "maps").glob(f"*/{PLAYER}")):
        for path in sorted(p for p in folder.iterdir() if p.is_file()):
            by_name.setdefault(path.name, []).append(path)
    share, remove, keep = {}, [], []
    for name, paths in sorted(by_name.items()):
        present = shared_dir / name
        if name in PER_MAP:
            keep += paths
            continue
        if present.is_file():
            digest = _digest(present, known)
        else:
            digest, count = Counter(_digest(p, known) for p in paths).most_common(1)[0]
            if count * 2 <= len(paths):
                keep += paths
                continue
            share[name] = next(p for p in paths if _digest(p, known) == digest)
        for path in paths:
            (remove if _digest(path, known) == digest else keep).append(path)
    return share, remove, keep


def apply(root: Path) -> dict:
    share, remove, keep = plan(root)
    folder = root / PLAYER
    folder.mkdir(parents=True, exist_ok=True)
    for name, path in share.items():
        (folder / name).hardlink_to(path)
    for path in remove:
        path.unlink()
    for parent in sorted({p.parent for p in remove}):
        if not any(parent.iterdir()):
            parent.rmdir()
    return report(root, share, remove, keep)


def report(root: Path, share, remove, keep) -> dict:
    return {"shared": len(share), "removed": len(remove), "per_map": sorted(p.relative_to(root).as_posix() for p in keep)}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("root", type=Path)
    parser.add_argument("--check", action="store_true", help="report only")
    args = parser.parse_args()
    if not (args.root / "maps").is_dir():
        parser.error(f"{args.root}: no maps folder")
    print(json.dumps(report(args.root, *plan(args.root)) if args.check else apply(args.root), indent=1))


if __name__ == "__main__":
    main()
