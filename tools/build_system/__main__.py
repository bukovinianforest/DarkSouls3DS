"""Entry point: `python tools/build_system [args]` or `python -m build_system` with tools/ on the path.

build.sh, build.ps1 and build.bat all end here, so Windows and Linux run one pipeline.
"""
from __future__ import annotations

import sys
from pathlib import Path

if __package__ in (None, ""):
    sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
    from build_system.cli import main
else:
    from .cli import main

if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
