"""Homeward Bone inventory icon: append the EquIcon of EquipParamGoods row 330 to ui/ui_original.dsu.

Production added it on 2026-12-04 with an untracked status-overlay script (the C2 resources of the
gameplay-complete candidate): dsconv.ui.ui_append.append_subset with the three icon sizes, packed into
unused pixels of an existing page, without GPU growth. The tracked UI manifest lists the Drake Sword but
not this item, so the recipe's own UI conversion leaves the Homeward Bone (an Asylum item) without an
icon. This port repeats that append on the recipe's skin. If the skin already holds the icon, it is
written unchanged.

Writes <out>/ui/ui_original.dsu and <out>/ui-icon.json.
"""
from __future__ import annotations

import argparse
import hashlib
import json
from pathlib import Path

GOODS = 330
ITEM = {"space": "goods", "id": GOODS, "use": "Homeward Bone (recipe port homeward_icon)"}


def build(game: Path, bundle: Path, out: Path) -> dict:
    from dsconv import formats as F
    from dsconv.ui import ui_convert as UC
    from dsconv.ui import ui_extract as UX
    from dsconv.ui.ui_append import append_subset

    if out.exists():
        raise ValueError(f"{out} exists; choose a fresh output")
    source = (bundle / "ui" / "ui_original.dsu").read_bytes()

    def icons(data: bytes) -> list:
        skin = F.read_container(data, UC.SKIN_MAGIC, UC.SKIN_VERSION)
        return [r for r in skin.section("ICON", UC.ICON) if (r[0], r[3]) == (UX.SPACES["goods"], GOODS)]

    manifest = UX.load_manifest()
    if icons(source):
        data, info = source, {"packing": "already present", "added_gpu_bytes": 0}
    else:
        subset = UX.Extracted()
        UX.Extractor(game, dict(manifest, icons=dict(manifest["icons"], items=[ITEM]))).icons(subset, True)
        data, info = append_subset(source, subset)
    added = icons(data)
    if len(added) != len(manifest["icons"]["sizes"]) or info["added_gpu_bytes"]:
        raise ValueError(f"Homeward Bone icon not appended: {added} {info['packing']}")
    (out / "ui").mkdir(parents=True)
    (out / "ui" / "ui_original.dsu").write_bytes(data)
    report = dict(info, source_sha256=hashlib.sha256(source).hexdigest(), sha256=hashlib.sha256(data).hexdigest(),
                  icons=[dict(space=r[0], size=chr(r[1]), sprite=r[2], id=r[3], icon_id=r[4]) for r in added])
    (out / "ui-icon.json").write_text(json.dumps(report, indent=1, default=str) + "\n", encoding="utf-8")
    return report


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    for name in ("game", "bundle", "out"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    report = build(args.game, args.bundle, args.out)
    print(json.dumps({k: report[k] for k in ("packing", "added_gpu_bytes", "icons", "sha256")}, default=str))


if __name__ == "__main__":
    main()
