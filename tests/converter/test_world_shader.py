"""World VSH algebra/compiled ABI contracts; not a substitute for PICA200 captures."""
from pathlib import Path
import re
import struct
import subprocess

import numpy as np
import pytest

ROOT = Path(__file__).resolve().parents[2]
SHADER = ROOT / "shaders/world.v.pica"


def test_preview_no_fog_covers_auxiliary_passes():
    source=(ROOT/'src/lighting/preview/lighting_preview_3ds.cpp').read_text()
    assert 'surface_settings.fog=surface_settings.fog && !debug.no_fog;' in source
    for method in ('drawShadows','drawWater','drawBonfires'):
        call=re.search(rf'surfaces\.{method}\((.*?)\);',source,re.S)
        assert call and 'surface_settings' in call[1]
        assert 'renderer.settings()' not in call[1]


def test_full_distance_fog_has_explicit_off_switch_and_matching_depth():
    source=(ROOT/'src/runtime/map_loading.cpp').read_text()
    assert 'map_.rset.fog = cfg.atmospheric_fog;' in source
    assert 'map_.rset.distance_fog = true;' in source
    assert 'cfg.atmospheric_fog ? FogDepthMode::Linear : FogDepthMode::Perspective' in source
    assert source.index('map_.rset.fog =')<source.index('renderer.bindScene(')
    config=(ROOT/'src/app/app_config.cpp').read_text()
    assert '"atmospheric_fog"' in config and 'cfg->atmospheric_fog = atoi(val) != 0' in config
    lighting=(ROOT/'src/runtime/runtime_lighting.cpp').read_text()
    assert 'lcfg.fog_depth = map_.rset.fog_depth;' in lighting
    assert 'lcfg.distance_fog = map_.rset.distance_fog;' in lighting
    # All affected passes consume this setting, including non-character surfaces.
    renderer=(ROOT/'src/engine/renderer/renderer.cpp').read_text()
    surfaces=(ROOT/'src/visuals/surface_effects.cpp').read_text()
    assert renderer.count('if (settings_.fog')>=2
    assert 'if(settings.fog)' in surfaces
    assert 'fogDepthScale(settings.fog_depth,settings.znear)' in surfaces
    assert 'C3D_DepthMap(true,-1.0f,0.0f);' in renderer # restore Z for screen-space passes


STANDING, FLOWING = "mul outtc0, uvScale.xxxx, intc0", "add r3,     flow, intc0\n\tmul outtc0, uvScale.xxxx, r3"


def standing_shader(source):
    """The shader without the shift of moving textures."""
    assert source.count(FLOWING) == 1
    return source.replace(FLOWING, STANDING)


def reference_shader(source):
    """Reconstruct the preserved 23-instruction path for this bounded optimization."""
    source = standing_shader(source) if FLOWING in source else source
    for i, component in enumerate("xyz"):
        direct = f"mul outtc{i}, uvScale.{component * 4}, intc{i}"
        assert source.count(direct) == 1
        source = source.replace(direct, f"mul r1.xy, uvScale.{component * 2}, intc{i}\n\tmov outtc{i}, r1")
    assert source.count("max r3.xyz, zeros, r3") == 1
    source = source.replace("max r3.xyz, zeros, r3", "max r3.xyz, zeros, r3\n\tmov r3.w, ones")
    assert source.count("mul r4.xyz, r4, r3") == 1
    return source.replace("mul r4.xyz, r4, r3", "mul r4, r4, r3")


def compiled_contract(data):
    # Header/table offsets match libctru/source/gpu/shbin.c and gpu/shbin.h.
    def u32(offset):
        return struct.unpack_from("<I", data, offset)[0]

    assert data[:4] == b"DVLB" and u32(4) == 1
    program = 12
    entry = u32(8)
    assert data[program:program + 4] == b"DVLP" and data[entry:entry + 4] == b"DVLE"
    code_size = u32(program + 12)
    code = struct.unpack_from(f"<{code_size}I", data, program + u32(program + 8))

    def table(offset_field, count_field, stride):
        offset = entry + u32(entry + offset_field * 4)
        size = u32(entry + count_field * 4) * stride
        assert offset + size <= len(data)
        return data[offset:offset + size]

    uniform_data = table(12, 13, 8)
    symbols = entry + u32(entry + 56)
    uniforms = []
    for offset, start, end in struct.iter_unpack("<IHH", uniform_data):
        name = data[symbols + offset:data.index(b"\0", symbols + offset)].decode()
        uniforms.append((name, start, end))
    return {
        "instructions": code_size, "code": code,
        "outputs": table(10, 11, 8), "constants": table(6, 7, 20),
        "uniforms": uniforms,
    }


def test_world_vsh_reduces_instructions_with_identical_compiled_interface(tmp_path):
    picasso = ROOT / "third_party/devkitpro/tools/bin/picasso"
    if not picasso.is_file():
        pytest.skip("picasso absent")
    source = standing_shader(SHADER.read_text())
    binaries = []
    for name, text in (("reference", reference_shader(source)), ("candidate", source)):
        path = tmp_path / (name + ".v.pica")
        binary = tmp_path / (name + ".shbin")
        path.write_text(text)
        subprocess.run([str(picasso), "-o", str(binary), str(path)], check=True, capture_output=True)
        binaries.append(compiled_contract(binary.read_bytes()))
    reference, candidate = binaries
    # The source-world key light adds 3 instructions. The rejected gamma2
    # experiment must not return to this production shader.
    # Preserve the original four-instruction UV/alpha saving independently of
    # that feature, and keep its compiled cost bounded at three.
    assert reference["instructions"]-candidate["instructions"] == 4
    # The lamp in the hand adds a block of fifteen, skipped while it does not burn.
    assert candidate["instructions"] <= 19+3+15
    for name in ("outputs", "constants", "uniforms"):
        assert reference[name] == candidate[name]
    # Position/depth/W arithmetic is not part of this optimization.
    assert reference["code"][:6] == candidate["code"][:6]
    outputs = list(struct.iter_unpack("<HHBBBB", candidate["outputs"]))
    assert [row[0] for row in outputs] == [0, 2, 3, 5, 6]  # position, colour, three 2D UVs


