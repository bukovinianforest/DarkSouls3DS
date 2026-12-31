"""Deep asset validation with the converter's own readers (the runtime loader rules).

Runs in the converter environment:
    python -m build_system.asset_checks <asset root (3ds/DarkSouls3DS)> <report.json> [--jobs N]

Checks every map (scene + textures + collision + BVH), every character/object model (sections,
skinning, animations, texture references), every sound bank and ambience stream, the weapon class
packs next to every in-map c0000 variant (present, same skeleton, no class clip left in c0000, clips
shared between packs stored identically), and
the container magic of every other runtime file. Prints a summary and exits 1 when any error is found.
"""
from __future__ import annotations

import argparse
import json
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

# Converter checks the runtime does not enforce: reported as warnings. The scene INFO triangle total
# is a statistic (dsm_format.h "after conversion"); chunk patches applied after conversion (production
# r4 Burg) leave it stale without affecting loading.
INFORMATIONAL = ("INFO total_triangles",)

# Magic expected at offset 0, by file name pattern (checked when no deeper validator applies).
MAGIC_BY_SUFFIX = {
    ".dsm": (b"DSM1",), ".dsa": (b"DSA1",), ".dcc": (b"DCC1",), ".dca": (b"DCA1",), ".dcs": (b"DCS1",),
    ".bvh": (b"DSB1",), ".dsl": (b"DSL1",), ".dsu": (b"DSU1",), ".odlg": (b"ODLG",), ".dai": (b"DSAI",),
    ".dsw": (b"DSW1",), ".dsb": (b"DSS1", b"DSE1"), ".dss": (b"DSST",), ".dct": (b"DSCT",),
}


def _stale_companions(folder: Path) -> list[str]:
    """sight.dss and clusters.dct belong to one collision.dsc and one scene.dsm; the runtime ignores them with another."""
    from struct import unpack_from

    from dsconv import formats as F

    errors = []
    for name, owner in (("sight.dss", "collision.dsc"), ("clusters.dct", "scene.dsm")):
        if not (folder / name).is_file():
            continue
        with (folder / name).open("rb") as f, (folder / owner).open("rb") as g:
            if unpack_from("<I", f.read(16), 8)[0] != F.FILE_HEADER.unpack_from(g.read(F.FILE_HEADER.size))[7]:
                errors.append(f"{name}: made for another {owner} (re-run dsconv.map_{name.split('.')[0]})")
    return errors


def _check_map(map_dir: str) -> tuple[str, list[str], dict]:
    from dsconv.validate import validate_map_dir

    result = validate_map_dir(Path(map_dir))
    result["errors"] += _stale_companions(Path(map_dir))
    return map_dir, result["errors"], {"scene": result.get("scene", {}), "checks": len(result.get("checks", []))}


def _check_model(path: str) -> tuple[str, list[str], dict]:
    from dsconv.validate import validate_character_bytes

    p = Path(path)
    result = validate_character_bytes(p.read_bytes(), p.parent)
    return path, result["errors"], {k: result.get("stats", {}).get(k) for k in ("bones", "anims", "keys")}


