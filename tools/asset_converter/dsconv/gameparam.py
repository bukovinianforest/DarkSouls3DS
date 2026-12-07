"""GameParam reading driven by the game's own PARAMDEF definitions.

Soulstruct 2.6 ships typed row classes for only a few DSR param types, and `GameParamBND` fails on
DSR (`KeyError 'EquipParamWeapon'`). Its `ParamDef` parser does read `paramdef/paramdef.paramdefbnd.dcx`
correctly, so rows are decoded here from those field definitions (sizes, bit fields, arrays).

DS1 PARAM layout (verified on all 41 GameParam tables, see `scan_gameparam`):
  0x00 u32 name-strings offset, 0x04 u16 data offset, 0x06 u16, 0x08 u16, 0x0A u16 row count,
  0x0C char[32] param type (space padded), 0x30 row headers: (u32 id, u32 data offset, u32 name offset).
Bit fields are packed LSB first inside a storage unit of the field's byte size; a unit is closed when
the next field is not a bit field of the same size or does not fit.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass, field
from pathlib import Path


@dataclass
class ParamTable:
    name: str
    param_type: str
    rows: dict[int, dict] = field(default_factory=dict)
    row_size: int = 0
    stride_ok: bool = True


class GameParamError(ValueError):
    pass


def load_paramdefs(game_root: Path) -> dict:
    from soulstruct.base.params.paramdef.core import ParamDef
    from soulstruct.containers import Binder
    bnd = Binder.from_path(game_root / "paramdef" / "paramdef.paramdefbnd.dcx")
    out = {}
    for e in bnd.entries:
        d = ParamDef.from_bytes(e.data)
        out[d.param_type] = d
    return out


def _fmt_char(f) -> str:
    fmt = (f.py_fmt or "").lstrip("<")
    if fmt:
        return fmt
    return {1: "B", 2: "H", 4: "I"}.get(f.size, f"{f.size}s")


def _clean(name: str) -> str:
    """'vowType0:1' -> 'vowType0', 'pad[3]' -> 'pad'."""
    return name.split(":")[0].split("[")[0].strip()


def decode_row(paramdef, data: bytes, offset: int) -> tuple[dict, int]:
    """Decode one row; returns (values, bytes consumed). `size` already includes array length."""
    values = {}
    pos = offset
    unit_size = 0      # bytes of the open bit-field unit (0 = none)
    unit_val = 0
    bits_used = 0
    for f in paramdef.fields.values():
        if f.bit_count is not None and f.bit_count > 0 and f.length == 1:
            usize = f.size
            if unit_size != usize or bits_used + f.bit_count > usize * 8:
                if unit_size:
                    pos += unit_size
                unit_size = usize
                unit_val = int.from_bytes(data[pos:pos + usize], "little")
                bits_used = 0
            values[_clean(f.name)] = (unit_val >> bits_used) & ((1 << f.bit_count) - 1)
            bits_used += f.bit_count
            continue
        if unit_size:
            pos += unit_size
            unit_size = 0
            bits_used = 0
        n = f.size
        key = _clean(f.name)
        if f.length > 1 or "dummy" in getattr(f.display_type, "__name__", ""):
            values[key] = data[pos:pos + n]
        else:
            ch = _fmt_char(f)
            values[key] = struct.unpack_from("<" + ch, data, pos)[0] if not ch.endswith("s") else data[pos:pos + n]
        pos += n
    if unit_size:
        pos += unit_size
    return values, pos - offset


def read_param(data: bytes, paramdefs: dict, name: str = "") -> ParamTable:
    count = struct.unpack_from("<H", data, 0x0A)[0]
    ptype = data[0x0C:0x2C].split(b"\0")[0].decode("ascii", "replace").strip()
    if ptype not in paramdefs:
        raise GameParamError(f"{name}: no PARAMDEF for {ptype}")
    pdef = paramdefs[ptype]
    table = ParamTable(name, ptype, row_size=pdef.get_total_size())
    headers = [struct.unpack_from("<3I", data, 0x30 + 12 * i) for i in range(count)]
    offsets = sorted(h[1] for h in headers)
    for a, b in zip(offsets, offsets[1:]):
        if b - a != table.row_size:
            table.stride_ok = False
            break
    for rid, off, _name_off in headers:
        if off + table.row_size > len(data):
            raise GameParamError(f"{name}: row {rid} beyond end of file")
        values, used = decode_row(pdef, data, off)
        if used != table.row_size:
            raise GameParamError(f"{name}: decoded {used} bytes, PARAMDEF size {table.row_size}")
        table.rows[rid] = values
    return table


def scan_gameparam(game_root: Path) -> tuple[dict[str, ParamTable], dict]:
    """Decode every table of GameParam.parambnd; returns (tables, report)."""
    from soulstruct.containers import Binder
    paramdefs = load_paramdefs(game_root)
    bnd = Binder.from_path(game_root / "param" / "GameParam" / "GameParam.parambnd.dcx")
    tables, report = {}, {"paramdefs": len(paramdefs), "tables": {}}
    for e in bnd.entries:
        name = e.name.replace("\\", "/").split("/")[-1].removesuffix(".param")
        try:
            t = read_param(bytes(e.data), paramdefs, name)
            tables[name] = t
            report["tables"][name] = {"type": t.param_type, "rows": len(t.rows), "row_size": t.row_size,
                                      "stride_matches_paramdef": t.stride_ok}
        except Exception as ex:
            report["tables"][name] = {"error": f"{type(ex).__name__}: {ex}"}
    return tables, report


def npc_display_mask(npc_row: dict) -> int:
    """modelDispMask0..15 (one bit each) -> mask; FLVER materials named '#NN#' are shown when bit NN is set."""
    mask = 0
    for i in range(32):
        v = npc_row.get(f"modelDispMask{i}")
        if v is None:
            break
        if v:
            mask |= 1 << i
    return mask
