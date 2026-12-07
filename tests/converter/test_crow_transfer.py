from dsconv import formats as F
from dsconv.crow_transfer import merge_sound_banks, visibility_header
from dsconv.cutscene_camera import encode_tracks, validate_camera_tracks
from dsconv.cutscene_audio import SoundCue, encode_cues, validate_cues
from test_cutscene_camera import sample_track


def bank(sound_id, payload):
    w=F.ContainerWriter(F.SOUND_MAGIC,F.SOUND_VERSION)
    w.add_section('SINF',F.SOUND_INFO.pack(1,1,1,22050,0,0,0,0),1)
    w.add_section('SEVT',F.SOUND_EVENT.pack(4,0,65535,sound_id,0,1,1,1,40),1)
    w.add_section('SVAR',F.SOUND_VARIANT.pack(0,100),1)
    w.add_section('SSMP',F.SOUND_SAMPLE.pack(0,len(payload),14,22050,0,*([0]*16),payload[0],0,0,0,F.fixed_str('test',24)),1)
    w.add_section('SDAT',payload,1)
    return w.build()


def test_real_cut_0005_is_valid_and_zero_remains_invalid():
    assert validate_camera_tracks(encode_tracks([sample_track(5)]))['track_ids']==[5]
    data=encode_cues([SoundCue(5,4,180125200,.5,.6)])
    assert validate_cues(data)['cuts']==[5]


def test_append_preserves_existing_payloads_and_bindings():
    old=bank(180101100,bytes(8));extra=bank(180125200,bytes([1])*8)
    merged=merge_sound_banks(old,extra)
    c=F.read_container(merged,F.SOUND_MAGIC,F.SOUND_VERSION)
    original=F.read_container(old,F.SOUND_MAGIC,F.SOUND_VERSION)
    assert c.section('SEVT',F.SOUND_EVENT)[0]==original.section('SEVT',F.SOUND_EVENT)[0]
    assert c.section('SSMP',F.SOUND_SAMPLE)[0]==original.section('SSMP',F.SOUND_SAMPLE)[0]
    assert c.section('SDAT')[0][:8]==bytes(8)
    assert c.section('SDAT')[0][16:24]==bytes([1])*8
    assert merge_sound_banks(merged,extra)==merged


def test_generated_visibility_rejects_empty_source_groups():
    import pytest
    r={str(s):{'actors':{'collision_display_groups':{c:[1,0,0,0]}}} for s,c in [(180125,5),(100225,110)]}
    assert '{180125, 5, {0x1u' in visibility_header(r)
    r['180125']['actors']['collision_display_groups'][5]=[0]*4
    with pytest.raises(ValueError,match='empty'):visibility_header(r)
