#!/usr/bin/env bash
# Local proprietary title data stays outside the CIA/source. Use a NEW bundle destination.
set -euo pipefail
source "$(dirname "$0")/env.sh"
if [ "$#" -ne 2 ]; then
    echo "usage: $0 <Dark Souls Remastered directory> <new-output-directory>" >&2
    exit 2
fi
if [ -e "$2/title.dsu" ] || [ -e "$2/title.dsb" ]; then
    echo "error: refusing to overwrite an existing title pack; choose a new output directory" >&2
    exit 1
fi
export PYTHONNOUSERSITE=1
export OPENBLAS_NUM_THREADS=1
export PYTHONPATH="$ROOT/tools/asset_converter${PYTHONPATH:+:$PYTHONPATH}"
"$PYTHON" -m dsconv.ui.title_convert --game-dir "$1" --out "$2"
