#!/usr/bin/env python3
"""Build isolated PSX world assets, preserving Standard characters and textures."""
import argparse
from pathlib import Path
from dsconv.world_style import build_scene_bundle


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    for name in ('source','out','cache','tex3ds'):
        ap.add_argument('--'+name,type=Path,required=True)
    a=ap.parse_args()
    report=build_scene_bundle(a.source,a.out,a.tex3ds,a.cache)
    for group in ('scenes','characters'):
        rows=report[group] if group=='scenes' else report[group]['models']
        for path,s in rows.items():print(path,s['source_triangles'],'->',s['triangles'],'triangles',flush=True)
    print('bundle SHA-256',report['bundle_sha256'])


if __name__=='__main__':main()
