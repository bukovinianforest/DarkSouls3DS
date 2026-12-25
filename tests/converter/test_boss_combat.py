"""Combat data sections (CMB1, DMY1, ATK1, BDV1) and the Asylum Demon (c2232) conversion.

The unit tests use stand-ins; the c2232 tests need the game files and tex3ds and check the values
docs/ASYLUM_DEMON_ASSETS.md lists against the converted file."""
import math
import struct
from types import SimpleNamespace

import numpy as np
import pytest

from dsconv import combat_data as CD
from dsconv import formats as F
from dsconv.validate import _validate_combat, validate_character_bytes

BOSS_CLIPS = (0, 200, 201, 202, 203, 602, 603, 604, 605, 701, 2200, 2250,
              3000, 3001, 3002, 3003, 3004, 3005, 3006, 3007, 3008,
              3010, 3011, 3012, 3013, 3014, 3020, 3021, 3022, 3023, 9000, 9060)


# --- stand-ins ------------------------------------------------------------------------------------

def _dummy(ref, attach, t, parent=-1):
    return SimpleNamespace(reference_id=ref, attach_bone_index=attach, parent_bone_index=parent, translate=t)


def _atk_row(hits, phys=190, dmg=6):
    row = {"atkPhys": phys, "dmgLevel": dmg}
    for h in range(4):
        d1, d2, r, ht = hits[h] if h < len(hits) else (0, 0, 0.0, 0)
        row.update({f"hit{h}_DmyPoly1": d1, f"hit{h}_DmyPoly2": d2, f"hit{h}_Radius": r, f"hit{h}_hitType": ht})
    return row


def _combat(beh=None, atk=None):
    npc = {"behaviorVariationId": 7, "hp": 813, "teamType": 1, "weight": 480, "turnVellocity": 90.0,
           "hitRadius": 2.5, "hitHeight": 7.5, "hitYOffset": 0.0}
    beh = beh if beh is not None else {
        700100: {"variationId": 7, "behaviorJudgeId": 100, "refType": 0, "refId": 5000},
        700190: {"variationId": 7, "behaviorJudgeId": 190, "refType": 1, "refId": 77},
        800100: {"variationId": 8, "behaviorJudgeId": 100, "refType": 0, "refId": 9999},  # other variation
    }
    atk = atk if atk is not None else {5000: _atk_row([(11, 12, 1.0, 0), (30, -1, 2.3, 1)])}
    return {"npc_param_id": 1234, "npc_row": npc, "behavior_rows": beh, "atk_rows": atk}


def _model(dummies):
    flver = SimpleNamespace(dummies=dummies)
    chrbnd = SimpleNamespace(entries=[])  # no ragdoll HKX: no body volumes
    bind = [np.eye(4) for _ in range(4)]
    bind[2][:3, 3] = [0.0, 1.0, 0.0]  # dummy parent bone
    return flver, chrbnd, bind


def _sections(dummies, combat, new_of=None):
    flver, chrbnd, bind = _model(dummies)
    return CD.combat_sections("cTEST", chrbnd, flver, {}, bind, new_of or {0: 0, 1: 1, 2: 2, 3: 3}, combat)


DUMMIES = [_dummy(11, 1, (0.0, 0.0, -5.0), parent=2), _dummy(12, 1, (0.0, 0.0, -4.0), parent=2),
           _dummy(30, 0, (0.0, 1.6, -0.4)), _dummy(99, 3, (1.0, 1.0, 1.0))]


def test_ragdoll_bodies_follow_the_files_own_bone_map():
    """c4510 has more ragdoll bones than bodies."""
    bones = [SimpleNamespace(name=n) for n in "abcd"]
    rag = SimpleNamespace(rigidBodies=["body0", "body1", "body2"], skeleton=SimpleNamespace(bones=bones), boneToRigidBodyMap=[0, -1, 2, 1])
    assert [(body, bone.name) for body, bone in CD.ragdoll_pairs(rag)] == [("body0", "a"), ("body2", "c"), ("body1", "d")]


def test_mesh_body_becomes_the_capsule_round_its_box():
    """The head of c4510 is a triangle mesh."""
    mesh = SimpleNamespace(meshstorage=[SimpleNamespace(vertices=[(0, 1, 2, 0), (4, 2, 2, 0)]), SimpleNamespace(vertices=[(2, 3, 4, 0)])])
    shape = type("hkpMoppBvTreeShape", (), {})()
    shape.child = SimpleNamespace(childShape=mesh)
    a, b, radius, approximate = CD._body_capsule(shape)
    assert np.allclose(a, (0, 2, 3)) and np.allclose(b, (4, 2, 3)) and np.isclose(radius, math.sqrt(2)) and approximate


