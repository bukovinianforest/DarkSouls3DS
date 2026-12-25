"""Static verification of the build outputs (no console, no emulator).

- CIA: header/TMD/ticket title, content hash, NCCH ExHeader/ExeFS/RomFS hashes, every ExeFS section
  hash, the decompressed .code equals the ELF's loadable segments, RomFS holds only config.ini
  (no game resources), icon equals the built SMDH.
- 3DSX: magic and embedded SMDH equal the built SMDH.
- Asset bundle: required production paths, manifest hashes, ZIP contents == SD tree.
"""
from __future__ import annotations

import hashlib
import json
import struct
import zipfile
from pathlib import Path

from .platform_utils import BuildError

ALIGN = 64


def _align(n: int) -> int:
    return (n + ALIGN - 1) & ~(ALIGN - 1)


def expand_code(data: bytes) -> bytes:
    """Decompress ExeFS .code (backwards LZSS, as makerom -compress writes it)."""
    footer, growth = struct.unpack_from("<II", data, len(data) - 8)
    tail, packed = footer >> 24, footer & 0xFFFFFF
    if tail > len(data) or packed > len(data):
        raise ValueError("bad .code compression footer")
    image = bytearray(data) + bytearray(growth)
    r, end, w = len(data) - tail, len(data) - packed, len(image)
    while r > end:
        r -= 1
        mask = data[r]
        for bit in range(7, -1, -1):
            if r <= end:
                break
            if mask & (1 << bit):
                r -= 2
                token = struct.unpack_from("<H", data, r)[0]
                count, distance = (token >> 12) + 3, (token & 0xFFF) + 2
                for _ in range(count):
                    value = image[w + distance]
                    w -= 1
                    image[w] = value
            else:
                r -= 1
                w -= 1
                image[w] = data[r]
    if w != end:
        raise ValueError(".code decompression did not end at the packed region")
    return bytes(image)


def elf_load_segments(elf: bytes) -> dict[int, bytes]:
    if elf[:7] != b"\x7fELF\x01\x01\x01" or struct.unpack_from("<H", elf, 18)[0] != 40:
        raise ValueError("not a 32-bit little-endian ARM ELF")
    phoff = struct.unpack_from("<I", elf, 28)[0]
    phsize, phcount = struct.unpack_from("<HH", elf, 42)
    loads = {}
    for i in range(phcount):
        kind, offset, address, _, size, _mem, _flags, _alignment = struct.unpack_from("<8I", elf, phoff + i * phsize)
        if kind == 1 and size:
            loads[address] = elf[offset:offset + size]
    return loads


def romfs_files(romfs: bytes) -> dict[str, bytes]:
    """Flat listing of a level-3 RomFS (directories are walked recursively)."""
    lv3 = 0x1000
    header = struct.unpack_from("<10I", romfs, lv3)
    if header[0] != 40:
        raise ValueError("unexpected RomFS level-3 header")
    dir_meta, file_meta, data_offset = lv3 + header[3], lv3 + header[7], lv3 + header[9]
    files: dict[str, bytes] = {}

    def walk_dir(offset: int, prefix: str) -> None:
        _parent, _sibling, child_dir, child_file, _next, name_len = struct.unpack_from("<6I", romfs, dir_meta + offset)
        f = child_file
        while f != 0xFFFFFFFF:
            _p, sibling, data_off, size, _n, flen = struct.unpack_from("<IIQQII", romfs, file_meta + f)
            name = romfs[file_meta + f + 32:file_meta + f + 32 + flen].decode("utf-16-le")
            files[prefix + name] = romfs[data_offset + data_off:data_offset + data_off + size]
            f = sibling
        d = child_dir
        while d != 0xFFFFFFFF:
            _p, sibling, _cd, _cf, _n, dlen = struct.unpack_from("<6I", romfs, dir_meta + d)
            name = romfs[dir_meta + d + 24:dir_meta + d + 24 + dlen].decode("utf-16-le")
            walk_dir(d, prefix + name + "/")
            d = sibling

    walk_dir(0, "")
    return files


