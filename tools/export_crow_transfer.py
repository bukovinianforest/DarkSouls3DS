#!/usr/bin/env python3
"""Add the original crow transfer to a NEW private copy of an accepted asset root."""
import argparse
import json
from pathlib import Path
import shutil
import sys
sys.path.insert(0,str(Path(__file__).resolve().parent/'asset_converter'))
from dsconv.crow_transfer import export,export_crow,visibility_header

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--source',type=Path,required=True)
    parser.add_argument('--accepted-assets',type=Path,required=True)
    parser.add_argument('--output',type=Path,required=True)
    parser.add_argument('--cache',type=Path,required=True)
    parser.add_argument('--tex3ds',type=Path,required=True)
    parser.add_argument('--visibility-header',type=Path,required=True)
    args=parser.parse_args()
    if args.output.exists():parser.error('output must not exist; preserve previous bundle/evidence')
    shutil.copytree(args.accepted_assets,args.output)
    report=export(args.source,args.output,args.cache)
    report['crow_model']=export_crow(args.source,args.output,args.cache,args.tex3ds)
    args.visibility_header.write_text(visibility_header(report))
    (args.output.parent/'crow-conversion.json').write_text(json.dumps(report,indent=2,default=str)+'\n')
if __name__=='__main__':main()
