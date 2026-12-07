"""Reader for Dark Souls menu layouts (`menu/menu.drb`, "DRB" with UTF-16 strings, as shipped with DSR).

Layout as found in the file (no public specification; derived from the file itself and checked against
the textures it names):

- header: b"DRB\\0" + 12 zero bytes;
- sections: 4-byte tag, u32 data size, u32 record count, u32 0, then the data; the next section starts at
  the next 16-byte boundary. Order: STR, TEXI, SHPR, CTPR, ANIP, INTP, SCDP, SHAP, CTRL, ANIK, ANIO, ANIM,
  SCDK, SCDO, SCDL, DLGO, DLG, END;
- STR: UTF-16LE strings, referenced by byte offset;
- TEXI (16 B): name, source path, 0, 0;
- SHAP (8 B) and CTRL (8 B): type name, byte offset of the type's data in SHPR / CTPR;
- DLGO (32 B): name, SHAP byte offset, CTRL byte offset, 0 x5;
- DLG (64 B): name, SHAP offset, CTRL offset, 0 x5, object count, DLGO byte offset, ...

Shape data (little-endian int16 unless noted), coordinates in a 1280 x 720 virtual screen:

- every shape starts with left, top, right, bottom;
- Null: nothing more;
- Dialog: child DLG index, then flags and padding;
- Sprite: texture left, top, right, bottom, TEXI index, u8 flip, u8 blend, 4 bytes, u32 colour;
- MonoRect / MonoFrame: u16 blend, u16 flags, u16 palette, u16 0, u32 colour;
- GouraudRect: u16 blend, u16 0, then 4 x u32 colour (top-left, top-right, bottom-left, bottom-right);
- Text / ScrollText: u16 flags, u16 0, u16 palette, u16 0, u32 colour, u16 font, u16 alignment, u16 size,
  u16 0, u16 text kind (76: a text id follows as u32; 64: the text is set at run time), ...

Colours are u32 0xRRGGBBAA. Fields not listed are kept in `raw` and are not interpreted.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass, field
from pathlib import Path

SCREEN_W, SCREEN_H = 1280, 720

# Sprite orientation bits (the byte after the TEXI index). Read from the data: 0x10 turns a sprite whose
# texture rectangle is tall into a wide one; 0x20 alone mirrors the S02 arrows; see ui_reference.orient.
ROTATE_CW, ROTATE_180, FLIP_V, FLIP_H = 0x10, 0x20, 0x40, 0x80

SECTION_ORDER = ("STR", "TEXI", "SHPR", "CTPR", "ANIP", "INTP", "SCDP", "SHAP", "CTRL", "ANIK", "ANIO",
                 "ANIM", "SCDK", "SCDO", "SCDL", "DLGO", "DLG", "END")


class DrbError(ValueError):
    pass


def rgba_from_u32(v: int) -> tuple[int, int, int, int]:
    return (v >> 24) & 0xFF, (v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF


@dataclass
class Shape:
    type: str
    left: int
    top: int
    right: int
    bottom: int
    raw: bytes = b""
    # Sprite
    tex: tuple[int, int, int, int] | None = None
    texture: int = -1
    flip: int = 0
    blend: int = 0
    # Dialog
    child: int = -1
    # Sprite, MonoRect, MonoFrame, Text: colour; GouraudRect: four corner colours
    color: tuple[int, int, int, int] | None = None
    corners: tuple[tuple[int, int, int, int], ...] = ()
    palette: int = -1
    # Text / ScrollText
    font: int = -1
    align: int = 0
    size: int = 0
    text_kind: int = 0
    text_id: int = -1

    @property
    def width(self) -> int:
        return self.right - self.left

    @property
    def height(self) -> int:
        return self.bottom - self.top


@dataclass
class DlgObject:
    name: str
    shape: Shape
    control: str


@dataclass
class Dialog:
    index: int
    name: str
    shape: Shape
    control: str
    objects: list[DlgObject] = field(default_factory=list)

    def object(self, name: str) -> DlgObject:
        for o in self.objects:
            if o.name == name:
                return o
        raise KeyError(f"{self.name}: no object {name!r}")


@dataclass
class Drb:
    textures: list[tuple[str, str]]
    dialogs: list[Dialog]

    def dialog(self, name: str) -> Dialog:
        for d in self.dialogs:
            if d.name == name:
                return d
        raise KeyError(f"no dialog {name!r}")

    def texture_name(self, index: int) -> str:
        return self.textures[index][0]


def _parse_shape(type_name: str, data: bytes) -> Shape:
    if len(data) < 8:
        raise DrbError(f"{type_name}: shape data too short ({len(data)} bytes)")
    left, top, right, bottom = struct.unpack_from("<4h", data, 0)
    s = Shape(type_name, left, top, right, bottom, raw=bytes(data))
    rest = len(data) - 8
    if type_name == "Sprite" and rest >= 20:
        s.tex = struct.unpack_from("<4h", data, 8)
        s.texture, = struct.unpack_from("<h", data, 16)
        s.flip, s.blend = data[18], data[19]
        s.color = rgba_from_u32(struct.unpack_from("<I", data, 24)[0])
    elif type_name == "Dialog" and rest >= 2:
        s.child, = struct.unpack_from("<h", data, 8)
    elif type_name in ("MonoRect", "MonoFrame") and rest >= 12:
        s.blend, _, s.palette, _ = struct.unpack_from("<4H", data, 8)
        s.color = rgba_from_u32(struct.unpack_from("<I", data, 16)[0])
    elif type_name == "GouraudRect" and rest >= 20:
        s.blend, = struct.unpack_from("<H", data, 8)
        s.corners = tuple(rgba_from_u32(v) for v in struct.unpack_from("<4I", data, 12))
    elif type_name in ("Text", "ScrollText") and rest >= 22:
        _, _, s.palette, _ = struct.unpack_from("<4H", data, 8)
        s.color = rgba_from_u32(struct.unpack_from("<I", data, 16)[0])
        s.font, s.align, s.size, _, s.text_kind = struct.unpack_from("<5H", data, 20)
        if s.text_kind == 76 and len(data) >= 36:
            s.text_id, = struct.unpack_from("<i", data, 32)
    return s


def parse(data: bytes) -> Drb:
    if data[:4] != b"DRB\0":
        raise DrbError("not a DRB file")
    sections: dict[str, tuple[int, int, int]] = {}
    o = 16
    while True:
        if o + 16 > len(data):
            raise DrbError("truncated section header")
        tag = data[o:o + 4].rstrip(b"\0").decode("ascii", "replace")
        size, count, _ = struct.unpack_from("<III", data, o + 4)
        if o + 16 + size > len(data):
            raise DrbError(f"section {tag} runs past the end")
        sections[tag] = (o + 16, size, count)
        if tag == "END":
            break
        o = (o + 16 + size + 15) & ~15
    for tag in ("STR", "TEXI", "SHPR", "CTPR", "SHAP", "CTRL", "DLGO", "DLG"):
        if tag not in sections:
            raise DrbError(f"missing section {tag}")
    str_base, str_size, _ = sections["STR"]
    cache: dict[int, str] = {}

    def string(off: int) -> str:
        if off in cache:
            return cache[off]
        if not 0 <= off < str_size:
            raise DrbError(f"string offset {off} outside STR")
        b = str_base + off
        e = b
        while e + 1 < str_base + str_size and data[e:e + 2] != b"\0\0":
            e += 2
        cache[off] = data[b:e].decode("utf-16le")
        return cache[off]

    tb, _, tn = sections["TEXI"]
    textures = [(string(a), string(b)) for a, b, _, _ in (struct.unpack_from("<4I", data, tb + 16 * i) for i in range(tn))]

    shpr_base, shpr_size, _ = sections["SHPR"]
    sb, _, sn = sections["SHAP"]
    shap = [struct.unpack_from("<II", data, sb + 8 * i) for i in range(sn)]
    starts = sorted({o for _, o in shap} | {shpr_size})
    end_of = {s: starts[i + 1] for i, s in enumerate(starts[:-1])}

    def shape_at(byte_off: int) -> Shape:
        if byte_off % 8 or not 0 <= byte_off // 8 < sn:
            raise DrbError(f"bad SHAP offset {byte_off}")
        t, o = shap[byte_off // 8]
        return _parse_shape(string(t), data[shpr_base + o:shpr_base + end_of[o]])

    cb, _, cn = sections["CTRL"]

    def control_at(byte_off: int) -> str:
        if byte_off % 8 or not 0 <= byte_off // 8 < cn:
            raise DrbError(f"bad CTRL offset {byte_off}")
        return string(struct.unpack_from("<II", data, cb + byte_off)[0])

    ob, _, on = sections["DLGO"]

    def dlgo_at(byte_off: int) -> DlgObject:
        if byte_off % 32 or not 0 <= byte_off // 32 < on:
            raise DrbError(f"bad DLGO offset {byte_off}")
        name, so, co = struct.unpack_from("<3I", data, ob + byte_off)
        return DlgObject(string(name), shape_at(so), control_at(co))

    db, _, dn = sections["DLG"]
    dialogs = []
    for i in range(dn):
        v = struct.unpack_from("<10I", data, db + 64 * i)
        dlg = Dialog(i, string(v[0]), shape_at(v[1]), control_at(v[2]))
        dlg.objects = [dlgo_at(v[9] + 32 * k) for k in range(v[8])]
        dialogs.append(dlg)
    return Drb(textures, dialogs)


def load(path: Path) -> Drb:
    """`path` is menu.drb (plain) or menu.drb.dcx."""
    raw = Path(path).read_bytes()
    if raw[:4] == b"DCX\0":
        from soulstruct.dcx import decompress
        raw = decompress(raw)[0]
    return parse(raw)
