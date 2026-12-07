#!/usr/bin/env bash
# Shared environment detection for the build/convert scripts. Source it, do not execute it.
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
export ROOT

if [ -z "${DEVKITPRO:-}" ]; then
    if [ -d "$ROOT/third_party/devkitpro/devkitARM" ]; then
        DEVKITPRO="$ROOT/third_party/devkitpro"
    elif [ -d /opt/devkitpro/devkitARM ]; then
        DEVKITPRO=/opt/devkitpro
    fi
fi
if [ -n "${DEVKITPRO:-}" ]; then
    DEVKITPRO="$(cd "$DEVKITPRO" && pwd -P)"
    export DEVKITPRO
    export DEVKITARM="${DEVKITARM:-$DEVKITPRO/devkitARM}"
    export PATH="$DEVKITARM/bin:$DEVKITPRO/tools/bin:$PATH"
fi

PYTHON="${PYTHON:-$ROOT/tools/.venv/bin/python}"
export PYTHON

need() {
    # need <command> <hint>
    if ! command -v "$1" >/dev/null 2>&1; then
        echo "error: '$1' not found. $2" >&2
        return 1
    fi
}

check_devkitpro() {
    local ok=0
    if [ -z "${DEVKITPRO:-}" ]; then
        echo "error: devkitPro not found. Install it (https://devkitpro.org/wiki/Getting_Started, package 3ds-dev)" >&2
        echo "       or set DEVKITPRO=/path/to/devkitpro (or symlink it to third_party/devkitpro)." >&2
        return 1
    fi
    for f in "$DEVKITARM/bin/arm-none-eabi-g++" "$DEVKITPRO/tools/bin/picasso" "$DEVKITPRO/tools/bin/3dsxtool" \
             "$DEVKITPRO/tools/bin/smdhtool" "$DEVKITPRO/tools/bin/tex3ds" "$DEVKITPRO/libctru/lib/libctru.a" \
             "$DEVKITPRO/libctru/lib/libcitro3d.a" "$DEVKITPRO/cmake/3DS.cmake"; do
        if [ ! -e "$f" ]; then
            echo "error: missing devkitPro component: $f" >&2
            ok=1
        fi
    done
    return $ok
}
