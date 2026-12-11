"""Check a finished dist/ folder (or a copied SD card) without rebuilding anything.

    python tools/build_system/verify_dist.py dist                 # whole build output
    python tools/build_system/verify_dist.py --sd E:\\              # an SD card after copying

dist mode: SHA256SUMS, build-info.json, asset-manifest.json against dist/sdmc and the ZIP.
SD mode: every file of 3ds/DarkSouls3DS/asset-manifest.json on the card with the same SHA-256.
Standard library only; exits 1 on any mismatch.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
import zipfile
from pathlib import Path

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from build_system.platform_utils import sha256_file  # noqa: E402

APP = "3ds/DarkSouls3DS"


def check_sums(dist: Path) -> list[str]:
    problems = []
    for line in (dist / "SHA256SUMS").read_text(encoding="utf-8").splitlines():
        digest, name = line.split("  ", 1)
        path = dist / name
        if not path.is_file():
            problems.append(f"SHA256SUMS: {name} missing")
        elif sha256_file(path) != digest:
            problems.append(f"SHA256SUMS: {name} differs")
    return problems


def check_tree(app_dir: Path, manifest: dict) -> list[str]:
    problems = []
    for record in manifest["files"]:
        path = app_dir / record["path"]
        if not path.is_file():
            problems.append(f"missing {record['path']}")
        elif path.stat().st_size != record["bytes"] or sha256_file(path) != record["sha256"]:
            problems.append(f"differs {record['path']}")
    return problems


def check_zip(zip_path: Path, manifest: dict) -> list[str]:
    problems = []
    want = {f"{APP}/{r['path']}": r for r in manifest["files"]}
    with zipfile.ZipFile(zip_path) as archive:
        names = set(archive.namelist())
        for name, record in want.items():
            if name not in names:
                problems.append(f"zip: missing {name}")
                continue
            digest = hashlib.sha256()
            with archive.open(name) as stream:
                for block in iter(lambda: stream.read(1 << 20), b""):
                    digest.update(block)
            if digest.hexdigest() != record["sha256"]:
                problems.append(f"zip: differs {name}")
        for required in (f"{APP}/config.ini", f"{APP}/asset-manifest.json"):
            if required not in names:
                problems.append(f"zip: missing {required}")
        bad = archive.testzip()
        if bad:
            problems.append(f"zip: CRC error in {bad}")
    return problems


def verify_dist(dist: Path) -> list[str]:
    problems = check_sums(dist)
    info = json.loads((dist / "build-info.json").read_text(encoding="utf-8"))
    if info.get("status") != "complete" and not str(info.get("status", "")).startswith("synthetic"):
        problems.append(f"build-info status is {info.get('status')!r}")
    manifest_path = dist / "asset-manifest.json"
    if manifest_path.is_file():
        manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        records = manifest["files"]
        lines = "".join(f"{r['path']} {r['sha1']}\n" for r in sorted(records, key=lambda r: r["path"]))
        if hashlib.sha1(lines.encode()).hexdigest() != manifest["dataset_sha1"]:
            problems.append("asset-manifest dataset_sha1 does not match its file list")
        if manifest.get("file_count") != len(records):
            problems.append("asset-manifest file_count does not match its file list")
        if (dist / "sdmc").is_dir():
            problems += check_tree(dist / "sdmc" / APP, manifest)
        if (dist / "DarkSouls3DS-AssetBundle.zip").is_file():
            problems += check_zip(dist / "DarkSouls3DS-AssetBundle.zip", manifest)
        if info.get("assets", {}).get("dataset") != manifest["dataset"]:
            problems.append("build-info and asset-manifest name different datasets")
    for name in ("DarkSouls3DS.cia", "DarkSouls3DS.3dsx"):
        if info.get("mode") in ("full", "runtime-only", "ci-synthetic") and not (dist / name).is_file():
            problems.append(f"{name} missing")
    return problems


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("dist", nargs="?", type=Path, help="build output folder (default: dist)")
    ap.add_argument("--sd", type=Path, help="root of an SD card (or emulator sdmc folder) to check instead")
    args = ap.parse_args(argv)
    if args.sd:
        manifest_path = args.sd / APP / "asset-manifest.json"
        if not manifest_path.is_file():
            print(f"FAIL: {manifest_path} not found (copy the whole bundle first)")
            return 1
        problems = check_tree(args.sd / APP, json.loads(manifest_path.read_text(encoding="utf-8")))
        target = args.sd
    else:
        target = args.dist or Path("dist")
        problems = verify_dist(target)
    for problem in problems[:50]:
        print("  " + problem)
    print(("PASS" if not problems else f"FAIL ({len(problems)} problems)") + f": {target}")
    return 0 if not problems else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
