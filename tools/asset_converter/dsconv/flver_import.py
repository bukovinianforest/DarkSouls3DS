"""Read FLVER models (via Soulstruct) into plain numpy arrays in model space.

Map pieces with several bones store each rigid mesh in the space of its bone, so the bind-pose bone
transform is applied here. Skinned (`is_dynamic`) meshes are already in model space (bind pose).
Coordinates stay in the game's left-handed space; `coords.py` converts after placement.
"""
from __future__ import annotations

import logging
from dataclasses import dataclass, field

import numpy as np
from soulstruct.flver import FLVER

from . import formats as F
from .materials import MeshMaterialInfo, classify, texture_stem

_LOG = logging.getLogger(__name__)


@dataclass
class MeshData:
    positions: np.ndarray       # (n, 3) float32
    normals: np.ndarray         # (n, 3) float32, unit length
    colors: np.ndarray          # (n, 4) float32 in [0, 1]
    uv0: np.ndarray             # (n, 2) float32, DirectX convention (v down)
    uv1: np.ndarray
    uv2: np.ndarray
    triangles: np.ndarray       # (m, 3) uint32, LOD0 face set
    material: MeshMaterialInfo
    mesh_index: int
    alpha_cutout: bool | None = None  # resolved diffuse alpha; None retains the source MTD classification


@dataclass
class ModelData:
    name: str
    meshes: list[MeshData] = field(default_factory=list)
    skipped: list[tuple[int, str, int]] = field(default_factory=list)  # (mesh index, reason, triangles)
    source_triangles: int = 0
    skinned: bool = False       # any mesh weighted to bones: needs a skeletal pose to look right


def _uv(verts: np.ndarray, idx: int) -> np.ndarray:
    name = f"uv_{idx}"
    if name in verts.dtype.names:
        return np.asarray(verts[name], dtype=np.float32)[:, :2]
    return np.zeros((len(verts), 2), dtype=np.float32)


def _lod0_face_set(mesh):
    for fs in mesh.face_sets:
        if fs.flags == 0:
            return fs
    return mesh.face_sets[0]


def _bone_matrices(flver: FLVER) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    transforms = flver.get_bone_tree().get_bone_armature_space_transforms()
    t = np.array([np.asarray(tr[0], dtype=np.float64) for tr in transforms]).reshape(-1, 3)
    r = np.array([np.asarray(tr[1][:, :], dtype=np.float64) for tr in transforms]).reshape(-1, 3, 3)
    s = np.array([np.asarray(tr[2], dtype=np.float64) for tr in transforms]).reshape(-1, 3)
    return t, r, s


def load_model(flver: FLVER, name: str, *, material_classifier=classify) -> ModelData:
    model = ModelData(name)
    model.skinned = any(m.is_dynamic for m in flver.meshes)
    bones_t = bones_r = bones_s = None
    if len(flver.bones) > 1:
        bones_t, bones_r, bones_s = _bone_matrices(flver)

    for mi, mesh in enumerate(flver.meshes):
        fs = _lod0_face_set(mesh)
        tris = fs.triangulate(mesh.can_use_0xffff_separators).astype(np.uint32)
        model.source_triangles += len(tris)
        if mesh.invalid_layout:
            model.skipped.append((mi, "vertex layout not understood by Soulstruct (DSR layout bug)", len(tris)))
            continue
        textures = {t.texture_type: texture_stem(t.path) for t in mesh.material.textures if t.path}
        verts = mesh.vertices
        uv_count = sum(1 for n in verts.dtype.names if n.startswith("uv_"))
        info = material_classifier(mesh.material.mat_def_path, textures, fs.use_backface_culling, uv_count)
        if info.key is None:
            model.skipped.append((mi, info.skip_reason, len(tris)))
            continue
        if len(tris) == 0:
            continue

        pos = np.asarray(verts["position"], dtype=np.float64)[:, :3]
        nrm = np.asarray(verts["normal"], dtype=np.float64)[:, :3] if "normal" in verts.dtype.names \
            else np.tile([0.0, 1.0, 0.0], (len(verts), 1))
        if bones_t is not None and not mesh.is_dynamic and mesh.bone_indices is not None \
                and len(mesh.bone_indices) > 0:
            local = verts["bone_indices"][:, 0] if "bone_indices" in verts.dtype.names \
                else np.zeros(len(verts), dtype=np.int64)
            local = np.clip(local.astype(np.int64), 0, len(mesh.bone_indices) - 1)
            gbone = np.asarray(mesh.bone_indices, dtype=np.int64)[local]
            if gbone.max() >= len(bones_t):
                _LOG.warning("%s mesh %d references missing bone; using model space", name, mi)
            else:
                r = bones_r[gbone]
                pos = bones_t[gbone] + np.einsum("nij,nj->ni", r, pos * bones_s[gbone])
                nrm = np.einsum("nij,nj->ni", r, nrm)
        lens = np.linalg.norm(nrm, axis=1, keepdims=True)
        nrm = np.where(lens > 1e-6, nrm / np.maximum(lens, 1e-6), [0.0, 1.0, 0.0])

        colors = np.asarray(verts["color_0"], dtype=np.float32) if "color_0" in verts.dtype.names \
            else np.ones((len(verts), 4), dtype=np.float32)
        if info.key.type == F.MAT_UNLIT:
            # [Dn] background materials (sky, clouds, mountains, light shafts) store transparency in the
            # vertex alpha; their RGB is not a colour multiplier (clouds would turn black).
            colors = colors.copy()
            colors[:, :3] = 1.0
        model.meshes.append(MeshData(
            positions=pos.astype(np.float32), normals=nrm.astype(np.float32),
            colors=np.clip(colors, 0.0, 1.0),
            uv0=_uv(verts, 0), uv1=_uv(verts, info.lightmap_uv), uv2=_uv(verts, info.diffuse2_uv),
            triangles=tris, material=info, mesh_index=mi,
        ))
    return model
