"""CI-only synthetic asset bundle: the converter's fixture map plus tex3ds textures for it.

Runs in the converter environment:
    python -m build_system.synthetic <asset root> <tex3ds>

Exercises the real scene/collision writers and tex3ds on every host without any game file.
The result is test data with no game content; it is not a playable bundle.
"""
from __future__ import annotations

import subprocess
import sys
from pathlib import Path


def main(argv: list[str]) -> int:
    asset_root, tex3ds = Path(argv[0]), Path(argv[1])
    root = Path(__file__).resolve().parents[2]
    sys.path.insert(0, str(root / "tests" / "fixtures"))
    import make_fixture  # noqa: E402
    from dsconv import formats as F  # noqa: E402
    from PIL import Image  # noqa: E402

    map_dir = asset_root / "maps" / "fixture"
    map_dir.mkdir(parents=True, exist_ok=True)
    make_fixture.build(map_dir)
    scene = F.read_container((map_dir / "scene.dsm").read_bytes(), F.SCENE_MAGIC, F.SCENE_VERSION)
    entries = {row[0].split(b"\0", 1)[0].decode("ascii"): row for row in scene.section("TEXT", F.TEXTURE_ENTRY)}
    tex3ds_format = {F.GPU_ETC1: "etc1", F.GPU_ETC1A4: "etc1a4", F.GPU_RGB565: "rgb565", F.GPU_RGBA8: "rgba8888",
                     F.GPU_RGBA4: "rgba4444", F.GPU_L8: "l8"}
    textures = map_dir / "textures"
    textures.mkdir(exist_ok=True)
    work = asset_root.parent / "synthetic-png"
    work.mkdir(parents=True, exist_ok=True)
    for i, (name, row) in enumerate(sorted(entries.items())):
        width, height, fmt = row[1], row[2], row[3]
        png = work / f"{name}.png"
        image = Image.new("RGB", (width, height))
        image.putdata([((x * 8 + i * 40) % 256, (y * 8) % 256, 128) for y in range(height) for x in range(width)])
        image.save(png)
        subprocess.run([str(tex3ds), "-f", tex3ds_format[fmt], "-z", "none", "-o", str(textures / f"{name}.t3x"),
                        str(png)], check=True, stdout=subprocess.DEVNULL)
    names = sorted(entries)
    print(f"synthetic map: {len(names)} textures")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