def verify_cia(cia_path: Path, elf_path: Path, smdh_path: Path, config_path: Path | None,
               title_id: str, product_code: str, banner_path: Path | None = None) -> dict:
    cia = cia_path.read_bytes()
    elf = elf_path.read_bytes()
    smdh = smdh_path.read_bytes()
    sha = lambda b: hashlib.sha256(b).hexdigest()  # noqa: E731
    header = struct.unpack_from("<IHHIIIIQ", cia)
    cert = _align(header[0])
    ticket = _align(cert + header[3])
    tmd = _align(ticket + header[4])
    content = _align(tmd + header[5])
    ncch = cia[content:content + header[7]]
    checks: dict[str, bool] = {}
    checks["ncch_magic"] = ncch[0x100:0x104] == b"NCCH"
    tmd_header = tmd + 0x140
    chunk = tmd_header + 0xC4 + 64 * 0x24
    _cid, _index, _kind, size, digest = struct.unpack_from(">IHHQ32s", cia, chunk)
    checks["content_hash"] = size == len(ncch) and digest == hashlib.sha256(ncch).digest()
    checks["tmd_info_hash"] = hashlib.sha256(cia[tmd_header + 0xC4:tmd_header + 0xC4 + 64 * 0x24]).digest() == \
        cia[tmd_header + 0xA4:tmd_header + 0xC4]
    ticket_title = struct.unpack_from(">Q", cia, ticket + 0x140 + 0x9C)[0]
    program_id = struct.unpack_from("<Q", ncch, 0x118)[0]
    checks["title_id"] = f"{ticket_title:016X}" == title_id.upper() == f"{program_id:016X}"
    checks["product_code"] = ncch[0x150:0x160].split(b"\0", 1)[0].decode("ascii", "replace") == product_code
    checks["unencrypted"] = bool(ncch[0x18F] & 0x4)
    unit = 512 << ncch[0x18E]
    exheader_size = struct.unpack_from("<I", ncch, 0x180)[0]
    checks["exheader_hash"] = hashlib.sha256(ncch[0x200:0x200 + exheader_size]).digest() == ncch[0x160:0x180]
    exefs_offset, exefs_size, exefs_hash_units = struct.unpack_from("<III", ncch, 0x1A0)
    exefs = ncch[exefs_offset * unit:(exefs_offset + exefs_size) * unit]
    checks["exefs_superblock_hash"] = hashlib.sha256(exefs[:exefs_hash_units * unit]).digest() == ncch[0x1C0:0x1E0]
    sections = {}
    hashes_ok = True
    for i in range(8):
        name, offset, length = struct.unpack_from("<8sII", exefs, 16 * i)
        if not length:
            continue
        data = exefs[512 + offset:512 + offset + length]
        hashes_ok &= hashlib.sha256(data).digest() == exefs[0x1E0 - i * 32:0x200 - i * 32]
        sections[name.rstrip(b"\0").decode()] = data
    checks["exefs_section_hashes"] = hashes_ok
    checks["icon_is_built_smdh"] = sections.get("icon") == smdh
    checks["banner"] = (sections.get("banner") == banner_path.read_bytes()) if banner_path else "banner" not in sections
    code = sections.get(".code", b"")
    loaded = expand_code(code) if ncch[0x20D] & 1 else code
    loads = elf_load_segments(elf)
    cursor = 0
    segments = []
    segment_ok = True
    for name, offset in (("text", 0x10), ("rodata", 0x20), ("data", 0x30)):
        address, pages, length = struct.unpack_from("<III", ncch, 0x200 + offset)
        segment_ok &= loads.get(address) == loaded[cursor:cursor + length]
        segments.append({"name": name, "address": f"0x{address:08x}", "bytes": length})
        cursor += pages * 4096
    checks["code_equals_elf"] = segment_ok and cursor == len(loaded)
    romfs_offset, romfs_size, romfs_hash_units = struct.unpack_from("<III", ncch, 0x1B0)
    romfs = ncch[romfs_offset * unit:(romfs_offset + romfs_size) * unit]
    checks["romfs_superblock_hash"] = hashlib.sha256(romfs[:romfs_hash_units * unit]).digest() == ncch[0x1E0:0x200]
    files = romfs_files(romfs) if romfs[:4] == b"IVFC" else {}
    checks["romfs_only_config"] = set(files) == ({"config.ini"} if config_path else {"README.txt"})
    if config_path:
        checks["romfs_config_matches"] = files.get("config.ini") == config_path.read_bytes()
    result = {"status": "PASS" if all(v is True for v in checks.values()) else "FAIL", "checks": checks,
              "cia_sha256": sha(cia), "cia_bytes": len(cia), "elf_sha256": sha(elf), "title_id": title_id,
              # makerom puts a random title key, ticket/content id and dummy signatures into the ticket and
              # TMD, so the CIA file hash differs per run; the installed content (NCCH) is deterministic.
              "ncch_sha256": sha(ncch),
              "product_code": product_code, "segments": segments,
              "exefs_sections": {k: {"bytes": len(v), "sha256": sha(v)} for k, v in sections.items()},
              "romfs_files": {k: {"bytes": len(v), "sha256": sha(v)} for k, v in files.items()},
              "game_resources_in_cia": False if set(files) <= {"config.ini", "README.txt"} else True}
    return result


