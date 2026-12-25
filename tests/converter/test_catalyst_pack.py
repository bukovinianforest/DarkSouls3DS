"""Catalyst pack wp_a41 (the failed casts and the catalysts' meshes) and the cast packs wp_a200 and up
(one Magic.refType motion each), never in c0000."""
from dsconv import player as PL
from dsconv import weapon_packs as WP
from dsconv.gameplay import player_magic as PM


def test_cast_clips_have_one_pack_each():
    assert WP.pack_clip_ids(WP.CATALYST_GROUP) == sorted(PM.FAILED_CLIPS)
    packs = PM.cast_packs()
    clips = [c for held in packs.values() for c in held]
    assert len(set(clips)) == len(clips) and sorted(clips + list(PM.FAILED_CLIPS)) == list(PM.REQUIRED_CLIPS)
    assert all(PM.CAST_PACK_BASE <= g < 256 for g in packs) and not set(packs) & set(PL.PACK_GROUPS)
    # a00 clips, yet c0000 must keep its own a00 clips: group 41 is not a weapon class pack group
    assert WP.CATALYST_GROUP not in PL.PACK_GROUPS and 0 not in PL.PACK_GROUPS
    assert not any(PL.is_pack_clip(c) for c in PM.REQUIRED_CLIPS)
    assert not set(PM.REQUIRED_CLIPS) & set(PL.PLAYER_ANIMS)


def test_catalyst_pack_bits_skip_the_meshless_flame():
    bits = WP.pack_part_bits(WP.CATALYST_GROUP)
    assert set(bits) | set(WP.MESHLESS_CATALYSTS) == set(PM.CATALYSTS)
    assert sorted(bits.values()) == list(range(len(bits)))
    assert not set(bits) & set(WP.MESHLESS_CATALYSTS)
