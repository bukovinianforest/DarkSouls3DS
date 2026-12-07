"""Portable adapter for Soulstruct's existing, size-checked DSR layout repairs.

On POSIX, Material.mat_def_name may still contain the complete Windows MTD path.
The upstream repair table is keyed by basenames, so known 60-byte layouts are missed.
Normalize only during its lookup; retain the original source paths in the loaded model.
No third-party files or source assets are modified, and no layout is guessed here.
"""
from pathlib import PureWindowsPath
from threading import RLock

from soulstruct.flver import FLVER, core

_lock = RLock()


def read_flver(source, *, from_bytes=False):
    with _lock:
        original = core.check_ds1_layouts

        def portable(layouts, headers, meshes):
            saved = {id(m.material): (m.material, m.material.mat_def_path) for m in meshes}
            try:
                for material, path in saved.values():
                    material.mat_def_path = PureWindowsPath(path).name
                return original(layouts, headers, meshes)
            finally:
                for material, path in saved.values():
                    material.mat_def_path = path

        core.check_ds1_layouts = portable
        try:
            return FLVER.from_bytes(source) if from_bytes else FLVER.from_path(source)
        finally:
            core.check_ds1_layouts = original
