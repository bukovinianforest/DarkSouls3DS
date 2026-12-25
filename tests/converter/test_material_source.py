from types import SimpleNamespace
import numpy as np
import pytest
from dsconv import formats as F
from dsconv.materials import classify
from dsconv.material_source import (apply_definition, apply_material_sources, tint_texture, tinted_texture_name,
                                    character_diffuse_gain, load_material_params)
from dsconv.textures import TextureSource, make_cache_key


def mesh():
    return SimpleNamespace(material=classify('M[D][L]_Alp.mtd', {'g_Diffuse':'stone','g_Lightmap':'lm'}, True, 2),
                           colors=np.array([[.2,.4,.8,.37]],dtype=np.float32), mesh_index=0)


@pytest.mark.parametrize('gain',[0,.5,.7,.8,1,1.1])
def test_character_gain_is_source_scalar_before_clamp(gain):
    actual,status=character_diffuse_gain({'g_DiffuseMapColor':[1,1,1],'g_DiffuseMapColorPower':gain})
    assert actual==gain and 'before lighting clamp' in status


@pytest.mark.parametrize('params',[{}, {'g_DiffuseMapColor':[1,1], 'g_DiffuseMapColorPower':.5},
    {'g_DiffuseMapColor':[1,-1,1], 'g_DiffuseMapColorPower':.5},
    {'g_DiffuseMapColor':[1,1,1], 'g_DiffuseMapColorPower':float('nan')},
    {'g_DiffuseMapColor':[1,1,1], 'g_DiffuseMapColorPower':float('inf')},
    {'g_DiffuseMapColor':[1,1,1], 'g_DiffuseMapColorPower':1e100}])
def test_invalid_character_gain_retains_legacy(params):
    gain,status=character_diffuse_gain(params)
    assert gain==1 and 'invalid' in status


def test_character_coloured_gain_is_explicitly_unsupported():
    gain,status=character_diffuse_gain({'g_DiffuseMapColor':[1,.5,1],'g_DiffuseMapColorPower':.5})
    assert gain==1 and 'unsupported coloured' in status


def test_actual_knight_and_boss_gains(game_dir):
    params=load_material_params(game_dir,['P_Metal[DSB].mtd','P_Leather[DSB].mtd',
                                        'C_DullLeather[DSB].mtd','C_2231_Body[DSB].mtd'])
    expected={'p_metal[dsb].mtd':.5,'p_leather[dsb].mtd':.7,
              'c_dullleather[dsb].mtd':.7,'c_2231_body[dsb].mtd':1.1}
    assert set(params)==set(expected)
    for name,gain in expected.items():
        actual,status=character_diffuse_gain(params[name])
        assert actual==pytest.approx(gain) and 'before lighting clamp' in status


def test_diffuse_factor_modulates_lightmap_and_ambient_together():
    m=mesh();original=m.colors.copy();tint=np.array([.6,.3,.6])
    result=apply_definition(m,{'g_BlendMode':0,'g_DiffuseMapColor':[1,.5,1],
                               'g_DiffuseMapColorPower':.6})
    # The runtime's supported combiner is (lightmap + vertexRGB * ambient) * diffuse.
    # Putting a diffuse factor only in vertexRGB leaves the lightmap unmodulated.
    texture_tint=np.array(result.get('texture_tints',[{'rgb':[1,1,1]}])[0]['rgb'])
    lightmap=np.array([.3,.2,.4]);ambient=.25;diffuse=np.array([.8,.5,.3])
    actual=(lightmap+m.colors[0,:3]*ambient)*diffuse*texture_tint
    expected=(lightmap+original[0,:3]*ambient)*diffuse*tint
    np.testing.assert_allclose(actual,expected,rtol=1e-6,atol=1e-8)
    np.testing.assert_array_equal(m.colors,original)


def test_source_alpha_is_blended_not_suffix_alpha_test():
    m=mesh();assert m.material.key.blend==F.BLEND_ALPHATEST
    original=m.colors
    result=apply_definition(m,{'g_BlendMode':2,'g_DiffuseMapColor':[1,.5,1], 'g_DiffuseMapColorPower':.6})
    assert m.material.key.blend==F.BLEND_ALPHA and m.material.key.pass_==F.PASS_TRANSPARENT
    assert np.array_equal(m.colors,original)
    assert np.allclose(result['texture_tints'][0]['rgb'],[.6,.3,.6])
    assert result['texture_tints'][0]['source']=='stone' and 'baked' in result['diffuse_status']
    assert m.material.key.diffuse==result['texture_tints'][0]['name']


