"""The treasure_visuals scope of the tracked treasure tables.

Production ran dsconv.treasure_visuals with a scope file that is not in the repository, and the header
that run wrote was extended by hand later. The scope is exactly the anchors and lots of the tracked
header (src/visuals/treasure_source_tables.h), so it is read back from there: with it the converter
writes the production texture and a header identical to the tracked one.

usage: treasure_scope.py <treasure_source_tables.h> <scope.json>
"""
from __future__ import annotations

import argparse
import json
import re
from pathlib import Path


def scope_from_header(text: str) -> dict:
    lots_block = text.split("constexpr Lot kLots[]={", 1)[1].split("};", 1)[0]
    anchors_block = text.split("constexpr Anchor kAnchors[]={", 1)[1].split("};", 1)[0]
    lots = [int(m[1]) for m in re.finditer(r"\{(\d+),(\d+)\}", lots_block)]
    static = []
    for m in re.finditer(r'\{(\d+),(\d+),(\d+),(\d+),"([^"]+)"', anchors_block):
        record = {"map": int(m[1]), "part": m[5], "lot": int(m[2]), "flag": int(m[3])}
        if int(m[4]):
            record["opened_flag"] = int(m[4])
        static.append(record)
    if not static or not lots:
        raise ValueError("no treasure anchors or lots in the header")
    return {"static": static, "lots": lots}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("header", type=Path)
    parser.add_argument("out", type=Path)
    args = parser.parse_args()
    scope = scope_from_header(args.header.read_text(encoding="utf-8"))
    args.out.write_text(json.dumps(scope, separators=(",", ":")), encoding="utf-8")
    print(json.dumps({"anchors": len(scope["static"]), "lots": len(scope["lots"])}))


if __name__ == "__main__":
    main()
