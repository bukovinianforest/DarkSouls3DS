"""Combat data of an NPC model for the optional DSA sections CMB1, DMY1, ATK1 and BDV1.

Everything comes from the original files; nothing is derived from an id pattern:
- CMB1: the NpcParam row of the model's MSB instances (hp, team, turn speed, body capsule).
- ATK1: the BehaviorParam rows whose own `variationId` field equals the NpcParam row's
  behaviorVariationId. TAE type 1 events name a row by its behaviorJudgeId (event i32[2]). A row with
  refType 0 points at an AtkParam_Npc row, whose hit slots are capsules DmyPoly1 -> DmyPoly2 (a sphere
  when DmyPoly2 is -1; a slot with radius 0 or DmyPoly1 < 0 is unused).
- DMY1: the FLVER dummy points those hit slots name: the bone each follows (attach bone) and its
  position in the bind pose (relative to its parent bone).
- BDV1: the rigid bodies of the model's own Havok ragdoll (<model>.hkx in the chrbnd), each on the
  animation bone the file's hkaSkeletonMapper maps it to. Capsules/spheres; source boxes use
  explicitly reported enclosing capsules because BDV1 has no box primitive.

Positions are written in runtime model space of the bind pose (Z mirrored), like HITV and the vertices,
so the engine places them with the bones' skin matrices.
"""
from __future__ import annotations

import numpy as np
from types import SimpleNamespace

from . import coords
from . import formats as F

MAX_HITS = 4


class CombatDataError(ValueError):
    pass


def attached_dummy_source(part, bone: int, attachment, rotation=None):
    """A rigid weapon's dummy namespace, rebased onto its character attachment.

    Weapon dummy attach indices are not character skeleton indices (and may be
    -1). Their positions are relative to the weapon's own parent bones. Resolve
    those first, then use the same attachment/rotation as the assembled mesh.
    The caller must select one source part explicitly; coincident numeric refs
    in the character, shield and sword must never be merged heuristically.
    """
    from .character import mat4
    transforms = [mat4(list(t), r[:, :], list(s)) for t, r, s in
                  part.get_bone_tree().get_bone_armature_space_transforms()]
    m = np.asarray(attachment, dtype=np.float64)
    r = np.eye(3) if rotation is None else np.asarray(rotation, dtype=np.float64)
    if (bone < 0 or m.shape != (4, 4) or r.shape != (3, 3) or
            not np.isfinite(m).all() or not np.isfinite(r).all() or
            not np.allclose(r.T @ r, np.eye(3)) or not np.isclose(np.linalg.det(r), 1)):
        raise CombatDataError('invalid weapon dummy attachment')
    out = []
    for d in part.dummies:
        p = int(d.parent_bone_index)
        if p < -1 or p >= len(transforms):
            raise CombatDataError(f'weapon dummy {d.reference_id}: invalid parent bone {p}')
        v = np.asarray(list(d.translate), dtype=np.float64)
        if v.shape != (3,) or not np.isfinite(v).all():
            raise CombatDataError(f'weapon dummy {d.reference_id}: invalid position')
        if p >= 0:
            v = transforms[p][:3, :3] @ v + transforms[p][:3, 3]
        v = m[:3, :3] @ (r @ v) + m[:3, 3]
        out.append(SimpleNamespace(reference_id=int(d.reference_id), attach_bone_index=bone,
                                   parent_bone_index=-1, translate=v))
    return SimpleNamespace(dummies=out)


def _hk_transform(flat) -> np.ndarray:
    """hkTransform as stored: three rotation columns and the translation, each a 4-vector."""
    matrix = np.array(flat, dtype=np.float64).reshape(4, 4).T
    matrix[3] = 0, 0, 0, 1      # the fourth numbers of the columns are padding: c5230 has rubbish there
    return matrix