def test_attached_dummy_parent_rotation_and_namespace():
    parent=(np.array([1.,2.,3.]),np.eye(3),np.array([1.,1.,1.]))
    tree=SimpleNamespace(get_bone_armature_space_transforms=lambda:[parent])
    # A weapon dummy's attach=-1 is local metadata, not a missing character bone.
    part=SimpleNamespace(dummies=[_dummy(100,-1,(2.,0.,1.),0)],get_bone_tree=lambda:tree)
    attach=np.eye(4);attach[:3,3]=[10,20,30]
    rotation=np.diag([1,-1,-1])
    out=CD.attached_dummy_source(part,3,attach,rotation)
    d,=out.dummies
    assert d.reference_id==100 and d.attach_bone_index==3 and d.parent_bone_index==-1
    assert list(d.translate)==[13,18,26]
    assert part.dummies[0].attach_bone_index==-1  # source object was not mutated
    for changes in ({'parent_bone_index':1},{'parent_bone_index':-2},{'translate':(0,math.nan,0)}):
        old={k:getattr(part.dummies[0],k) for k in changes}
        for k,v in changes.items():setattr(part.dummies[0],k,v)
        with pytest.raises(CD.CombatDataError):CD.attached_dummy_source(part,3,attach)
        for k,v in old.items():setattr(part.dummies[0],k,v)
    with pytest.raises(CD.CombatDataError):CD.attached_dummy_source(part,-1,attach)
    with pytest.raises(CD.CombatDataError):CD.attached_dummy_source(part,3,attach,np.zeros((3,3)))


def test_projectile_dummy_scan_uses_selected_absolute_groups(monkeypatch):
    from dsconv import character as C
    selected=SimpleNamespace(name='a23.tae',data=b'selected')
    unrelated=SimpleNamespace(name='a52.tae',data=b'unrelated unsupported TAE')
    binder=SimpleNamespace(entries=[unrelated,selected])
    calls=[]
    def parse(data):
        calls.append(data)
        if data!=b'selected':raise C.TaeError('unselected group was parsed')
        event=lambda ref:SimpleNamespace(type=2,params=struct.pack('<3i',ref,0,0))
        return {3000:[event(7)],3001:[event(9)]}
    monkeypatch.setattr(C,'parse_tae_ds1',parse)
    assert C.projectile_dummy_refs(binder,(233000,))=={7} and calls==[b'selected']
    calls.clear()
    assert C.projectile_dummy_refs(binder,(233000,233001))=={7,9} and calls==[b'selected']
    with pytest.raises(C.TaeError):C.projectile_dummy_refs(binder,(523000,))
    # Single-file non-player TAE IDs remain unmodified.
    assert C.projectile_dummy_refs(SimpleNamespace(entries=[selected]),(3001,))=={9}


def test_projectile_spawn_dummies_are_preserved_without_melee_volumes():
    source = _combat()
    source["extra_dummy_refs"] = {99}
    a, stats = _sections(DUMMIES, source)
    assert stats["dummies"] == [11, 12, 30, 99]
    b, _ = _sections(DUMMIES, source)
    assert a == b
    source["extra_dummy_refs"] = {77}
    with pytest.raises(CD.CombatDataError, match="dummy 77 appears 0 times"):
        _sections(DUMMIES, source)


def test_combat_sections_pack_the_rows():
    secs, stats = _sections(DUMMIES, _combat())
    assert sorted(secs) == ["ATK1", "CMB1", "DMY1"]  # no ragdoll in the stand-in
    assert stats["attacks"] == 2 and stats["attack_hits"] == 2 and stats["dummies"] == [11, 12, 30]
    (cmb,) = [F.CHAR_COMBAT.unpack_from(secs["CMB1"][0], 0)]
    assert cmb[:9] == (1234, 7, 813, 1, 480, 90.0, 2.5, 7.5, 0.0)
    dmy = [F.CHAR_DUMMY.unpack_from(secs["DMY1"][0], i * 16) for i in range(secs["DMY1"][1])]
    # positions relative to the parent bone, then Z mirrored into runtime space
    assert [d[:2] for d in dmy] == [(11, 1), (12, 1), (30, 0)]
    assert dmy[0][2:] == pytest.approx((0.0, 1.0, 5.0)) and dmy[2][2:] == pytest.approx((0.0, 1.6, 0.4))
    atk = [F.CHAR_ATTACK.unpack_from(secs["ATK1"][0], i * 72) for i in range(secs["ATK1"][1])]
    a100, a190 = atk
    assert a100[:10] == (100, 700100, 5000, 0, 2, 6, 0, 190, 0, 0)
    assert a100[10:14] == (0, 1, 1.0, 0)                                    # capsule 11 -> 12
    assert a100[14:17] == (2, -1, pytest.approx(2.3)) and a100[17] == 1    # sphere at 30
    assert a100[18:] == (-1, -1, 0.0, 0, -1, -1, 0.0, 0)                    # unused slots cleared
    assert a190[:5] == (190, 700190, 77, 1, 0)                              # bullet: no hits


