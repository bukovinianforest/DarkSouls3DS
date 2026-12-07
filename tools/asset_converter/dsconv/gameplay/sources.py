"""The game files a dataset is made from, their identity, and the text tables.

Every file read goes through `Sources.path`, which records its SHA-256; the datasets list them, so a
dataset can be traced to the exact files (and a changed install shows up as a different hash).
"""
from __future__ import annotations

import hashlib
import sys
from dataclasses import dataclass, field
from pathlib import Path

from ..gamedir import detect_game

GENERATOR = "dsconv.gameplay"
GENERATOR_VERSION = 1

# FMG tables by name. DSR's msgbnd holds each table twice (base ids < 100, patch ids >= 100); this
# install's copies are identical (`fmg_tables` checks it), so the base entry is used.
FMG_BINDERS = {"item": "msg/ENGLISH/item.msgbnd.dcx", "menu": "msg/ENGLISH/menu.msgbnd.dcx"}


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


@dataclass
class Sources:
    root: Path
    used: dict[str, str] = field(default_factory=dict)  # path relative to the game root -> SHA-256

    @classmethod
    def open(cls, game_dir: Path) -> "Sources":
        game = detect_game(Path(game_dir))
        if game.edition != "DSR" or not game.unpacked:
            raise ValueError("gameplay data needs an unpacked Dark Souls Remastered install")
        return cls(game.root)

    def path(self, rel: str) -> Path:
        p = self.root / rel
        if not p.is_file():
            raise FileNotFoundError(f"game file missing: {rel}")
        if rel not in self.used:
            self.used[rel] = sha256(p)
        return p

    def manifest(self) -> list[dict]:
        return [{"file": k, "sha256": v} for k, v in sorted(self.used.items())]


def tool_versions() -> dict:
    from importlib.metadata import version
    return {"generator": f"{GENERATOR}/{GENERATOR_VERSION}", "soulstruct": version("soulstruct"),
            "python": f"{sys.version_info.major}.{sys.version_info.minor}"}


def binder_entry_name(entry) -> str:
    """Entry file name; DSR binders store Windows paths, which `Path` does not split on Linux."""
    return entry.path.replace("\\", "/").rsplit("/", 1)[-1]


def fmg_tables(src: Sources) -> tuple[dict[str, dict[int, str]], dict]:
    """{table name: {id: text}} from the English item and menu binders, plus a report."""
    from soulstruct.containers import Binder
    from soulstruct.darksouls1r.text.fmg import FMG
    tables: dict[str, dict[int, str]] = {}
    patch: dict[str, dict[int, str]] = {}
    for rel in FMG_BINDERS.values():
        for e in Binder.from_path(src.path(rel)).entries:
            name = binder_entry_name(e).removesuffix(".fmg").rstrip("_")
            entries = {int(k): v for k, v in dict(e.to_binary_file(FMG).entries).items()}
            (tables if e.entry_id < 100 else patch)[name] = entries
    differing = sorted(n for n, d in patch.items() if n in tables and d != tables[n])
    return tables, {"tables": sorted(tables), "patch_tables_differing_from_base": differing}