@pytest.mark.parametrize('mode,expected',[(0,F.BLEND_OPAQUE),(1,F.BLEND_ALPHATEST),(2,F.BLEND_ALPHA)])
def test_supported_blend_modes(mode,expected):
    m=mesh();apply_definition(m,{'g_BlendMode':mode});assert m.material.key.blend==expected


def test_unsupported_and_hdr_are_explicit_and_preserve_input():
    m=mesh();old=m.colors.copy();key=m.material.key
    r=apply_definition(m,{'g_BlendMode':5,'g_DiffuseMapColor':[1,1,1],'g_DiffuseMapColorPower':2})
    assert m.material.key==key and np.array_equal(old,m.colors)
    assert r['unsupported_blend']==5 and 'HDR' in r['diffuse_status']


@pytest.mark.parametrize('gain',[1.1,7,16])
def test_unlit_hdr_does_not_become_an_ldr_brightness_multiplier(gain):
    from dataclasses import replace
    m=mesh();m.material.key=replace(m.material.key,type=F.MAT_UNLIT)
    key=m.material.key;colors=m.colors.copy()
    result=apply_definition(m,{'g_BlendMode':1,'g_DiffuseMapColor':[1,1,1],'g_DiffuseMapColorPower':gain})
    assert result['diffuse_rgb']==[gain]*3
    assert 'unsupported HDR' in result['diffuse_status']
    assert m.material.key==key and np.array_equal(m.colors,colors)


def test_original_firelink_sky_gain_is_reported_without_inventing_tone_mapping(game_dir):
    name='A10_02_m9000_Sky[Dn]_LS.mtd'
    params=load_material_params(game_dir,[name])[name.lower()]
    assert params['g_DiffuseMapColorPower']==7
    from dataclasses import replace
    m=mesh();m.material.key=replace(m.material.key,type=F.MAT_UNLIT,mtd=name)
    result=apply_definition(m,params)
    assert result['diffuse_rgb']==[7]*3 and 'unsupported HDR' in result['diffuse_status']


def test_non_finite_tint_is_not_baked():
    m=mesh();old=m.colors.copy()
    r=apply_definition(m,{'g_BlendMode':0,'g_DiffuseMapColor':[1,float('nan'),1],'g_DiffuseMapColorPower':.6})
    assert np.array_equal(old,m.colors) and 'invalid' in r['diffuse_status']


def test_actual_mtd_alpha_and_diffuse_factor(game_dir):
    m=mesh();model=SimpleNamespace(name='fixture',meshes=[m])
    r=apply_material_sources([model],game_dir)
    assert not r['missing'] and r['meshes'][0]['source_blend']==2
    assert m.material.key.blend==F.BLEND_ALPHA
    assert np.allclose(m.colors[0],[.2,.4,.8,.37])
    assert np.allclose(r['meshes'][0]['texture_tints'][0]['rgb'],[.6,.6,.6])
    assert r['texture_tints'][m.material.key.diffuse]['source']=='stone'


def test_tinted_pixels_preserve_alpha_source_and_rounding():
    image=np.stack([np.arange(256,dtype=np.uint8)]*4,axis=-1).reshape(16,16,4)
    original=image.copy();result=tint_texture(image,[.5,.25,0])
    np.testing.assert_array_equal(image,original)
    np.testing.assert_array_equal(result[...,3],image[...,3])
    np.testing.assert_array_equal(result[...,:3],np.rint(image[...,:3].astype(np.float64)*[.5,.25,0]))
    assert result.dtype==np.uint8


@pytest.mark.parametrize('factor',[[1,1],[-.1,1,1],[float('nan'),1,1],[float('inf'),1,1],[1.1,1,1]])
def test_tint_rejects_unsupported_factors(factor):
    image=np.full((2,2,4),128,np.uint8)
    with pytest.raises(ValueError):tint_texture(image,factor)
    with pytest.raises(ValueError):tinted_texture_name('stone',factor)


