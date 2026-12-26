"""Moving textures: which materials move, and that the runtime's rows are the converter's."""
import re
from pathlib import Path
from types import SimpleNamespace


from dsconv import formats as F, texture_flow
from dsconv.material_source import apply_definition
from dsconv.materials import MaterialKey

HEADER = Path(__file__).parents[2] / "src/engine/assets/dsm_format.h"
LAVA = {"g_TexScrollType": 1, "g_TexScroll_0": (0.04, -0.01), "shader": "FRPG_Phn_ColDifSpcBmp.spx"}


def test_runtime_rows_are_the_converters():
    table = re.search(r"kTextureFlows\[\]\[2\] = \{(.*?)\};", HEADER.read_text(), re.S).group(1)
    rows = [tuple(float(x.rstrip("f")) for x in pair.split(",")) for pair in re.findall(r"\{([^{}]+)\}", table)]
    # v is stored upside down: what falls in the game falls in the port.
    assert rows == [(u / 1000, -v / 1000 if v else 0) for u, v in texture_flow.SPEEDS]
    assert len(set(texture_flow.SPEEDS)) == len(rows) < 255
    assert f"kFlowShift = {F.FLOW_SHIFT};" in HEADER.read_text()


def test_moving_materials():
    assert texture_flow.moving(LAVA) == (40, -10)
    assert texture_flow.moving(LAVA | {"shader": "FRPG_Snow_Lit.spx"}) is None
    assert texture_flow.moving(LAVA | {"shader": "FRPG_Water_Env.spx"}) is None
    assert texture_flow.moving(LAVA | {"g_TexScrollType": 0}) is None
    assert texture_flow.moving(LAVA | {"g_TexScroll_0": (0, 0)}) is None
    assert texture_flow.moving({}) is None
    value, word = texture_flow.bits(LAVA | {"g_TexScroll_0": (0.123, 0)})
    assert value == 0 and "stands still" in word


def test_definition_marks_the_material():
    key = MaterialKey(F.MAT_LIT, F.BLEND_OPAQUE, 0, F.PASS_OPAQUE, "lava", "", "", "A14_lava_M[DB].mtd")
    mesh = SimpleNamespace(material=SimpleNamespace(key=key), sway=None)
    record = apply_definition(mesh, LAVA | {"g_BlendMode": 0, "g_DiffuseMapColor": [1, 1, 1], "g_DiffuseMapColorPower": 1})
    row = mesh.material.key.sway >> F.FLOW_SHIFT
    assert texture_flow.SPEEDS[row - 1] == (40, -10) and record["flow_status"] == "moving texture"
    assert mesh.material.key.sway & 0xFF == 0


def test_the_validator_knows_every_flow():
    from dsconv.validate import material_motion_errors
    rows = range(len(texture_flow.SPEEDS) + 1)
    assert not any(material_motion_errors(n << F.FLOW_SHIFT | sway) for n in rows for sway in (0, F.SWAY_MOVES))
    assert material_motion_errors(len(rows) << F.FLOW_SHIFT) and material_motion_errors(F.SWAY_VERTICAL)
