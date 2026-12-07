"""Reader for the menu font tables (`font/<language>/DSFont24.ccm.dcx`).

Layout as found in the file (checked by rendering a test string from the glyph pages):

- header (32 B): u32 0x00010001, u32 file size, u16 line height, u16 texture width, u16 texture height,
  u16 unknown (32), u16 code group count, u16 glyph count, u32 code group offset, u32 glyph offset,
  u16 unknown (1), u16 page count;
- code group (12 B): u32 first code, u32 last code, u32 first glyph index; codes first..last map to
  consecutive glyphs;
- glyph (24 B): f32 u0, v0, u1, v1 (normalised to the page size), i16 left bearing, i16 width,
  i16 advance, i16 page.

Glyph pages are the textures of `DSFont24.tpf.dcx` in this order: 0000, 0001, 0002, 1000 ... 1012
(see `page_texture_names`). The glyphs are white; their shape is in the alpha channel.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass
from pathlib import Path


class CcmError(ValueError):
    pass


@dataclass(frozen=True)
class Glyph:
    code: int
    u0: float
    v0: float
    u1: float
    v1: float
    left: int
    width: int
    advance: int
    page: int


@dataclass
class Ccm:
    line_height: int
    texture_width: int
    texture_height: int
    page_count: int
    glyphs: dict[int, Glyph]

    def glyph(self, code: int) -> Glyph | None:
        return self.glyphs.get(code)


def page_texture_names(page_count: int) -> list[str]:
    """Texture stems of the glyph pages, by page index."""
    names = []
    for i in range(page_count):
        names.append(f"{i:04d}" if i < 3 else f"{1000 + i - 3:04d}")
    return names


def parse(data: bytes) -> Ccm:
    if len(data) < 32:
        raise CcmError("CCM header truncated")
    magic, size, line_h, tw, th, _, groups, glyphs, goff, gloff, _, pages = struct.unpack_from("<IIHHHHHHIIHH", data, 0)
    if magic != 0x00010001:
        raise CcmError(f"not a CCM font table (magic {magic:#x})")
    if size != len(data):
        raise CcmError(f"CCM size field {size} != file size {len(data)}")
    if goff + 12 * groups > len(data) or gloff + 24 * glyphs > len(data):
        raise CcmError("CCM tables run past the end")
    table = [struct.unpack_from("<4f4h", data, gloff + 24 * i) for i in range(glyphs)]
    out: dict[int, Glyph] = {}
    for g in range(groups):
        first, last, index = struct.unpack_from("<III", data, goff + 12 * g)
        if last < first or index + (last - first) >= glyphs:
            raise CcmError(f"code group {first}..{last} -> glyph {index} out of range")
        for code in range(first, last + 1):
            u0, v0, u1, v1, left, width, advance, page = table[index + code - first]
            if not 0 <= page < pages:
                raise CcmError(f"glyph {code:#x}: page {page} of {pages}")
            out[code] = Glyph(code, u0, v0, u1, v1, left, width, advance, page)
    return Ccm(line_h, tw, th, pages, out)


def load(path: Path) -> Ccm:
    raw = Path(path).read_bytes()
    if raw[:4] == b"DCX\0":
        from soulstruct.dcx import decompress
        raw = decompress(raw)[0]
    return parse(raw)