def test_texture_variants_deduplicate_and_fit_existing_fields():
    name=tinted_texture_name('very_long_original_texture_name',[.6,.3,.6])
    assert name==tinted_texture_name('very_long_original_texture_name',[.6,.3,.6])
    assert len(name)<=30 and name.isascii()
    assert name!=tinted_texture_name('very_long_original_texture_name',[.5,.3,.6])
    assert name!=tinted_texture_name('very_long_other_texture_name',[.6,.3,.6])
    unusual=tinted_texture_name('../небезпечний файл',[.6,.6,.6])
    assert unusual.isascii() and '/' not in unusual and len(unusual)<=30


def test_tinted_texture_cache_cannot_reuse_untinted_or_other_factor():
    source=TextureSource('stone','fixture',lambda:b'', 'same-original-dds')
    names=['stone',tinted_texture_name('stone',[.6,.6,.6]),
           tinted_texture_name('stone',[.5,.5,.5])]
    keys=[make_cache_key(source,name,64,64,False,True,'medium') for name in names]
    assert len(set(keys))==3


def test_common_tint_applies_to_both_diffuse_layers_only():
    m=mesh();m.material=classify('M[DB][ML].mtd',
        {'g_Diffuse':'stone','g_Diffuse_2':'moss','g_Lightmap':'lm'},True,3)
    original=m.colors.copy();r=apply_definition(m,{'g_BlendMode':0,
        'g_DiffuseMapColor':[1,1,1],'g_DiffuseMapColorPower':.6})
    assert [x['source'] for x in r['texture_tints']]==['stone','moss']
    assert m.material.key.lightmap=='lm'
    np.testing.assert_array_equal(m.colors,original)
    assert m.material.lightmap_uv==2 and m.material.diffuse2_uv==1


def test_a_second_layer_without_a_lightmap_keeps_its_fade():
    # The mushroom hall under the Great Hollow: [M] ground with g_Diffuse_2 and no g_Lightmap.
    from dsconv.pipeline import _builtin_image
    layers={'g_Diffuse':'moss','g_Diffuse_2':'roots'}
    info=classify('M[DSB][M].mtd',layers,True,2);key=info.key
    assert (key.type,key.diffuse,key.diffuse2)==(F.MAT_LIGHTMAP_BLEND2,'moss','roots')
    assert info.diffuse2_uv==1 and key.lightmap.startswith('__')
    black=_builtin_image(key.lightmap)
    assert not black[...,:3].any() and (black[...,3]==255).all()
    assert classify('M[DSB][M].mtd',layers,True,1).key.type==F.MAT_LIT  # a character: one UV set
    lit=classify('M[DSB][ML].mtd',{**layers,'g_Lightmap':'lm'},True,2).key
    assert (lit.type,lit.lightmap,lit.diffuse2)==(F.MAT_LIGHTMAP,'lm','')


def test_unity_tint_does_not_duplicate_textures():
    m=mesh();key=m.material.key;original=m.colors.copy()
    r=apply_definition(m,{'g_BlendMode':1,'g_DiffuseMapColor':[1,1,1],
        'g_DiffuseMapColorPower':1})
    assert not r['texture_tints'] and m.material.key==key
    np.testing.assert_array_equal(m.colors,original)


def test_one_source_dds_in_diffuse_and_lightmap_roles_has_distinct_outputs():
    # Actual source examples m18_ao / m18_lit_black are used in both roles.
    # A tinted diffuse variant must never reuse the lightmap's half-gain job.
    from dsconv.geometry import MaterialRegistry
    m=mesh();m.material=classify('M[D][L].mtd',
        {'g_Diffuse':'shared','g_Lightmap':'shared'},True,2)
    result=apply_definition(m,{'g_BlendMode':0,'g_DiffuseMapColor':[1,1,1],
        'g_DiffuseMapColorPower':.6})
    registry=MaterialRegistry();registry.get(m.material.key)
    textures=dict(registry.textures())
    assert textures['shared']==F.TEX_LIGHTMAP
    assert textures[result['texture_tints'][0]['name']]==F.TEX_DIFFUSE
    assert m.material.key.diffuse!=m.material.key.lightmap


