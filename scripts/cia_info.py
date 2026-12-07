"""Title ID and product code of a built CIA, read from the file itself (not from the RSF it was meant to
be built from), so a package whose title is not the intended one can be refused.

CIA layout (3dbrew "CIA"): a header (size, type, version, then the sizes of the certificate chain,
ticket, TMD, meta and content), each section starting on a 64-byte boundary. The TMD's title ID is at
0x4C of its header, after the signature (big endian). The first content is the NCCH: magic "NCCH" at
0x100, program ID at 0x118 (little endian), product code at 0x150 (16 bytes ASCII). makerom does not
encrypt the content of homebrew CIAs; an encrypted first content is reported, not guessed.
"""
from __future__ import annotations

import struct
from pathlib import Path

_SIGNATURE_BYTES = {0x10000: 0x200 + 0x3C, 0x10001: 0x100 + 0x3C, 0x10002: 0x3C + 0x40,
                    0x10003: 0x200 + 0x3C, 0x10004: 0x100 + 0x3C, 0x10005: 0x3C + 0x40}


def _align64(n: int) -> int:
    return (n + 63) & ~63


class CiaError(ValueError):
    pass


def read_cia(path: Path) -> dict:
    data = Path(path).read_bytes()
    if len(data) < 0x20:
        raise CiaError(f"{path}: too small for a CIA")
    header_size, _type, _version, cert_size, ticket_size, tmd_size, _meta_size, content_size = struct.unpack_from(
        "<IHHIIIIQ", data, 0)
    cert = _align64(header_size)
    ticket = _align64(cert + cert_size)
    tmd = _align64(ticket + ticket_size)
    content = _align64(tmd + tmd_size)
    if content + 0x200 > len(data) or tmd + 4 > len(data):
        raise CiaError(f"{path}: sections run past the end of the file")
    sig_type = struct.unpack_from(">I", data, tmd)[0]
    if sig_type not in _SIGNATURE_BYTES:
        raise CiaError(f"{path}: unknown TMD signature type 0x{sig_type:X}")
    tmd_header = tmd + 4 + _SIGNATURE_BYTES[sig_type]
    title_id = struct.unpack_from(">Q", data, tmd_header + 0x4C)[0]
    content_count = struct.unpack_from(">H", data, tmd_header + 0x9E)[0]
    chunk = tmd_header + 0xC4 + 64 * 0x24  # after the header and the 64 content info records
    content_type = struct.unpack_from(">H", data, chunk + 6)[0] if content_count else 0
    out = {"title_id": f"{title_id:016X}", "unique_id": (title_id >> 8) & 0xFFFFFF, "content_count": content_count,
           "content_size": content_size, "encrypted": bool(content_type & 1)}
    if out["encrypted"]:
        out["product_code"] = None
        return out
    if data[content + 0x100:content + 0x104] != b"NCCH":
        raise CiaError(f"{path}: the first content is not an NCCH")
    out["program_id"] = f"{struct.unpack_from('<Q', data, content + 0x118)[0]:016X}"
    out["product_code"] = data[content + 0x150:content + 0x160].split(b"\0", 1)[0].decode("ascii", "replace")
    return out


def read_exefs(path: Path) -> dict[str, bytes]:
    """The ExeFS files (".code", "icon", "banner", "logo") of a CIA's unencrypted first content.

    NCCH (3dbrew "NCCH"): flags at 0x188 (flags[7] bit 2 = NoCrypto), ExeFS offset and size at 0x1A0 in
    0x200-byte media units. ExeFS: ten 16-byte headers (name, offset, size); data follows the 0x200 header.
    """
    data = Path(path).read_bytes()
    header_size, _type, _version, cert_size, ticket_size, tmd_size = struct.unpack_from("<IHHIII", data, 0)
    content = _align64(_align64(_align64(_align64(header_size) + cert_size) + ticket_size) + tmd_size)
    if data[content + 0x100:content + 0x104] != b"NCCH":
        raise CiaError(f"{path}: the first content is not an NCCH")
    if not data[content + 0x18F] & 0x4:
        raise CiaError(f"{path}: the NCCH is encrypted; its ExeFS cannot be read")
    exefs_offset, exefs_size = struct.unpack_from("<II", data, content + 0x1A0)
    exefs = content + exefs_offset * 0x200
    if not exefs_size or exefs + exefs_size * 0x200 > len(data):
        raise CiaError(f"{path}: the NCCH has no ExeFS inside the file")
    files = {}
    for i in range(10):
        raw_name, offset, size = struct.unpack_from("<8sII", data, exefs + 16 * i)
        name = raw_name.split(b"\0", 1)[0].decode("ascii", "replace")
        if name:
            files[name] = data[exefs + 0x200 + offset:exefs + 0x200 + offset + size]
    return files