def _body_capsule(shape, depth=0):
    if depth>8:
        raise CombatDataError('ragdoll shape wrapper depth exceeds8')
    kind=type(shape).__name__
    if kind=='hkpSingleShapeContainer':return _body_capsule(shape.childShape,depth+1)
    if kind=='hkpConvexTranslateShape':
        a,b,r,approx=_body_capsule(shape.childShape,depth+1)
        t=np.array([float(v) for v in shape.translation][:3])
        return a+t,b+t,r,approx
    if kind=='hkpCapsuleShape':
        return np.array(list(shape.vertexA)[:3]),np.array(list(shape.vertexB)[:3]),float(shape.radius),False
    if kind=='hkpSphereShape':return np.zeros(3),np.zeros(3),float(shape.radius),False
    if kind=='hkpBoxShape':
        half=np.array([float(v) for v in shape.halfExtents][:3])
        if not np.all(np.isfinite(half)) or np.any(half<0):raise CombatDataError('invalid ragdoll box extents')
        axis=int(np.argmax(half));a=np.zeros(3);a[axis]=-half[axis];b=-a
        transverse=half.copy();transverse[axis]=0
        return a,b,float(np.linalg.norm(transverse))+float(shape.radius),True
    if kind=='hkpMoppBvTreeShape':  # a triangle mesh (the head of c4510): the capsule round its bounding box
        points=np.concatenate([np.array([list(v)[:3] for v in m.vertices]) for m in shape.child.childShape.meshstorage])
        low,high=points.min(axis=0),points.max(axis=0);half=(high-low)/2;centre=(high+low)/2
        axis=int(np.argmax(half));reach=np.zeros(3);reach[axis]=half[axis]
        return centre-reach,centre+reach,float(np.linalg.norm(np.delete(half,axis))),True
    raise CombatDataError(f'unsupported ragdoll shape {kind}')


def ragdoll_pairs(rag) -> list[tuple]:
    """(body, ragdoll bone) of a hkaRagdollInstance in bone order; c4510 has bones without a body."""
    bones = rag.skeleton.bones
    return [(rag.rigidBodies[b], bones[i]) for i, b in enumerate(rag.boneToRigidBodyMap) if b >= 0]


def ragdoll_bodies(chrbnd, model: str, fl_index: dict, bind_model: list, approximations=None) -> list[tuple]:
    """[(flver bone, a, b, radius, anim bone name)] in game space of the bind pose, from <model>.hkx."""
    import soulstruct.havok  # noqa: F401
    from soulstruct.havok.core import HKX

    e = next((e for e in chrbnd.entries if e.name.lower().endswith(f"{model}.hkx")), None)
    if e is None:
        return []
    variants = [v.variant for v in HKX.from_bytes(e.data).root.namedVariants]
    rag = next((v for v in variants if type(v).__name__ == "hkaRagdollInstance"), None)
    if rag is None:
        return []
    mapper = next((v.mapping for v in variants if type(v).__name__ == "hkaSkeletonMapper"
                   and v.mapping.skeletonB.name == rag.skeleton.name), None)
    if mapper is None:
        raise CombatDataError(f"{model}: ragdoll without a mapper to the animation skeleton")
    to_anim = {mapper.skeletonB.bones[m.boneB].name: mapper.skeletonA.bones[m.boneA].name
               for m in mapper.simpleMappings}
    mappings = {mapper.skeletonB.bones[m.boneB].name: m for m in mapper.simpleMappings}
    def qs_matrix(q):
        from .character import quat_to_matrix
        r=q.rotation
        matrix=np.eye(4)
        matrix[:3,:3]=quat_to_matrix((r.x,r.y,r.z,r.w)) @ np.diag(list(q.scale)[:3])
        matrix[:3,3]=list(q.translation)[:3]
        return matrix
    reference=[]
    for i,q in enumerate(mapper.skeletonA.referencePose):
        parent=mapper.skeletonA.parentIndices[i]
        reference.append((reference[parent] if parent>=0 else np.eye(4)) @ qs_matrix(q))
    out = []
    for rb, rbone in ragdoll_pairs(rag):
        anim = to_anim.get(rbone.name)
        M = _hk_transform(rb.motion.motionState.transform)
        if anim is None or anim not in fl_index:
            # A body the mapper does not drive (Ragdoll_Break_HIT of c5220) keeps its place at the nearest ancestor it does.
            index = rag.skeleton.bones.index(rbone)
            while index >= 0 and to_anim.get(rag.skeleton.bones[index].name) not in fl_index:
                index = rag.skeleton.parentIndices[index]
            if index < 0:
                raise CombatDataError(f"{model}: ragdoll body {rbone.name} maps to no FLVER bone")
            driver = rag.skeleton.bones[index].name
            anim = to_anim[driver]
            M = bind_model[fl_index[anim]] @ np.linalg.inv(reference[mappings[driver].boneA]) @ M
            out.append((fl_index[anim], *_placed_capsule(model, rbone.name, rb, M, approximations), anim))
            continue
        bone = fl_index[anim]
        # the body's stored transform is its bind pose: its origin is the mapped bone's origin
        if np.linalg.norm(M[:3, 3] - bind_model[bone][:3, 3]) > 1e-3:
            # Some models (c2250) use a distinct Havok reference stance. The
            # source mapper stores B's body frame relative to animation bone A.
            # Rebase that frame into the FLVER bind pose consumed by skinning.
            mapping=mappings[rbone.name]
            local=qs_matrix(mapping.aFromBTransform)
            expected=reference[mapping.boneA] @ local
            representation='source-skeleton-mapper-reference-rebase'
            if not np.allclose(expected,M,atol=2e-3):
                # The wings of c3471: the mapper's frame is not the body's own; the body's place at the bone counts.
                local=np.linalg.inv(reference[mapping.boneA]) @ M
                representation='body-frame-reference-rebase'
            M=bind_model[bone] @ local
            if approximations is not None:
                approximations.append(dict(body=rbone.name,representation=representation))
        out.append((bone, *_placed_capsule(model, rbone.name, rb, M, approximations), anim))
    return out


