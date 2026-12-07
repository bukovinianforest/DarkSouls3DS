"""Bounded source male body/outfit visibility for the supported Knight assembly."""
import re

NAKED_PARTS = ('HD_M_0000', 'BD_M_0000', 'AM_M_0000', 'LG_M_0000')

def bindings(parts, armor, parts_dir=None):
    from soulstruct.flver import FLVER
    # Each naked body part is replaced by its equipped source armor part.
    # Cross-part invisibleFlagNN predicates are additionally retained.
    hides = {n: sum(1 << a.get('bit',i) for i, a in enumerate(armor) if n in a['hides']) for n in range(48)}
    # Visibility allocation is shared by every hair/face and the human-only
    # preview. Build its predicates from the same canonical source body parts.
    actual_parts = {p[0] for p in parts}
    canonical = list(parts)
    if parts_dir is not None:
        from soulstruct.containers import Binder
        names = (*NAKED_PARTS, 'FC_M_0000', 'FG_A_0000', 'HR_M_0000', 'HR_M_0001')
        for name in (*names, *(n+'_M' for n in names)):
            if name in actual_parts:continue
            b = Binder.from_path(parts_dir / (name+'.partsbnd.dcx'))
            f = next(e for e in b.entries if e.name.lower().endswith('.flver'))
            canonical.append((name, f.data, None))
    candidates = []
    for name, data, attach in canonical:
        if attach is not None or any(name == a['part'] for a in armor):
            continue
        base = name[:-2] if name.endswith('_M') else name
        replacement = sum(1 << a.get('bit',i) for i,a in enumerate(armor)
                          if base in NAKED_PARTS and a['part'][:2] == base[:2])
        flver = FLVER.from_bytes(data)
        for i, mesh in enumerate(flver.meshes):
            match = re.match(r'#(\d+)#', mesh.material.name.strip())
            flag = int(match[1]) if match else -1
            hidden_by = replacement | hides.get(flag, 0)
            candidates.append(dict(part=name, mesh=i, source_flag=flag, hidden_by=hidden_by, hollow=name.endswith('_M')))
    keys = sorted({(x['hollow'], x['hidden_by']) for x in candidates})
    # DSA2 schema is shared by BOTH source hairs. Style II has #6#/#9# hair hidden
    # by Knight's helm only; style I lacks that mesh. Never derive its bit from
    # the order/presence of meshes in the selected variant.
    legacy = {(h,m):4+i+6*int(h) for h in (False,True) for i,m in enumerate((0,1,2,4,8,10))}
    reserved = {a.get('bit',i) for i,a in enumerate(armor)} | set(range(16,37)) | {39,40,41,42}
    # Retain the existing body bit identities wherever the source predicate's
    # Knight/Warrior projection matches. New combinations occupy unused bits.
    old_mask = 15 | (15<<32)
    old_schema = {(h,m | (m<<32)):bit for (h,m),bit in legacy.items()}
    if any(a.get("bit",i)>=32 for i,a in enumerate(armor)):
        old_schema.update({(False,1):37,(True,1):38})
    else:old_schema=dict(legacy)
    schema = {}; used = set(reserved)
    for key in keys:
        h,m = key
        bit = old_schema.get((h,m & old_mask))
        if bit is not None and bit not in used:
            schema[key] = bit;used.add(bit)
    for key in keys:
        if key in schema:continue
        bit = next((b for b in range(64) if b not in used),None)
        if bit is None:raise ValueError('source body/outfit groups exceed DSA2')
        schema[key] = bit;used.add(bit)
    groups=[dict(hollow=h,hidden_by=m,bit=bit) for (h,m),bit in sorted(schema.items(),key=lambda item:item[1])]
    for row in candidates:
        row['bit'] = next(g['bit'] for g in groups if (g['hollow'],g['hidden_by']) == (row['hollow'],row['hidden_by']))
    return [row for row in candidates if row["part"] in actual_parts], groups


def header(groups):
    bits = sum(1 << x['bit'] for x in groups)
    lines = ['#pragma once', '#include <cstdint>', '// Generated from source FLVER body parts and EquipParamProtector invisibleFlagNN.',
             'namespace ds::gameplay::player_body_source {',
             'struct Group {bool hollow; uint64_t hidden_by; uint8_t bit;};',
             'constexpr Group kGroups[] = {']
    lines += [f"    {{{str(x['hollow']).lower()}, {x['hidden_by']}ull, {x['bit']}}}," for x in groups]
    lines += ['};', f'constexpr uint64_t kBodyBits=0x{bits:016x}ull;', '}']
    return '\n'.join(lines)+'\n'
