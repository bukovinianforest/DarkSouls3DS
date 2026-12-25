"""Skinned MSB objects that never move: corpses with an item (o0500, 136 on 14 maps), people turned to crystal (o0101).

The map converter draws objects as plain geometry, and a skinned one without its pose is a T-pose. An object whose default
animation is a still pose is drawn in that pose; one that moves stays with the animated objects.
"""
from __future__ import annotations

import numpy as np


def clip_poses(anibnd, clip: int) -> list[dict[str, np.ndarray]] | None:
    """Matrix of every bone of the HKX skeleton in the space of the model, a dict for each frame; None without the clip."""
    from soulstruct.havok.fromsoft.darksouls1r import AnimationHKX, SkeletonHKX
    from .character import _anim_id, mat4
    entry = next((e for e in anibnd.entries if e.name.lower().endswith(".hkx") and "skeleton" not in e.name.lower()
                  and _anim_id(e.name) == clip), None)
    if entry is None:
        return None
    skeleton = next(e for e in anibnd.entries if "skeleton" in e.name.lower()).to_binary_file(SkeletonHKX).skeleton
    names = [b.name for b in skeleton.bones]
    parents = [names.index(b.parent.name) if b.parent is not None else -1 for b in skeleton.bones]
    rest = skeleton.get_reference_poses()
    container = entry.to_binary_file(AnimationHKX).animation_container
    frames = (container if container.is_interleaved else container.to_interleaved_container()).interleaved_data
    track = container.get_track_bone_indices()
    out = []
    for frame in frames:
        poses = [rest[n] for n in names]
        for i, bone in enumerate(track):
            if bone >= 0:
                poses[bone] = frame[i]
        world: dict[int, np.ndarray] = {}

        def matrix(i: int) -> np.ndarray:
            if i not in world:
                p = poses[i]
                own = mat4(list(p.translation), p.rotation.to_matrix3()[:, :], list(p.scale))
                world[i] = matrix(parents[i]) @ own if parents[i] >= 0 else own
            return world[i]
        out.append({name: matrix(i) for i, name in enumerate(names)})
    return out


def still_pose(anibnd, clip: int) -> dict[str, np.ndarray] | None:
    """The pose of a clip that does not move; None for another clip."""
    poses = clip_poses(anibnd, clip) if clip >= 0 else None
    if not poses or any(not np.allclose(pose[n], poses[0][n], atol=1e-4, rtol=0) for pose in poses[1:] for n in pose):
        return None
    return poses[0]


def apply_pose(flver, pose: dict[str, np.ndarray]) -> None:
    """Moves the vertices of the skinned meshes of `flver` into the pose, in place."""
    from .character import mat4
    bind = [mat4(list(t), r[:, :], list(s)) for t, r, s in flver.get_bone_tree().get_bone_armature_space_transforms()]
    world: dict[int, np.ndarray] = {}

    def matrix(i: int) -> np.ndarray:  # a bone the skeleton lacks follows its parent
        if i not in world:
            bone = flver.bones[i]
            up = bone.parent_bone_index
            world[i] = pose[bone.name] if bone.name in pose else \
                matrix(up) @ np.linalg.inv(bind[up]) @ bind[i] if up >= 0 else bind[i]
        return world[i]
    move = np.array([matrix(i) @ np.linalg.inv(bind[i]) for i in range(len(bind))])
    for mesh in flver.meshes:
        v = mesh.vertices
        if not mesh.is_dynamic or "bone_weights" not in v.dtype.names:
            raise ValueError("a mesh without bone weights")
        palette = np.asarray(mesh.bone_indices, int)
        bone = palette[np.clip(np.asarray(v["bone_indices"], int)[:, :4], 0, len(palette) - 1)]
        weight = np.asarray(v["bone_weights"], float)[:, :4]
        weight /= np.maximum(weight.sum(1, keepdims=True), 1e-9)
        blend = np.einsum("nk,nkij->nij", weight, move[bone])
        v["position"][:, :3] = np.einsum("nij,nj->ni", blend[:, :3, :3], np.asarray(v["position"], float)[:, :3]) + blend[:, :3, 3]
        v["normal"][:, :3] = np.einsum("nij,nj->ni", blend[:, :3, :3], np.asarray(v["normal"], float)[:, :3])


class PosedObjects:
    """The posed models of one map, made once for each (model, default animation)."""

    def __init__(self, obj_dir):
        self.obj_dir, self.models = obj_dir, {}

    def get(self, name: str, clip: int):
        """ModelData of the object in its default pose; None when it moves or has no such clip."""
        from soulstruct.containers import Binder
        from .flver_import import load_model
        from .flver_reader import read_flver
        if (name, clip) not in self.models:
            model = None
            entries = Binder.from_path(self.obj_dir / f"{name}.objbnd.dcx").entries if clip >= 0 else []
            animations = next((e.data for e in entries if e.name.lower().endswith(".anibnd")), None)
            pose = still_pose(Binder.from_bytes(animations), clip) if animations is not None else None
            if pose is not None:
                flver = read_flver(next(e.data for e in entries if e.name.lower().endswith(".flver")), from_bytes=True)
                apply_pose(flver, pose)
                model = load_model(flver, f"{name}@{clip}")
                model.skinned = False
            self.models[name, clip] = model
        return self.models[name, clip]