def _placed_capsule(model: str, name: str, body, M, approximations) -> tuple[np.ndarray, np.ndarray, float]:
    a,b,r,approx=_body_capsule(body.collidable.shape)
    a=M[:3,:3]@a+M[:3,3];b=M[:3,:3]@b+M[:3,3]
    if not np.all(np.isfinite(a)) or not np.all(np.isfinite(b)) or not np.isfinite(r) or r<=0:
        raise CombatDataError(f'{model}: invalid ragdoll body {name}')
    if approx and approximations is not None:
        approximations.append(dict(body=name,representation='enclosing-capsule-for-source-shape'))
    return a, b, r


def combat_sections(model: str, chrbnd, flver, fl_index: dict, bind_model: list, new_of: dict,
                    combat: dict) -> tuple[dict, dict]:
    """Packed optional sections {fourcc: (bytes, count)} and stats. `combat`: npc_param_id, npc_row,
    behavior_rows {id: row} (all BehaviorParam rows), atk_rows {id: row} (AtkParam_Npc). `volume_flags`: for every body
    volume its NPC part (low byte) and RagdollParam.partsHitMaskNo (high byte), see gameplay/part_volumes.py."""
    npc = combat.get("npc_row")
    var = int(combat.get("behavior_variation", npc["behaviorVariationId"] if npc else -1))
    if var < 0:
        raise CombatDataError(f"{model}: combat export needs a behavior variation")
    beh = {rid: r for rid, r in combat["behavior_rows"].items() if int(r.get("variationId", -1)) == var}
    judges: dict[int, int] = {}
    for rid in sorted(beh):
        j = int(beh[rid]["behaviorJudgeId"])
        if j in judges:
            raise CombatDataError(f"{model}: behaviorJudgeId {j} in rows {judges[j]} and {rid} (variation {var})")
        judges[j] = rid

    # dummies the hit slots name
    by_ref: dict[int, list] = {}
    for d in flver.dummies:
        by_ref.setdefault(int(d.reference_id), []).append(d)
    attacks, wanted = [], {int(ref) for ref in combat.get("extra_dummy_refs", ()) if int(ref) >= 0}
    for j in sorted(judges):
        rid = judges[j]
        row = beh[rid]
        ref_type, ref_id = int(row["refType"]), int(row["refId"])
        if ref_id < 0:
            continue  # it names nothing: three bullet rows of c2860
        hits, dmg, phys = [], 0, 0
        if ref_type == 0:
            atk = combat["atk_rows"].get(ref_id)
            if atk is None:
                raise CombatDataError(f"{model}: BehaviorParam {rid} names AtkParam_Npc {ref_id}, which does not exist")
            dmg, phys = int(atk["dmgLevel"]), int(atk["atkPhys"])
            for h in range(MAX_HITS):
                r, d1, d2 = float(atk[f"hit{h}_Radius"]), int(atk[f"hit{h}_DmyPoly1"]), int(atk[f"hit{h}_DmyPoly2"])
                if r <= 0.0 or d1 < 0:
                    continue  # unused slot
                hits.append((d1, d2, r, int(atk[f"hit{h}_hitType"])))
                wanted.update(x for x in (d1, d2) if x >= 0)
        attacks.append((j, rid, ref_id, ref_type, dmg, phys, hits))
    dummies = []
    for ref in sorted(wanted):
        ds = by_ref.get(ref, [])
        if len(ds) > 1 and combat.get("first_duplicate_dummy"):
            ds = ds[:1]  # several points share the reference id (the wheel of c2930); one hit volume follows the first
        if len(ds) != 1:
            raise CombatDataError(f"{model}: dummy {ref} appears {len(ds)} times in the FLVER")
        d = ds[0]
        attached = d.attach_bone_index
        if attached < 0 and ref in combat.get('fixed_dummy_bones', {}):
            # Explicit source model-space dummy. Its declared parent must be an
            # identity, unanimated root (the caller verifies the exported track).
            attached = combat['fixed_dummy_bones'][ref]
            if combat.get('fixed_dummy_root') and attached == d.parent_bone_index:
                # The parent only gives its place in the bind pose (c5200, c5280): it stays there, on the first root bone.
                attached = next((b for b in sorted(new_of) if np.allclose(bind_model[b], np.eye(4), atol=1e-7)), attached)
            if attached != d.parent_bone_index and not combat.get('fixed_dummy_root') or attached not in new_of or not np.allclose(bind_model[attached], np.eye(4), atol=1e-7):
                raise CombatDataError(f'{model}: fixed dummy {ref} is not on its identity parent')
        if attached < 0 or attached not in new_of:
            raise CombatDataError(f"{model}: dummy {ref} follows no exported bone")
        t = np.array([float(v) for v in d.translate][:3])
        p = d.parent_bone_index
        pos = bind_model[p][:3, :3] @ t + bind_model[p][:3, 3] if p >= 0 else t
        dummies.append((ref, new_of[attached], pos * coords.MIRROR))
        if ref in combat.get("directed_dummies", ()):  # a script's point and the muzzle of a bullet also need their direction
            ahead = np.array([float(v) for v in d.forward][:3])
            ahead = bind_model[p][:3, :3] @ ahead if p >= 0 else ahead
            dummies.append((ref | F.DUMMY_AHEAD, new_of[attached], (pos + ahead / np.linalg.norm(ahead)) * coords.MIRROR))
    dmy_index = {ref: i for i, (ref, _b, _p) in enumerate(dummies)}

    body_approximations=[]
    # Generic NPC combatants use their source NpcParam capsule, not BDV1.
    # An explicit export policy may omit unsupported articulated ragdoll bodies;
    # attack dummy references and TAE hit volumes remain fully exported.
    source_bodies = ragdoll_bodies(chrbnd, model, fl_index, bind_model,body_approximations) if combat.get('export_ragdoll', True) else []
    bodies = [(new_of[bone], a * coords.MIRROR, b * coords.MIRROR, r, name)
              for bone, a, b, r, name in source_bodies]

    volume_flags = combat.get("volume_flags", [0] * len(bodies))  # breakable part and collision mask, by body
    if len(volume_flags) != len(bodies):
        raise CombatDataError(f"{model}: {len(volume_flags)} volume flags for {len(bodies)} bodies")

    sections = {
        "DMY1": (b"".join(F.CHAR_DUMMY.pack(ref, bone, *pos) for ref, bone, pos in dummies), len(dummies)),
        "ATK1": (b"".join(F.CHAR_ATTACK.pack(j, rid, ref_id, ref_type, len(hits), dmg, 0, phys, 0, 0,
                                             *[x for k in range(MAX_HITS) for x in (
                                                 (dmy_index[hits[k][0]], dmy_index.get(hits[k][1], -1),
                                                  hits[k][2], hits[k][3]) if k < len(hits) else (-1, -1, 0.0, 0))])
                          for j, rid, ref_id, ref_type, dmg, phys, hits in attacks), len(attacks)),
        "BDV1": (b"".join(F.CHAR_HIT_VOLUME.pack(bone, flags, *a, *b, r, F.fixed_str(name, 16))
                          for flags, (bone, a, b, r, name) in zip(volume_flags, bodies)), len(bodies)),
    }
    if npc is not None:
        sections["CMB1"] = (F.CHAR_COMBAT.pack(int(combat["npc_param_id"]), var, int(npc["hp"]), int(npc["teamType"]),
                                                int(npc["weight"]), float(npc["turnVellocity"]), float(npc["hitRadius"]),
                                                float(npc["hitHeight"]), float(npc.get("hitYOffset", 0.0)), 0, 0, 0, 0), 1)
    stats = {"npc_param": int(combat["npc_param_id"]) if npc is not None else None, "behavior_variation": var,
             "attacks": len(attacks),
             "attack_hits": sum(len(a[6]) for a in attacks), "dummies": [d[0] for d in dummies],
             "body_volumes": len(bodies), "body_approximations": body_approximations}
    return {k: v for k, v in sections.items() if v[1] > 0}, stats