def _check_weapon_packs(folder: str) -> tuple[str, list[str], dict]:
    """A chars/c0000 folder (a map's, or the shared one of dsconv.shared_player; the runtime looks in the map's
    first, src/runtime/player_files.h): every weapon pack (wp_aNN.dsa), the catalyst
    pack (wp_a41.dsa, the spell cast clips), the armor packs (ar_<id>.dsa) and the moving models of bows,
    crossbows and whips (we_<model>.dsa) reachable for its c0000*.dsa
    variants, each weapon pack on their skeleton, no variant holding a pack clip (the runtime takes
    class clips only from the packs), every clip id stored in more than one pack stored identically, and
    the display bits of the baked armor and the naked body in every variant (required at player startup),
    and the points launchers shoot from."""
    from dsconv import formats as F
    from dsconv.gameplay.weapon_class_source import packs as weapon_pack_ids
    from dsconv.player import CROSSBOW_MUZZLES, is_pack_clip
    from dsconv.weapon_packs import CATALYST_GROUP, check_pack_skeleton, shared_clip_conflicts
    from dsconv.weapon_rigs import WHIP_DUMMIES, is_whip, rig_models, rig_name

    root = Path(folder)
    errors: list[str] = []
    variants = sorted(root.glob("c0000*.dsa"))
    shared = root.parents[3] / "chars" / "c0000" if root.parents[2].name == "maps" else root

    def find(name: str) -> Path:
        return root / name if (root / name).is_file() else shared / name

    packs = {group: find(f"wp_a{group:02d}.dsa") for group in (*weapon_pack_ids(), CATALYST_GROUP)}
    from dsconv.armor_packs import armor_pack_name
    from dsconv.player import PLAYER_PACK_ARMOR
    from dsconv.player_body import BASE_BITS
    required = (0, 1, 2, 3, *BASE_BITS)     # Knight armor and naked body (GameRuntime::initializePlayer)
    for armor in PLAYER_PACK_ARMOR:
        path = find(f"{armor_pack_name(armor)}.dsa")
        if not path.is_file():
            errors.append(f"armor pack {path.name} missing next to the c0000 variants")
    for model in rig_models():
        path = find(f"{rig_name(model)}.dsa")
        if not path.is_file():
            errors.append(f"weapon model {path.name} missing next to the c0000 variants")
        elif is_whip(model):
            points = {d[0] for d in F.read_character(path.read_bytes()).section("DMY1", F.CHAR_DUMMY, required=False)}
            if not points.issuperset(WHIP_DUMMIES):
                errors.append(f"{path.name}: no whip points {sorted(set(WHIP_DUMMIES) - points)}")
    for group, pack in packs.items():
        if not pack.is_file():
            errors.append(f"weapon pack wp_a{group:02d}.dsa missing next to the c0000 variants")
    from dsconv.gameplay.player_magic import cast_packs
    from dsconv.weapon_packs import GUIDE_PACKS, ROLL_PACK, SPARE_PACK, TWO_HAND_GUARD_PACK, TWO_HAND_GUARD_STANCES
    for group in (*cast_packs(), ROLL_PACK, SPARE_PACK, *GUIDE_PACKS, *(TWO_HAND_GUARD_PACK + s for s in TWO_HAND_GUARD_STANCES)):
        if not find(f"wp_a{group:02d}.dsa").is_file():
            errors.append(f"clip pack wp_a{group:02d}.dsa missing next to the c0000 variants")
    blobs = {group: pack.read_bytes() for group, pack in packs.items() if pack.is_file()}
    for variant in variants:
        data = variant.read_bytes()
        character = F.read_character(data)
        selectors = {m[7] for m in character.section("MATL", F.MATERIAL)}  # display bit + 1
        muzzles = {d[0] for d in character.section("DMY1", F.CHAR_DUMMY, required=False)}
        if not muzzles.issuperset(CROSSBOW_MUZZLES):
            errors.append(f"{variant.name}: no launcher points {sorted(set(CROSSBOW_MUZZLES) - muzzles)}")
        absent = [bit for bit in required if bit + 1 not in selectors]
        if absent:
            errors.append(f"{variant.name}: no mesh on required display bits {absent}")
        clips = [a[0] for a in character.section("ANIM", F.CHAR_ANIM) if is_pack_clip(a[0])]
        if clips:
            errors.append(f"{variant.name}: {len(clips)} weapon pack clips (first {clips[0]}) still in c0000")
        for group, blob in blobs.items():
            try:
                check_pack_skeleton(blob, data)
            except ValueError as error:
                errors.append(f"wp_a{group:02d}.dsa on {variant.name}: {error}")
    # A clip id in more than one pack must be stored identically (the composite view refuses otherwise).
    common, conflicts = shared_clip_conflicts(blobs)
    errors += conflicts
    return folder + "/weapon-packs", errors, {"variants": len(variants), "packs": len(blobs), "shared_clips": common}


