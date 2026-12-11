"""Extract the HOME Menu icon from the user's own DarkSoulsRemastered.exe (RT_GROUP_ICON).

Runs in the converter environment (needs Pillow):
    python -m build_system.home_icon <DarkSoulsRemastered.exe> <out.png> [<provenance.json>]

Same procedure as the private production package (December 5, 2026): the largest icon of the
first icon group, composited over opaque black, 48x48 RGB. The icon is original art and stays local:
it is written into the build directory only, never into the repository.
"""
from __future__ import annotations

import hashlib
import io
import json
import struct
import sys
from pathlib import Path


def group_icon(exe: bytes) -> tuple[int, bytes]:
    u16 = lambda o: struct.unpack_from("<H", exe, o)[0]  # noqa: E731
    u32 = lambda o: struct.unpack_from("<I", exe, o)[0]  # noqa: E731
    pe = u32(0x3C)
    if exe[pe:pe + 4] != b"PE\0\0":
        raise ValueError("not a PE executable")
    optional = pe + 24
    directory = optional + (112 if u16(optional) == 0x20B else 96)
    sections = optional + u16(pe + 20)

    def file_offset(rva: int) -> int:
        for i in range(u16(pe + 6)):
            s = sections + 40 * i
            start = u32(s + 12)
            if start <= rva < start + max(u32(s + 8), u32(s + 16)):
                return u32(s + 20) + rva - start
        raise ValueError("unmapped resource RVA")

    base = file_offset(u32(directory + 16))

    def entries(offset: int) -> list[tuple[int, int]]:
        o = base + offset
        return [(u32(o + 16 + i * 8), u32(o + 20 + i * 8)) for i in range(u16(o + 12) + u16(o + 14))]

    def resources(kind: int) -> dict[int, bytes]:
        target = dict(entries(0))[kind] & 0x7FFFFFFF
        result = {}
        for key, value in entries(target):
            language = entries(value & 0x7FFFFFFF)[0][1]
            data = base + language
            position = file_offset(u32(data))
            result[key] = exe[position:position + u32(data + 4)]
        return result

    icons, groups = resources(3), resources(14)
    group_id, group = next(iter(groups.items()))
    count = struct.unpack_from("<H", group, 4)[0]
    header = struct.pack("<HHH", 0, 1, count)
    data = b""
    for i in range(count):
        entry = group[6 + 14 * i:20 + 14 * i]
        payload = icons[struct.unpack_from("<H", entry, 12)[0]]
        header += entry[:8] + struct.pack("<II", len(payload), 6 + 16 * count + len(data))
        data += payload
    return group_id, header + data


def main(argv: list[str]) -> int:
    from PIL import Image

    exe_path, out_png = Path(argv[0]), Path(argv[1])
    exe = exe_path.read_bytes()
    group_id, ico = group_icon(exe)
    image = Image.open(io.BytesIO(ico))
    sizes = sorted(image.ico.sizes())
    # The group holds 4-, 8- and 24-bit images of each size. Pick the deepest explicitly: Pillow's
    # default choice changed between releases (13.0 returns the 4-bit one), production used 24-bit.
    largest = max(sizes)
    depth = max(e.bpp for e in image.ico.entry if (e.width, e.height) == largest)
    image = image.ico.getimage(largest, depth).convert("RGBA")
    background = Image.new("RGBA", image.size, (0, 0, 0, 255))
    background.alpha_composite(image)
    out_png.parent.mkdir(parents=True, exist_ok=True)
    background.convert("RGB").resize((48, 48), Image.LANCZOS).save(out_png)
    provenance = {"source": exe_path.name, "source_sha256": hashlib.sha256(exe).hexdigest(), "resource_type": 14,
                  "group": group_id, "sizes": [list(s) for s in sizes],
                  "pixels_sha256": hashlib.sha256(Image.open(out_png).convert("RGB").tobytes()).hexdigest()}
    if len(argv) > 2:
        Path(argv[2]).write_text(json.dumps(provenance, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(provenance))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