def test_character_specular_gain_is_source_scalar_before_clamp():
    from dsconv.material_source import character_specular_gain
    gain,status=character_specular_gain({'g_SpecularMapColor':[1,1,1],'g_SpecularMapColorPower':.9})
    assert gain==pytest.approx(.9) and status=='source scalar specular gain before lighting clamp'
    gain,status=character_specular_gain({'g_SpecularMapColor':[1,.5,1],'g_SpecularMapColorPower':.9})
    assert gain==1 and 'unsupported coloured' in status
    # The diffuse wording stays what existing reports and tests compare against.
    assert character_diffuse_gain({'g_DiffuseMapColor':[1,1,1],'g_DiffuseMapColorPower':.5})[1]==\
        'source scalar diffuse gain before lighting clamp'


def _srgb(lin):
    lin=np.asarray(lin,dtype=np.float64)
    return np.where(lin<=.0031308,lin*12.92,1.055*lin**(1/2.4)-.055)


def _linear(enc):
    enc=np.asarray(enc,dtype=np.float64)
    return np.where(enc<=.04045,enc/12.92,((enc+.055)/1.055)**2.4)


def test_specular_base_colour_adds_reflectance_in_linear_light():
    from dsconv.material_source import specular_base_colour
    diffuse=np.zeros((2,3,4),np.uint8);specular=np.zeros((2,3,4),np.uint8)
    diffuse[0,:,:3]=0;specular[0,:,:3]=[[200,150,90],[255,255,255],[1,2,3]]      # black diffuse: metal colour
    diffuse[1,0,:3]=[120,60,30];specular[1,0,:3]=0                              # no reflectance: diffuse kept
    diffuse[1,1,:3]=128;specular[1,1,:3]=128                                     # both: linear sum
    diffuse[1,2,:3]=250;specular[1,2,:3]=250                                     # clipped at white
    diffuse[...,3]=[[255,0,7],[128,255,1]];specular[...,3]=99                    # alpha: diffuse coverage
    d0,s0=diffuse.copy(),specular.copy()
    out=specular_base_colour(diffuse,specular)
    np.testing.assert_array_equal(diffuse,d0);np.testing.assert_array_equal(specular,s0)
    assert out.dtype==np.uint8 and out.shape==diffuse.shape
    np.testing.assert_array_equal(out[...,3],diffuse[...,3])
    np.testing.assert_array_equal(out[0,:,:3],specular[0,:,:3])
    np.testing.assert_array_equal(out[1,0,:3],diffuse[1,0,:3])
    expected=np.rint(255*_srgb(2*_linear(128/255)))
    assert (out[1,1,:3]==expected).all() and 128<expected<255
    assert (out[1,2,:3]==255).all()


def test_specular_base_colour_rejects_other_shapes_and_formats():
    from dsconv.material_source import specular_base_colour
    with pytest.raises(ValueError):specular_base_colour(np.zeros((2,2,4),np.uint8),np.zeros((4,4,4),np.uint8))
    with pytest.raises(ValueError):specular_base_colour(np.zeros((2,2,3),np.uint8),np.zeros((2,2,3),np.uint8))
    with pytest.raises(ValueError):specular_base_colour(np.zeros((2,2,4),np.float32),np.zeros((2,2,4),np.float32))


def test_median_texel_luma_samples_source_uv_with_wrap():
    from dsconv.material_source import median_texel_luma
    image=np.zeros((4,4,4),np.uint8);image[:,2:,:3]=200      # right half lit, v=0 is the top row
    image[0,0,:3]=[30,60,90]
    left=np.array([[.1,.6],[.2,.9],[1.1,.3]])               # 1.1 wraps to .1
    assert median_texel_luma(image,left)==0
    assert median_texel_luma(image,np.array([[.6,.1],[.9,.6],[.1,.6]]))==200
    assert median_texel_luma(image,np.array([[0,0]]))==60


def test_specular_base_texture_name_is_derived_and_fits_fields():
    from dsconv.material_source import specular_base_texture_name
    name=specular_base_texture_name('c3469_1','c3469_1_s')
    assert name==specular_base_texture_name('c3469_1','c3469_1_s')
    assert name.startswith('c3469_1') and name!='c3469_1' and len(name)<=30 and name.isascii()
    assert name!=specular_base_texture_name('c3469_1','c3469_2_s')
    assert name!=tinted_texture_name('c3469_1',[1,1,1])
    unusual=specular_base_texture_name('../небезпечний файл','x_s')
    assert unusual.isascii() and '/' not in unusual and len(unusual)<=30


