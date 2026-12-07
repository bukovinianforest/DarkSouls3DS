#!/usr/bin/env python3
"""Check the HOME Menu artwork inside a built CIA against the files it was built from.

    check_cia_artwork.py CIA --smdh SMDH [--banner BNR] [--icon-smdh REF]

- the ExeFS "icon" must be the SMDH byte for byte;
- with --banner the ExeFS "banner" must be that file; without it the CIA must have no banner;
- with --icon-smdh (an SMDH that smdhtool made from the expected icon PNG) the 24x24 and 48x48 icon
  data of the SMDH must match it, so a build that fell back to another icon is refused.

Prints one JSON object; exits 1 on any mismatch. Used by scripts/build_cia.sh.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import sys
from pathlib import Path

from cia_info import CiaError, read_exefs  # noqa: E402

SMDH_SIZE = 0x36C0
ICON_DATA = slice(0x2040, SMDH_SIZE)  # small 24x24 then large 48x48 RGB565 icon (3dbrew "SMDH")
TITLE_COUNT = 16


def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def smdh_titles(smdh: bytes) -> set[tuple[str, str, str]]:
    titles = set()
    for i in range(TITLE_COUNT):
        entry = smdh[8 + 0x200 * i:8 + 0x200 * (i + 1)]
        short, long_, publisher = (entry[a:b].decode("utf-16-le").split("\0", 1)[0]
                                   for a, b in ((0, 0x80), (0x80, 0x180), (0x180, 0x200)))
        titles.add((short, long_, publisher))
    return titles


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n", 1)[0])
    ap.add_argument("cia", type=Path)
    ap.add_argument("--smdh", type=Path, required=True)
    ap.add_argument("--banner", type=Path)
    ap.add_argument("--icon-smdh", type=Path)
    args = ap.parse_args()
    problems = []
    try:
        exefs = read_exefs(args.cia)
    except CiaError as e:
        print(json.dumps({"status": "FAIL", "problems": [str(e)]}))
        return 1
    smdh = args.smdh.read_bytes()
    icon = exefs.get("icon", b"")
    if icon != smdh:
        problems.append("ExeFS icon differs from the SMDH it was built from")
    if len(smdh) != SMDH_SIZE or smdh[:4] != b"SMDH":
        problems.append("the SMDH is not a 0x36C0-byte SMDH")
    banner = exefs.get("banner")
    if args.banner:
        if banner != args.banner.read_bytes():
            problems.append("ExeFS banner is missing or differs from the banner file")
    elif banner is not None:
        problems.append("the CIA has a banner although none was given")
    if args.icon_smdh and smdh[ICON_DATA] != args.icon_smdh.read_bytes()[ICON_DATA]:
        problems.append("SMDH icon data differs from the expected icon")
    result = {"status": "FAIL" if problems else "PASS", "problems": problems, "cia_sha256": sha(args.cia.read_bytes()),
              "exefs": {name: {"bytes": len(data), "sha256": sha(data)} for name, data in sorted(exefs.items())},
              "smdh_sha256": sha(smdh), "titles": sorted(smdh_titles(smdh)) if len(smdh) == SMDH_SIZE else [],
              "banner_sha256": sha(banner) if banner is not None else None,
              "icon_checked_against": str(args.icon_smdh) if args.icon_smdh else None}
    print(json.dumps(result, indent=1))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
