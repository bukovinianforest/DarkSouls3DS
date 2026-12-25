"""Breakable-part hit volumes of a character: chrbnd HKXPWV x ragdoll bodies x RagdollParam.

The HKXPWV (DS1 layout version 1; Smithbox d57405b2e7beb74c5f08c430747eae3ad88275a4) holds one 8-byte
record per ragdoll body: RagdollParam row (int16, -1 none), reaction (int16), PWV group (uint8) and two
zero fields. A body's collision mask bit is the RagdollParam `partsHitMaskNo` of its row (0 when it has
none); EMEVD `SetCollisionMask(bit, Off)` removes every body with that bit. Shared by the Hellkite (c3430)
and the Bell Gargoyles (c5350).
"""
from __future__ import annotations

import struct

from .sources import binder_entry_name


def part_volumes(chrbnd, hkx: str, ragdoll_param) -> list[dict]:
    """One row per ragdoll body, in body order: index, bone, ragdoll_param, group, collision_mask.
    `chrbnd` is the opened character Binder, `hkx` the name of its ragdoll HKX entry (e.g. c5350.hkx),
    `ragdoll_param` the RagdollParam table (rows by id). Fails closed on an unreviewed PWV layout."""
    from soulstruct.havok.core import HKX
    pwv = next(e.data for e in chrbnd.entries if binder_entry_name(e).endswith('.hkxpwv'))
    version, zero, maps, anims, bodies = struct.unpack_from('<I4H', pwv)
    if version != 1 or zero or len(pwv) != 32 + maps * 4 + anims * 8 + bodies * 8:
        raise ValueError('unreviewed DS1 HKXPWV layout')
    hk = HKX.from_bytes(next(e.data for e in chrbnd.entries if binder_entry_name(e) == hkx))
    rag = next(v.variant for v in hk.root.namedVariants if type(v.variant).__name__ == 'hkaRagdollInstance')
    if bodies != len(rag.skeleton.bones):
        raise ValueError('ragdoll/PWV identities disagree')
    parts = []
    for i, bone in enumerate(rag.skeleton.bones):
        if rag.boneToRigidBodyMap[i] < 0:
            continue
        param, _reaction, group, unknown, pad = struct.unpack_from('<hhBBH', pwv, 32 + maps * 4 + anims * 8 + 8 * i)
        if unknown or pad:
            raise ValueError('unreviewed part flags')
        mask = ragdoll_param.rows[param]['partsHitMaskNo'] if param >= 0 else 0
        parts.append(dict(index=len(parts), bone=bone.name, ragdoll_param=param, group=group, collision_mask=mask))
    return parts


def part_masks(chrbnd, hkx: str, ragdoll_param) -> dict[int, int]:
    """Ragdoll body index -> RagdollParam partsHitMaskNo (0 for bodies without a row)."""
    return {p['index']: p['collision_mask'] for p in part_volumes(chrbnd, hkx, ragdoll_param)}


def volume_bits(masks: dict[int, int], *bits: int) -> int:
    """Bitmask of the bodies whose collision mask is one of `bits`."""
    return sum(1 << i for i, m in masks.items() if m in bits)