def test_combat_variation_exports_attacks_without_fabricated_npc_row():
    source = _combat()
    source.pop("npc_param_id")
    source.pop("npc_row")
    source["behavior_variation"] = 7
    flver, chrbnd, bind = _model(DUMMIES)
    sections, stats = CD.combat_sections("cTEST", chrbnd, flver, {}, bind,
                                          {0: 0, 1: 1, 2: 2, 3: 3}, source)
    assert sorted(sections) == ["ATK1", "DMY1"]
    assert stats["npc_param"] is None and stats["behavior_variation"] == 7
    attacks = [F.CHAR_ATTACK.unpack_from(sections["ATK1"][0], i * F.CHAR_ATTACK.size)
               for i in range(sections["ATK1"][1])]
    assert [a[0] for a in attacks] == [100, 190]


@pytest.mark.parametrize("dummies, combat, new_of, message", [
    (DUMMIES + [_dummy(11, 1, (0, 0, 0))], _combat(), None, "dummy 11 appears 2 times"),
    (DUMMIES, _combat(atk={}), None, "AtkParam_Npc 5000, which does not exist"),
    (DUMMIES, _combat(beh={1: {"variationId": 7, "behaviorJudgeId": 100, "refType": 1, "refId": 0},
                           2: {"variationId": 7, "behaviorJudgeId": 100, "refType": 1, "refId": 0}}), None,
     "behaviorJudgeId 100 in rows 1 and 2"),
    (DUMMIES, _combat(), {0: 0, 2: 2, 3: 3}, "dummy 11 follows no exported bone"),
    ([d for d in DUMMIES if d.reference_id != 12], _combat(), None, "dummy 12 appears 0 times"),
])
def test_combat_sections_reject_inconsistent_sources(dummies, combat, new_of, message):
    with pytest.raises(CD.CombatDataError, match=message):
        _sections(dummies, combat, new_of)


def _container(sections: dict) -> F.Container:
    w = F.ContainerWriter(F.CHAR_MAGIC, F.CHAR_VERSION)
    for tag, (payload, count) in sections.items():
        w.add_section(tag, payload, count)
    data = w.build()
    return F.read_container(data, F.CHAR_MAGIC, F.CHAR_VERSION)


def _good_sections():
    secs, _ = _sections(DUMMIES, _combat())
    body = F.CHAR_HIT_VOLUME.pack(3, 0, 0, 1, 0, 0, 2, 0, 0.5, F.fixed_str("Spine", 16))
    return {**secs, "BDV1": (body, 1)}


def test_validate_combat_accepts_good_sections():
    assert _validate_combat(_container(_good_sections()), nb=4) == []


def _mutate(tag, offset, fmt, value):
    secs = _good_sections()
    payload = bytearray(secs[tag][0])
    struct.pack_into(fmt, payload, offset, value)
    secs[tag] = (bytes(payload), secs[tag][1])
    return secs


@pytest.mark.parametrize("secs, message", [
    (_mutate("DMY1", 2, "<H", 9), "dummy 0: bone / position out of range"),
    (_mutate("DMY1", 4, "<f", math.nan), "dummy 0: bone / position out of range"),
    (_mutate("ATK1", 24, "<h", 7), "attack 0 hit 0: dummy / radius out of range"),
    (_mutate("ATK1", 28, "<f", 0.0), "attack 0 hit 0: dummy / radius out of range"),
    (_mutate("ATK1", 52, "<f", 1.0), "attack 0 hit 2: unused slot not cleared"),
    (_mutate("ATK1", 72, "<I", 100), "attack 1: behaviorJudgeId 100 repeated"),
    (_mutate("ATK1", 72 + 13, "<B", 1), "attack 1: hit count invalid"),
    (_mutate("BDV1", 0, "<H", 4), "body volume 0: bone / radius / points out of range"),
    (_mutate("BDV1", 28, "<f", math.inf), "body volume 0: bone / radius / points out of range"),
    (_mutate("CMB1", 8, "<I", 0), "combat info: hp / body capsule / turn speed out of range"),
    (_mutate("CMB1", 24, "<f", 4.0), "combat info: hp / body capsule / turn speed out of range"),
])
def test_validate_combat_rejects_corrupt_sections(secs, message):
    assert message in _validate_combat(_container(secs), nb=4)


