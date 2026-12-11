"""Asset manifest, dataset identity and runtime-compatibility identity.

The dataset id uses the algorithm of every earlier private bundle (SHA-1 over "<path> <sha1>\\n"
lines in path order), so a rebuilt dataset that is byte-identical to production gets the same id
(production r4: cd7aa19fe2ffa360).
"""
from __future__ import annotations

import hashlib
import json
import re
import subprocess
from pathlib import Path

from .platform_utils import sha256_file

ASSET_FORMAT = "DarkSouls3DS SD asset bundle v2"
MANIFEST_NAME = "asset-manifest.json"


def file_records(asset_root: Path) -> list[dict]:
    records = []
    for path in sorted((p for p in asset_root.rglob("*") if p.is_file()), key=lambda p: p.relative_to(asset_root).as_posix()):
        rel = path.relative_to(asset_root).as_posix()
        records.append({"path": rel, "bytes": path.stat().st_size,
                        "sha1": sha256_file(path, "sha1"), "sha256": sha256_file(path)})
    return records


def dataset_sha1(records: list[dict]) -> str:
    lines = "".join(f"{r['path']} {r['sha1']}\n" for r in sorted(records, key=lambda r: r["path"]))
    return hashlib.sha1(lines.encode("utf-8")).hexdigest()


def format_constants(root: Path) -> dict[str, int | str]:
    """Container magics/versions the runtime checks, read from the converter's format module.

    Parsed as text so this runs on the orchestrator's Python without importing numpy.
    """
    constants: dict[str, int | str] = {}
    sources = ["formats.py", "lighting_converter.py", "ai_scripts.py", "ai_profiles.py", "water.py",
               "gameplay/oscar_dialogue.py", "ui/ui_convert.py", "ui/title_convert.py"]
    text = ""
    for rel in sources:
        path = root / "tools" / "asset_converter" / "dsconv" / rel
        if path.is_file():
            module = rel.removesuffix(".py").replace("/", ".")
            body = path.read_text(encoding="utf-8")
            prefix = "" if rel == "formats.py" else module + "."
            text += re.sub(r"^([A-Z0-9_]*(?:MAGIC|VERSION))\b", lambda m: prefix + m.group(1), body, flags=re.M) + "\n"
    for name, value in re.findall(r"^([\w.]*(?:MAGIC|VERSION))\s*=\s*([^#\n]+)", text, re.M):
        value = value.strip()
        fourcc = re.fullmatch(r"(?:F\.|formats\.)?fourcc\(\s*['\"]([^'\"]{4})['\"]\s*\)", value)
        if fourcc:
            constants[name] = fourcc.group(1)
        elif re.fullmatch(r"b?['\"][^'\"]*['\"]", value):
            constants[name] = value.lstrip("b").strip("'\"")
        else:
            try:
                constants[name] = int(value, 0)
            except ValueError:
                continue
    return dict(sorted(constants.items()))


def runtime_compat_id(root: Path) -> str:
    """Changes whenever a container format the runtime reads changes (magic or version)."""
    blob = json.dumps(format_constants(root), sort_keys=True).encode()
    return "rc1-" + hashlib.sha256(blob).hexdigest()[:16]


def git_info(root: Path) -> dict:
    def git(*args: str) -> str:
        try:
            out = subprocess.run(["git", "-C", str(root), *args], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                                 timeout=30, check=False)
            return out.stdout.decode().strip()
        except OSError:
            return ""

    revision = git("rev-parse", "HEAD")
    status = git("status", "--porcelain", "--untracked-files=no")
    return {"revision": revision or "unknown", "describe": git("describe", "--always", "--dirty"),
            "commit_time": git("log", "-1", "--format=%ct"), "dirty": bool(status),
            "changed_files": status.splitlines()[:50]}


def source_tree_digest(root: Path, rel_dirs: list[str], suffixes: tuple[str, ...] = (".py", ".json")) -> str:
    """Content digest of converter sources: a cached step is valid only for identical code."""
    digest = hashlib.sha256()
    for rel in rel_dirs:
        base = root / rel
        files = [base] if base.is_file() else sorted(p for p in base.rglob("*") if p.is_file() and p.suffix in suffixes
                                                     and "__pycache__" not in p.parts)
        for path in files:
            digest.update(path.relative_to(root).as_posix().encode() + b"\0")
            digest.update(path.read_bytes().replace(b"\r\n", b"\n"))
    return digest.hexdigest()


def write_manifest(asset_root: Path, out: Path, extra: dict) -> dict:
    records = file_records(asset_root)
    sha1 = dataset_sha1(records)
    manifest = {"format": ASSET_FORMAT, "dataset": sha1[:16], "dataset_sha1": sha1,
                "file_count": len(records), "total_bytes": sum(r["bytes"] for r in records), **extra,
                "files": records}
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_text(json.dumps(manifest, indent=1, sort_keys=False) + "\n", encoding="utf-8", newline="\n")
    return manifest


def compare(records: list[dict], reference: list[dict]) -> dict:
    """Byte-level comparison against a reference manifest (for example production r4)."""
    ours = {r["path"]: r for r in records}
    theirs = {r["path"]: r for r in reference}
    same = sorted(p for p in ours.keys() & theirs.keys() if ours[p]["sha256"] == theirs[p]["sha256"])
    differ = sorted(p for p in ours.keys() & theirs.keys() if ours[p]["sha256"] != theirs[p]["sha256"])
    return {"identical": len(same), "different": differ, "missing": sorted(theirs.keys() - ours.keys()),
            "extra": sorted(ours.keys() - theirs.keys())}
