"""Map FromSoftware MTD material definitions to the few PICA200 material types the runtime supports.

The MTD file name encodes the shader features ([D]iffuse, [S]pecular, [B]ump, [L]ightmap, [M]ulti-
texture, [n]o lighting) and modifiers (_Alp alpha test, _Edge alpha-tested cards, _Add additive).
Specular and normal maps are dropped: the PICA200 has no budget for them at 30 FPS. (A character
material whose colour is in g_Specular over a black g_Diffuse gets a derived diffuse texture: see
material_source.specular_base_colour.)
"""
from __future__ import annotations

import re
from dataclasses import dataclass, field
from pathlib import PureWindowsPath

from . import formats as F

BLACK_LIGHTMAP = "__black"   # a builtin of the pipeline: adds nothing to the ambient light
UNLIT_HINTS = ("[dn]", "sky", "cloud", "mountains", "light_shaft", "bg_shaft")


@dataclass(frozen=True)
class MaterialKey:
    """Everything that makes two meshes render differently."""
    type: int
    blend: int
    cull: int
    pass_: int
    diffuse: str            # lower-case texture stems
    lightmap: str
    diffuse2: str
    mtd: str = field(compare=False, hash=False)  # first MTD seen; informational only
    sway: int = 0           # F.SWAY_*: which way the wind moves it, set when the mesh is placed; F.FLOW_SHIFT


@dataclass
class MeshMaterialInfo:
    key: MaterialKey | None
    skip_reason: str = ""
    lightmap_uv: int = 1    # FLVER UV set feeding texcoord1
    diffuse2_uv: int = 1    # FLVER UV set feeding texcoord2
    specular: str = ""      # g_Specular stem; the port draws none, source_look needs what it reflects


def texture_stem(path: str) -> str:
    if not path:
        return ""
    return PureWindowsPath(path).stem.lower()


def classify(mtd_path: str, textures: dict[str, str], backface_culling: bool, uv_count: int) -> MeshMaterialInfo:
    """`textures` maps FLVER texture type (g_Diffuse, ...) to texture stem."""
    mtd = PureWindowsPath(mtd_path).name
    m = mtd.lower()
    diffuse = textures.get("g_Diffuse", "")
    if not diffuse:
        return MeshMaterialInfo(None, f"no diffuse texture ({mtd})")
    lightmap = textures.get("g_Lightmap", "")
    diffuse2 = textures.get("g_Diffuse_2", "")
    multi = "[ml]" in m or bool(diffuse2)

    if any(h in m for h in UNLIT_HINTS):
        mtype = F.MAT_UNLIT
        lightmap = diffuse2 = ""
    elif lightmap and diffuse2 and uv_count >= 3:
        mtype = F.MAT_LIGHTMAP_BLEND2
    elif lightmap and uv_count >= 2:
        mtype = F.MAT_LIGHTMAP
        diffuse2 = ""
    elif diffuse2 and not lightmap and uv_count >= 2:
        # Without its second layer a patch of ground ends in a hard edge where it should grow into its neighbour.
        mtype, lightmap = F.MAT_LIGHTMAP_BLEND2, BLACK_LIGHTMAP
    else:
        mtype = F.MAT_LIT
        lightmap = diffuse2 = ""

    if m.endswith("_add.mtd") or "_add" in m:
        blend = F.BLEND_ADD
    elif "[we]" in m or "glass" in m or "cloud" in m:
        blend = F.BLEND_ALPHA       # downgraded to opaque later if the texture has no alpha
    elif re.search(r"_alp|_edge|foliage", m):
        blend = F.BLEND_ALPHATEST
    else:
        blend = F.BLEND_OPAQUE

    cull = 0 if backface_culling else 1
    pass_ = F.PASS_TRANSPARENT if blend in (F.BLEND_ALPHA, F.BLEND_ADD) else F.PASS_OPAQUE
    key = MaterialKey(mtype, blend, cull, pass_, diffuse, lightmap, diffuse2, mtd)
    # [ML] meshes: uv_0 diffuse, uv_1 diffuse 2, uv_2 lightmap. [L] meshes: uv_0 diffuse, uv_1 lightmap.
    if mtype == F.MAT_LIGHTMAP_BLEND2:
        return MeshMaterialInfo(key, lightmap_uv=0 if lightmap == BLACK_LIGHTMAP else 2, diffuse2_uv=1)
    if mtype == F.MAT_LIGHTMAP and multi and uv_count >= 3:
        return MeshMaterialInfo(key, lightmap_uv=2)
    return MeshMaterialInfo(key)