# --- the Asylum Demon (game files) ----------------------------------------------------------------

def _convert(game_dir, out, clips, combat=True):
    import convert as CONV
    from dsconv import character as CH
    from dsconv import gameparam as GP
    from dsconv import textures as T
    from dsconv.profiles import PROFILES
    tex3ds = CONV.find_tex3ds()
    if tex3ds is None:
        pytest.skip("tex3ds not available")
    cb = None
    if combat:
        tables, _ = GP.scan_gameparam(game_dir)
        cb = {"npc_param_id": 223200, "npc_row": tables["NpcParam"].rows[223200],
              "behavior_rows": tables["BehaviorParam"].rows, "atk_rows": tables["AtkParam_Npc"].rows}
    r = CH.convert_character(game_dir / "chr", "c2232", [], out, T.Tex3dsConverter(tex3ds, out / "cache", 2),
                             PROFILES["low"], clips, combat=cb)
    return r, (out / "c2232.dsa").read_bytes()


@pytest.fixture(scope="module")
def boss(game_dir, tmp_path_factory):
    r, data = _convert(game_dir, tmp_path_factory.mktemp("c2232"), BOSS_CLIPS)
    return r, data, F.read_container(data, F.CHAR_MAGIC, F.CHAR_VERSION)


def _bone_names(c):
    return [b[-1].split(b"\0")[0].decode() for b in c.section("BONE", F.CHAR_BONE)]


def test_boss_geometry_skeleton_materials(boss, game_dir):
    r, data, c = boss
    assert validate_character_bytes(data)["errors"] == []
    st = r.stats
    assert st["skipped_meshes"] == [] and st["extra_texture_binders"] == ["c2239"]
    # 17 triangles more are filler pieces that only the game's lighter levels have.
    assert st["full_triangles"] == 21826 > st["triangles"] > st["far_triangles"] > 0 and st["bones"] == 151 and st["animated_bones"] == 142
    batches = c.section("SBAT", F.SKIN_BATCH)
    assert len(batches) == st["batches"] and max(b[1] for b in batches) <= F.MAX_PALETTE == 28
    textures = sorted(t[0].split(b"\0")[0].decode() for t in c.section("TEXT", F.TEXTURE_ENTRY))
    assert textures == ["c2232_wp_a_0654", "c2239"]
    # Source diffuse gains are part of the existing material partition key.
    # The former three-material assertion predates that accepted conversion.
    # Check each serialized gain against the actual MTD, not just a new count.
    from dsconv.material_source import load_material_params, character_diffuse_gain
    materials = c.section("MATL", F.MATERIAL)
    sources = st["source_materials"]
    assert len(materials) == len(sources) == 4
    params = load_material_params(game_dir, [source["mtd"] for source in sources])
    for material, source in zip(materials, sources):
        gain, status = character_diffuse_gain(params[source["mtd"]])
        assert status == "source scalar diffuse gain before lighting clamp"
        assert material[8] == pytest.approx(gain)
        assert material[8] == pytest.approx(source["diffuse_gain"])
    assert sorted(material[8] for material in materials) == pytest.approx([0.5, 0.7, 0.7, 1.1])