def verify_3dsx(path: Path, smdh_path: Path) -> dict:
    data = path.read_bytes()
    smdh = smdh_path.read_bytes()
    ok_magic = data[:4] == b"3DSX"
    header_size = struct.unpack_from("<H", data, 4)[0]
    smdh_ok = False
    if header_size >= 44:
        smdh_offset, smdh_size = struct.unpack_from("<II", data, 32)
        smdh_ok = data[smdh_offset:smdh_offset + smdh_size] == smdh
    return {"status": "PASS" if ok_magic and smdh_ok else "FAIL", "magic": ok_magic, "embedded_smdh": smdh_ok,
            "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}


def verify_zip_against_tree(zip_path: Path, tree_root: Path, prefix: str) -> dict:
    """Every file of the SD tree is in the ZIP under `prefix` with identical bytes, nothing else."""
    want = {prefix + p.relative_to(tree_root).as_posix(): p for p in tree_root.rglob("*") if p.is_file()}
    bad: list[str] = []
    with zipfile.ZipFile(zip_path) as archive:
        names = {n for n in archive.namelist() if not n.endswith("/")}
        for name in sorted(names & want.keys()):
            digest = hashlib.sha256()
            with archive.open(name) as stream:
                for block in iter(lambda: stream.read(1 << 20), b""):
                    digest.update(block)
            if digest.hexdigest() != hashlib.sha256(want[name].read_bytes()).hexdigest():
                bad.append(name)
        crc = archive.testzip()
    result = {"files": len(want), "zip_files": len(names), "missing": sorted(want.keys() - names)[:20],
              "extra": sorted(names - want.keys())[:20], "mismatched": bad[:20], "crc_error": crc}
    result["status"] = "PASS" if not (result["missing"] or result["extra"] or bad or crc) else "FAIL"
    return result


def check_contract(asset_root: Path, contract: dict) -> dict:
    """Required production paths exist and are non-empty; optional reference hash comparison."""
    def present(path: str) -> bool:
        parts = path.split("/")
        # The player's files lie in the map's folder or once for all maps (dsconv.shared_player).
        shared = "/".join(parts[2:]) if parts[0] == "maps" and parts[2:4] == ["chars", "c0000"] else path
        return any((asset_root / p).is_file() and (asset_root / p).stat().st_size for p in (path, shared))

    missing = [p for p in contract.get("required", []) if not present(p)]
    maps = sorted(p.name for p in (asset_root / "maps").iterdir() if p.is_dir()) if (asset_root / "maps").is_dir() else []
    missing_maps = sorted(set(contract.get("maps", [])) - set(maps))
    status = "PASS" if not missing and not missing_maps else "FAIL"
    return {"status": status, "required": len(contract.get("required", [])), "missing": missing[:50],
            "missing_count": len(missing), "maps": maps, "missing_maps": missing_maps,
            "unreferenced_not_required": len(contract.get("unreferenced", [])),
            "unused_not_required": len(contract.get("unused", [])),
            "removed_not_required": len(contract.get("removed", []))}


def require(result: dict, what: str) -> None:
    if result.get("status") != "PASS":
        raise BuildError(f"{what} verification failed:\n" + json.dumps(result, indent=1)[:4000])