def _convert_character(game_dir,out,model):
    import convert as CONV
    from dsconv import character as CH
    from dsconv import textures as T
    from dsconv.profiles import PROFILES
    tex3ds=CONV.find_tex3ds()
    if tex3ds is None:
        pytest.skip('tex3ds not available')
    r=CH.convert_character(game_dir/'chr',model,[],out,T.Tex3dsConverter(tex3ds,out/'cache',2),PROFILES['low'],(0,))
    c=F.read_container((out/f'{model}.dsa').read_bytes(),F.CHAR_MAGIC,F.CHAR_VERSION)
    names=[t[0].split(b'\0')[0].decode() for t in c.section('TEXT',F.TEXTURE_ENTRY)]
    return r,names,c.section('MATL',F.MATERIAL)


def test_boar_armour_colour_comes_from_its_specular_map(game_dir,tmp_path):
    from dsconv.material_source import specular_base_texture_name
    r,names,materials=_convert_character(game_dir,tmp_path,'c3460')
    # c3460's metal keeps its colour in g_Specular over a black g_Diffuse (c_3460_metal[dsb].mtd).
    base={d:specular_base_texture_name(d,d+'_s') for d in ('c3469_1','c3469_2')}
    assert names==[base['c3469_1'],base['c3469_2']]           # derived in place: no extra texture
    assert all((tmp_path/f'{n}.t3x').is_file() for n in names)
    assert not (tmp_path/'c3469_1.t3x').exists()
    got=sorted((m[-1].split(b'\0')[0].decode(),names[m[0]],round(m[8],6)) for m in materials)
    assert got==sorted([('c3460_1',base['c3469_1'],.9),('c3460_1_dull',base['c3469_1'],.7),
                        ('c3460_2',base['c3469_2'],1.0),('c3460_2',base['c3469_2'],.9),
                        ('c3460_2_ryoumen_dull',base['c3469_2'],.7),('c3460_2_ryoumen_dull',base['c3469_2'],.7),
                        ('c3460_2_ryoumen_metal',base['c3469_2'],1.0)])
    sources={(s['material'],s['mtd']):s for s in r.stats['source_materials']}
    assert sources[('c3460_1','c_3460_metal[dsb].mtd')]['colour']=='g_Diffuse + g_Specular'
    assert 'specular gain' in sources[('c3460_1','c_3460_metal[dsb].mtd')]['status']
    assert 'colour' not in sources[('c3460_1_dull','c_dullleather[dsb]_spec.mtd')]


@pytest.mark.parametrize('model,textures,gains',[
    ('c2550',['c2550','c2550_wp_a_0700','c2550_wp_a_1502','c2550_wp_a_0201','c2550_wp_a_1401'],[.6,.5,.6,.5,.6,.5,.5,.5,.5]),
    ('c2792',['c2799_am_a_9490','c2799_bd_a_9490_1','c2799_bd_a_9490_2','c2799_hd_a_9490','c2799_lg_m_9490',
              'c2799_wp_a_1514','c2792_wp_a_0259'],[.5]*9)])
def test_metal_with_a_coloured_diffuse_keeps_the_diffuse_path(game_dir,tmp_path,model,textures,gains):
    # Their P_Metal/C_Metal diffuse maps carry the colour (median 26..105 of 255): unchanged export.
    r,names,materials=_convert_character(game_dir,tmp_path,model)
    assert names==textures and [round(m[8],6) for m in materials]==gains
    assert all('colour' not in s for s in r.stats['source_materials'])


def test_a_wet_rock_takes_the_hue_of_its_mirror_light_as_well():
    from dsconv.material_source import wet_tint
    wet={'g_SpecularMapColor':[.608,.804,1],'g_SpecularMapColorPower':10}
    orange=np.array([.8,.486,0]);grey=wet_tint(orange,wet)
    assert grey.mean()==pytest.approx(orange.mean()) and grey.min()>.6*grey.max() and grey[0]>grey[1]>grey[2]
    for params in ({}, {**wet,'g_SpecularMapColorPower':1}, {**wet,'g_SpecularMapColor':[0,1,1]}):
        assert wet_tint(orange,params) is orange
    water=np.array([.13,.15,.2])
    assert wet_tint(water,wet) is water