def test_boss_clips_durations_root_motion_and_attack_windows(boss):
    _r, _data, c = boss
    anims = {a[0]: a for a in c.section("ANIM", F.CHAR_ANIM)}
    assert sorted(anims) == sorted(BOSS_CLIPS)
    assert anims[3000][4] == pytest.approx(6.0, abs=1e-3) and anims[2200][4] == pytest.approx(7.3333, abs=1e-3)
    rmix = c.section("RMIX", F.CHAR_ROOT_MOTION)
    rmot = np.frombuffer(c.section("RMOT")[0], "<f4").reshape(-1, 4)
    order = [a[0] for a in c.section("ANIM", F.CHAR_ANIM)]

    def end(aid):
        first, n = rmix[order.index(aid)]
        return rmot[first + n - 1]
    assert end(200)[2] == pytest.approx(3.4, abs=0.01)                       # walk: +z (forward)
    assert end(602)[3] == pytest.approx(math.radians(90.0), abs=1e-3)       # turn +90 degrees
    assert end(9060)[1] == pytest.approx(-28.21, abs=0.01)                  # the drop into the arena
    # TAE order kept; type 1 windows name ATK1 records by their behaviorJudgeId (third int32)
    events = c.section("EVNT", F.TAE_EVENT)
    a = anims[3000]
    win = [(round(e[1], 4), round(e[2], 4), struct.unpack_from("<3i", e[5])[2])
           for e in events[a[7]:a[7] + a[8]] if e[0] == 1]
    assert win == [(1.7, 1.8, 100), (1.7667, 1.8667, 101)]
    judges = {x[0] for x in c.section("ATK1", F.CHAR_ATTACK)}
    for aid in BOSS_CLIPS:
        a = anims[aid]
        for e in events[a[7]:a[7] + a[8]]:
            if e[0] in (1, 2):
                assert struct.unpack_from("<3i", e[5])[2] in judges, (aid, e)


def test_boss_attack_volumes_and_dummies(boss):
    _r, _data, c = boss
    names = _bone_names(c)
    dmy = c.section("DMY1", F.CHAR_DUMMY)
    # Keep combat indices stable; append source TAE129 audio emitters 5/10.
    assert [d[0] for d in dmy] == [3, 4, 11, 12, 20, 21, 30, 5, 10]
    by_ref = {d[0]: d for d in dmy}
    assert names[by_ref[11][1]] == "R_weapon" and names[by_ref[3][1]] == "R Foot" and names[by_ref[30][1]] == "Pelvis"
    assert by_ref[11][2:] == pytest.approx((-2.6502, 4.3129, 5.1486), abs=1e-3)  # runtime: z mirrored
    atk = {a[0]: a for a in c.section("ATK1", F.CHAR_ATTACK)}
    assert len(atk) == 27
    a = atk[100]
    assert a[1:6] == (222320100, 223200, 0, 2, 6) and a[7] == 190
    hits = [a[10 + 4 * k: 14 + 4 * k] for k in range(a[4])]
    assert [(dmy[h[0]][0], dmy[h[1]][0] if h[1] >= 0 else -1, round(h[2], 3)) for h in hits] == [(11, 12, 1.0), (20, 21, 0.2)]
    a = atk[180]
    hits = [a[10 + 4 * k: 14 + 4 * k] for k in range(a[4])]
    assert [(dmy[h[0]][0], h[1], round(h[2], 3)) for h in hits] == [(30, -1, 2.3), (3, -1, 1.0), (4, -1, 1.0)]
    assert atk[190][3:5] == (1, 0) and atk[190][2] == 22320  # the bullet


def test_boss_body_volumes_and_combat_info(boss):
    _r, _data, c = boss
    names = _bone_names(c)
    cmb = c.section("CMB1", F.CHAR_COMBAT)[0]
    assert cmb[:9] == (223200, 22320, 813, 1, 480, 90.0, 2.5, 7.5, 0.0)
    bdv = c.section("BDV1", F.CHAR_HIT_VOLUME)
    assert len(bdv) == 39
    by_bone = {names[v[0]]: v for v in bdv}
    head = by_bone["Head"]
    assert head[2:5] == pytest.approx(head[5:8]) and head[8] == pytest.approx(0.5525, abs=1e-4)
    assert head[2:5] == pytest.approx((0.0, 5.0517, 1.691), abs=1e-3)
    master = by_bone["Master"]
    assert master[8] == pytest.approx(1.5635, abs=1e-4)
    assert all(v[-1].split(b"\0")[0].decode() == names[v[0]][:15] for v in bdv)


def test_boss_conversion_is_deterministic_and_combat_is_optional(game_dir, boss, tmp_path):
    _r, data, _c = boss
    _r2, again = _convert(game_dir, tmp_path / "again", BOSS_CLIPS)
    assert again == data
    _r3, plain = _convert(game_dir, tmp_path / "plain", BOSS_CLIPS, combat=False)
    c = F.read_container(plain, F.CHAR_MAGIC, F.CHAR_VERSION)
    assert not {"CMB1", "ATK1", "BDV1"} & set(c.sections)
    assert [d[0] for d in c.section("DMY1", F.CHAR_DUMMY)] == [5, 10]  # sound emitters need no combat data
    assert validate_character_bytes(plain)["errors"] == []
