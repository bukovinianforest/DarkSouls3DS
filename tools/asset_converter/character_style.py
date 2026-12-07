#!/usr/bin/env python3
"""Build optional PSX Knight/Hollow DSA assets from a complete converted bundle."""
import argparse
from pathlib import Path
from dsconv.character_style import build_character_bundle


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--source", type=Path, required=True)
    ap.add_argument("--out", type=Path, required=True)
    ap.add_argument("--cache", type=Path, required=True)
    ap.add_argument("--tex3ds", type=Path, required=True)
    ap.add_argument("--models", default="c0000,c2500")
    args = ap.parse_args()
    report = build_character_bundle(args.source, args.out, args.tex3ds, args.cache, tuple(args.models.split(",")))
    for name, stats in report["models"].items():
        print(f"{name}: {stats['source_triangles']} -> {stats['triangles']} triangles; target met={stats['target_met']}")
    print("bundle SHA-256", report["bundle_sha256"])


if __name__ == "__main__":
    main()