def test_plants_sway_without_another_instruction(tmp_path):
    """The shift is the free byte of the normal times one uniform: 0 leaves the position to the bit, and the step that
    turns the normal into numbers now does the same for the byte."""
    picasso = ROOT / "third_party/devkitpro/tools/bin/picasso"
    if not picasso.is_file():
        pytest.skip("picasso absent")
    source = SHADER.read_text()
    shift, scaled = "mad r0.xyz, r2.wwww, sway, inpos", "mul r2, inv127, innrm"
    assert source.count(shift) == source.count(scaled) == 1 and source.count("inpos") == 2 and source.count(" sway") == 2
    assert source.index(scaled) < source.index(shift) < source.index("dp4 outpos.x, mvp[0], r0")
    still = source.replace(".fvec sway", ";").replace(shift, "mov r0.xyz, inpos").replace(scaled, "mul r2.xyz, inv127, innrm")
    built = []
    for name, text in (("still", still), ("sway", source)):
        path, binary = tmp_path / (name + ".v.pica"), tmp_path / (name + ".shbin")
        path.write_text(text)
        subprocess.run([str(picasso), "-o", str(binary), str(path)], check=True, capture_output=True)
        built.append(compiled_contract(binary.read_bytes()))
    assert built[0]["instructions"] == built[1]["instructions"]
    assert built[0]["outputs"] == built[1]["outputs"] and built[0]["constants"] == built[1]["constants"]
    old, new = (dict((n, (a, b)) for n, a, b in row["uniforms"]
                      if n != "flow" and not n.startswith("lamp")) for row in built)   # both are set by name
    assert new.pop("sway")[0] > max(end for _, end in new.values()) and new == old   # behind the others, which stay


def test_moving_textures_cost_one_instruction(tmp_path):
    """The shift is added to the stored numbers of the first texture alone, before their scale."""
    picasso = ROOT / "third_party/devkitpro/tools/bin/picasso"
    if not picasso.is_file():
        pytest.skip("picasso absent")
    built = []
    for name, text in (("still", standing_shader(SHADER.read_text())), ("flow", SHADER.read_text())):
        path, binary = tmp_path / (name + ".v.pica"), tmp_path / (name + ".shbin")
        path.write_text(text)
        subprocess.run([str(picasso), "-o", str(binary), str(path)], check=True, capture_output=True)
        built.append(compiled_contract(binary.read_bytes()))
    assert built[1]["instructions"] == built[0]["instructions"] + 1
    assert built[0]["outputs"] == built[1]["outputs"] and built[0]["constants"] == built[1]["constants"]


def test_skinning_palette_still_fits_pica_uniform_file(tmp_path):
    picasso=ROOT/'third_party/devkitpro/tools/bin/picasso'
    if not picasso.is_file():pytest.skip('picasso absent')
    output=tmp_path/'skin.shbin'
    subprocess.run([str(picasso),'-o',str(output),str(ROOT/'shaders/skinned.v.pica')],check=True,capture_output=True)
    contract=compiled_contract(output.read_bytes())
    # No new float registers may displace the accepted dual-quaternion palette.
    # DVLE stores float registers with 0x10 bias; c95 is the fixed constant,
    # whereas the exported palette ends at c94 (see libctru gpu/shbin.h).
    assert all(16<=start<=end<=16+94 for name,start,end in contract['uniforms'])
    bones=next((start,end) for name,start,end in contract['uniforms'] if name=='bones')
    assert bones[1]-bones[0]+1==84 and bones[1]-16==94
    constants=list(struct.iter_unpack('<HH4I',contract['constants']))
    assert max(row[1] for row in constants)==95


def test_world_vsh_alpha_remains_vertex_alpha_for_all_byte_values():
    source = SHADER.read_text()
    reference_shader(source)  # guards the production operand/write masks modeled below
    assert "mov r3.w" not in source
    # This checks finite float32 algebra, not native shader execution/float24 rounding.
    colors = np.tile(np.arange(256, dtype=np.float32)[:, None], (1, 4))
    inv255 = np.float32(0.003921569)
    for ambient in (-8, 0, .125, .5, 1, 4, 100):
        rgb = np.maximum(np.float32(0), np.float32(ambient))
        reference = np.minimum(np.float32(1), colors * inv255 * np.array([rgb, rgb, rgb, 1], dtype=np.float32))
        candidate = colors * inv255
        candidate[:, :3] *= rgb
        candidate = np.minimum(np.float32(1), candidate)
        np.testing.assert_array_equal(reference, candidate)
        np.testing.assert_array_equal(candidate[:, 3], np.minimum(np.float32(1), colors[:, 3] * inv255))


@pytest.mark.parametrize("index,component", list(enumerate("xyz")))
def test_world_vsh_uv_outputs_are_direct_single_writes(index, component):
    source = SHADER.read_text()
    writes = re.findall(rf"^\s*\w+\s+outtc{index}(?:\.[xyzw]+)?,.*$", source, re.M)
    assert len(writes) == 1
    assert writes[0].strip() == f"mul outtc{index}, uvScale.{component * 4}, {'r3' if index == 0 else f'intc{index}'}"
    assert not re.search(r"^\s*mov\s+outtc", source, re.M)
    reference = reference_shader(source)
    assert f"mul r1.xy, uvScale.{component * 2}, intc{index}" in reference
