from types import SimpleNamespace
import pytest
import numpy as np
from dsconv import npc_appearance as NA, player as P


def test_hair_part_requires_source_and_does_not_fall_back(tmp_path):
    tables={'CharaInitParam':SimpleNamespace(rows={6270:{'npcPlayerFaceGenId':6270}}),
            'FaceGenParam':SimpleNamespace(rows={6270:{'hairStyle':2,'hairColor_R':80,'hairColor_G':65,'hairColor_B':30}})}
    with pytest.raises(ValueError,match='missing source hair'):NA.hair_part(tables,6270,tmp_path)
    (tmp_path/'HR_M_0002.partsbnd.dcx').write_bytes(b'original part')
    result=NA.hair_part(tables,6270,tmp_path)
    assert result['part']=='HR_M_0002' and result['rgb']==[80,65,30]
    tables['FaceGenParam'].rows[6270]['hairColor_R']=256
    with pytest.raises(ValueError,match='invalid source'):NA.hair_part(tables,6270,tmp_path)


def test_original_crestfallen_hair(game_dir):
    from dsconv.gameparam import scan_gameparam
    from soulstruct.containers import Binder
    from soulstruct.flver import FLVER
    tables,_=scan_gameparam(game_dir)
    appearance=NA.hair_part(tables,6270,game_dir/'parts')
    assert appearance['facegen_id']==6270 and appearance['hair_style']==2
    assert appearance['part']=='HR_M_0002' and appearance['rgb']==[80,65,30]
    binders=P.load_player_binders(game_dir/'chr',game_dir/'parts',[appearance['part']])
    # The old default is an actual empty bald part; selecting it omitted every hair triangle.
    bald=next(raw for name,raw,_ in binders.parts if name=='HR_M_0000')
    assert not FLVER.from_bytes(bald).meshes
    hair=next(raw for name,raw,_ in binders.parts if name==appearance['part'])
    assert FLVER.from_bytes(hair).meshes
    aliases=NA.bind_hair_colour(binders,appearance)
    assert aliases and all(n.startswith('npc6270_hr_m_0002') for n in aliases)
    for alias in aliases:
        image=binders.texture_images[alias]
        assert image.dtype==np.uint8 and image.shape[2]==4 and image[...,:3].max()<=80
    assert binders.part_diffuse_overrides['HR_M_0002']
