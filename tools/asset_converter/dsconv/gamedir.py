"""Locate and identify a Dark Souls installation and the files that make up one map."""
from __future__ import annotations

from dataclasses import dataclass, field
from pathlib import Path

MAP_ALIASES = {
    "undead_asylum": "m18_01_00_00",
    "northern_undead_asylum": "m18_01_00_00",
    "firelink_shrine": "m10_02_00_00",
    "undead_burg": "m10_01_00_00",
}


class GameDirError(RuntimeError):
    pass


@dataclass
class MapSources:
    map_id: str                     # e.g. m18_01_00_00
    area: str                       # e.g. m18
    map_dir: Path                   # map/m18_01_00_00
    msb: Path
    flvers: dict[str, Path]         # model stem (m0000B1) -> path
    tpf_binders: list[Path]         # map/m18/m18_000N.tpfbhd (bdt alongside)
    loose_tpfs: list[Path]          # map/m18/m18_9999.tpf.dcx
    env_binder: Path | None         # map/m18/GI_EnvM_m18.tpfbhd
    hkx_hi: Path | None
    hkx_lo: Path | None
    nvmbnd: Path | None
    obj_dir: Path
    chr_dir: Path
    missing: list[str] = field(default_factory=list)

    def all_inputs(self) -> list[Path]:
        paths = [self.msb, *self.flvers.values(), *self.tpf_binders, *self.loose_tpfs]
        paths += [p.with_suffix(".tpfbdt") for p in self.tpf_binders]
        # Burg's reviewed tower parts consume the original map-physics bank.
        # Both split-binder files must invalidate the existing conversion cache.
        physics = (self.hkx_lo,) if self.map_id == "m10_01_00_00" else ()
        for p in (self.env_binder, self.hkx_hi, self.nvmbnd, *physics):
            if p is not None:
                paths.append(p)
                if p.suffix.endswith("bhd"):
                    paths.append(p.with_suffix(p.suffix[:-3] + "bdt"))
        # The first-entry cinematic is exported with the Undead Asylum map. Include its source in
        # the cache signature so a changed SIBCAM bundle cannot leave stale camera tracks behind.
        if self.map_id == "m18_01_00_00":
            cutscene = self.map_dir.parent.parent / "remo" / "scn180101.remobnd.dcx"
            if cutscene.exists():
                paths.append(cutscene)
        return [p for p in paths if p.exists()]


@dataclass
class GameInfo:
    root: Path
    edition: str                    # "DSR" or "PTDE"
    executable: Path
    unpacked: bool


def resolve_map_id(name: str) -> str:
    key = name.strip().lower()
    if key in MAP_ALIASES:
        return MAP_ALIASES[key]
    if len(key) == 12 and key.startswith("m") and key[3] == "_":
        return key
    raise GameDirError(f"unknown map '{name}'. Known aliases: {', '.join(sorted(MAP_ALIASES))} "
                       "or use an id like m18_01_00_00")


def detect_game(game_dir: Path) -> GameInfo:
    if not game_dir.is_dir():
        raise GameDirError(f"game directory not found: {game_dir}")
    # Some installs point at the parent folder or at DATA/.
    candidates = [game_dir, game_dir / "DATA"]
    for root in candidates:
        dsr = root / "DarkSoulsRemastered.exe"
        ptde = root / "DARKSOULS.exe"
        if dsr.exists():
            return GameInfo(root, "DSR", dsr, unpacked=(root / "map").is_dir())
        if ptde.exists():
            return GameInfo(root, "PTDE", ptde, unpacked=(root / "map").is_dir())
    raise GameDirError(f"no DarkSoulsRemastered.exe or DARKSOULS.exe in {game_dir}")


# The game opens another stage's map file, navigation and breakable objects for Darkroot (area 12 block 0) and asks for
# everything else, models and collision shapes too, by the map's own id: KB 222, 236. So a map is a mix of two folders.
MAP_FILE_STAGE = {"m12_00_00_00": "m12_00_00_01"}


def map_file(map_id: str) -> str:
    """The map file (MSB) the game opens for a map, from the game's folder. Every step that reads one asks here."""
    return f"map/MapStudio/{MAP_FILE_STAGE.get(map_id, map_id)}.msb"


def playable_maps(root: Path) -> list[str]:
    """Maps m10..m18 with a map file and map piece models. The m99 test maps are none, nor is a folder that lends another
    map its map file."""
    return sorted(p.stem for p in (Path(root) / "map" / "MapStudio").glob("m1[0-8]_*.msb")
                  if p.stem not in MAP_FILE_STAGE.values() and any((Path(root) / "map" / p.stem).glob("*.flver.dcx")))


def find_map_sources(game: GameInfo, map_id: str) -> MapSources:
    if game.edition != "DSR":
        raise GameDirError(
            "Dark Souls: Prepare to Die Edition was detected. Only Dark Souls Remastered has been tested; "
            "PTDE stores maps inside dvdbnd archives that this converter does not unpack yet.")
    if not game.unpacked:
        raise GameDirError("game files are not unpacked (no map/ directory)")

    root = game.root
    area = map_id[:3]
    map_dir = root / "map" / map_id
    area_dir = root / "map" / area
    msb = root / map_file(map_id)
    stage = msb.stem
    missing = [str(p.relative_to(root)) for p in (map_dir, area_dir, msb) if not p.exists()]
    if missing:
        raise GameDirError(f"map {map_id} is incomplete, missing: {', '.join(missing)}")

    suffix = f"A{area[1:]}"  # model files are named m0000B1A18.flver.dcx
    flvers = {}
    for p in sorted(map_dir.glob("*.flver.dcx")):
        stem = p.name.split(".")[0]
        if stem.endswith(suffix):
            stem = stem[: -len(suffix)]
        flvers[stem] = p
    if not flvers:
        raise GameDirError(f"no FLVER models in {map_dir}")

    hi = map_dir / f"h{map_id[1:]}.hkxbhd"
    lo = map_dir / f"l{map_id[1:]}.hkxbhd"
    nvm = root / "map" / stage / f"{stage}.nvmbnd.dcx"
    env = area_dir / f"GI_EnvM_{area}.tpfbhd"
    src = MapSources(
        map_id=map_id, area=area, map_dir=map_dir, msb=msb, flvers=flvers,
        tpf_binders=sorted(p for p in area_dir.glob(f"{area}_*.tpfbhd")),
        loose_tpfs=sorted(area_dir.glob(f"{area}_*.tpf.dcx")),
        env_binder=env if env.exists() else None,
        hkx_hi=hi if hi.exists() else None, hkx_lo=lo if lo.exists() else None,
        nvmbnd=nvm if nvm.exists() else None,
        obj_dir=root / "obj", chr_dir=root / "chr",
    )
    for label, p in (("hi-res collision", src.hkx_hi), ("navmesh", src.nvmbnd), ("env maps", src.env_binder)):
        if p is None:
            src.missing.append(label)
    return src
