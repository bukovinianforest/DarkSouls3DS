"""CIA, SD-card tree, deterministic asset-bundle ZIP, checksums and install notes.

The CIA holds only the executable, icon and config.ini (RomFS); game-derived resources never enter
it. The ZIP is the SD tree under `3ds/DarkSouls3DS/`, written in path order with fixed timestamps so
the same files give the same archive on every host with the same zlib.
"""
from __future__ import annotations

import os
import re
import shutil
import zipfile
from pathlib import Path

from .platform_utils import BuildError, Logger, run, sha256_file

SD_APP_DIR = "3ds/DarkSouls3DS"
ZIP_NAME = "DarkSouls3DS-AssetBundle.zip"
ZIP_DATE = (2026, 1, 1, 0, 0, 0)
DEFAULT_TITLE_ID = "000400000D53D100"  # packaging/app.rsf UniqueId 0xD53D1 (production D3D1 title)
DEFAULT_PRODUCT_CODE = "CTR-P-53D1"


def rsf_identity(rsf: Path) -> tuple[str, str]:
    text = rsf.read_text(encoding="utf-8")
    unique = re.search(r"^\s*UniqueId\s*:\s*0x([0-9A-Fa-f]+)", text, re.M)
    product = re.search(r"^\s*ProductCode\s*:\s*(CTR-P-[0-9A-Za-z]{4})", text, re.M)
    if not unique or not product:
        raise BuildError(f"cannot read UniqueId/ProductCode from {rsf}")
    return f"00040000{int(unique.group(1), 16):06X}00", product.group(1)


def build_cia(makerom: Path, elf: Path, smdh: Path, rsf: Path, config: Path, work: Path, out: Path,
              log: Logger, banner: Path | None = None) -> Path:
    elf, smdh, rsf, config, work, out = (Path(p).resolve() for p in (elf, smdh, rsf, config, work, out))
    banner = Path(banner).resolve() if banner else None
    romfs = work / "cia-romfs"
    if romfs.exists():
        shutil.rmtree(romfs)
    romfs.mkdir(parents=True)
    shutil.copyfile(config, romfs / "config.ini")
    staged = out.with_name(out.name + ".partial")
    if staged.exists():
        staged.unlink()
    cmd = [makerom, "-f", "cia", "-target", "t", "-exefslogo", "-o", staged, "-elf", elf, "-rsf", rsf,
           "-icon", smdh, f"-DAPP_ROMFS={romfs}"]
    if banner:
        cmd[cmd.index("-icon"):cmd.index("-icon")] = ["-banner", banner]
    run(cmd, log, cwd=work, what="makerom (CIA)")
    if not staged.is_file() or staged.stat().st_size == 0:
        raise BuildError("makerom reported success but wrote no CIA")
    os.replace(staged, out)
    return out


def stage_sd_tree(asset_root: Path, tree: Path, config: Path, three_dsx: Path, manifest: Path) -> Path:
    """sdmc/3ds/DarkSouls3DS/{assets..., config.ini, DarkSouls3DS.3dsx, asset-manifest.json}."""
    app = tree / SD_APP_DIR
    if tree.exists():
        shutil.rmtree(tree)
    shutil.copytree(asset_root, app)
    shutil.copyfile(config, app / "config.ini")
    shutil.copyfile(three_dsx, app / "DarkSouls3DS.3dsx")
    shutil.copyfile(manifest, app / "asset-manifest.json")
    return app


def write_zip(tree: Path, out: Path, log: Logger) -> Path:
    staged = out.with_name(out.name + ".partial")
    files = sorted((p for p in tree.rglob("*") if p.is_file()), key=lambda p: p.relative_to(tree).as_posix())
    with zipfile.ZipFile(staged, "w", zipfile.ZIP_DEFLATED, compresslevel=6) as archive:
        for i, path in enumerate(files):
            info = zipfile.ZipInfo(path.relative_to(tree).as_posix(), ZIP_DATE)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            info.create_system = 3  # same header on Windows and Linux hosts
            with open(path, "rb") as source, archive.open(info, "w") as target:
                shutil.copyfileobj(source, target, 1 << 20)
            if i and i % 500 == 0:
                log.info(f"  zip: {i}/{len(files)} files")
    os.replace(staged, out)
    return out


def write_sha256sums(directory: Path, names: list[str]) -> Path:
    lines = [f"{sha256_file(directory / name)}  {name}" for name in names]
    out = directory / "SHA256SUMS"
    out.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    return out


def render_install(template: Path, out: Path, values: dict[str, str]) -> Path:
    text = template.read_text(encoding="utf-8")
    for key, value in values.items():
        text = text.replace("{{" + key + "}}", value)
    out.write_text(text, encoding="utf-8", newline="\n")
    return out