def _check_bank(path: str) -> tuple[str, list[str], dict]:
    from dsconv.validate import validate_ambience_bytes, validate_sound_bytes

    data = Path(path).read_bytes()
    if data[:4] == b"DSS1":
        result = validate_sound_bytes(data)
    else:
        result = validate_ambience_bytes(data)
    return path, result["errors"], {}


def run(asset_root: Path, jobs: int) -> dict:
    tasks = []
    maps = sorted(p for p in (asset_root / "maps").iterdir() if p.is_dir()) if (asset_root / "maps").is_dir() else []
    for map_dir in maps:
        tasks.append((_check_map, str(map_dir)))
    models = (sorted(asset_root.glob("maps/*/chars/*/*.dsa")) + sorted(asset_root.glob("maps/*/objs/*/*.dsa"))
              + sorted(asset_root.glob("chars/c0000/*.dsa")))
    tasks += [(_check_model, str(p)) for p in models]
    banks = sorted(asset_root.glob("maps/*/*.dsb"))
    tasks += [(_check_bank, str(p)) for p in banks]
    player_folders = sorted({p.parent for g in ("maps/*/chars/c0000/c0000*.dsa", "chars/c0000/c0000*.dsa")
                             for p in asset_root.glob(g)})
    tasks += [(_check_weapon_packs, str(p)) for p in player_folders]
    deep = {str(p) for p in models} | {str(p) for p in banks} | {str(m / "scene.dsm") for m in maps}

    errors: dict[str, list[str]] = {}
    warnings: dict[str, list[str]] = {}
    stats: dict[str, dict] = {}
    # Spawn-safe on Windows: worker functions are module-level, arguments are plain strings.
    with ProcessPoolExecutor(max_workers=max(1, jobs)) as pool:
        futures = [pool.submit(function, arg) for function, arg in tasks]
        for future in futures:
            path, errs, info = future.result()
            rel = Path(path).relative_to(asset_root).as_posix()
            hard = [e for e in errs if not e.startswith(INFORMATIONAL)]
            soft = [e for e in errs if e.startswith(INFORMATIONAL)]
            if hard:
                errors[rel] = hard[:20]
            if soft:
                warnings[rel] = soft[:20]
            stats[rel] = info

    magic_checked = 0
    for path in sorted(p for p in asset_root.rglob("*") if p.is_file()):
        if str(path) in deep:
            continue
        expected = MAGIC_BY_SUFFIX.get(path.suffix.lower())
        if path.parent.name == "camera" and path.suffix.lower() == ".dsc":
            continue  # merchant camera tracks share the .dsc suffix with collision but not its format
        if path.name == "collision.dsc":
            continue  # validated with its map
        if expected:
            with open(path, "rb") as stream:
                head = stream.read(4)
            magic_checked += 1
            if head not in expected:
                errors.setdefault(path.relative_to(asset_root).as_posix(), []).append(
                    f"container magic {head!r}, expected one of {expected}")
    return {"maps": [m.name for m in maps], "models": len(models), "banks": len(banks), "weapon_pack_folders": len(player_folders),
            "magic_checked": magic_checked, "errors": errors, "warnings": warnings, "error_count": sum(len(v) for v in errors.values()),
            "stats": stats}


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("asset_root", type=Path)
    ap.add_argument("report", type=Path)
    ap.add_argument("--jobs", type=int, default=4)
    args = ap.parse_args(argv)
    report = run(args.asset_root, args.jobs)
    args.report.write_text(json.dumps(report, indent=1) + "\n", encoding="utf-8")
    print(json.dumps({k: report[k] for k in ("maps", "models", "banks", "magic_checked", "error_count")}))
    for path, errs in report["warnings"].items():
        print(f"  warning {path}: {errs[0]}")
    for path, errs in list(report["errors"].items())[:20]:
        print(f"  {path}: {errs[0]}")
    return 1 if report["error_count"] else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
