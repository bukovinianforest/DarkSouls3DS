import os
import re
import sys
from pathlib import Path

import pytest

from dsconv import ambience as AM, formats as F

ROOT = Path(__file__).resolve().parents[2]
GAME = Path(os.environ.get("DS_SOURCE_ROOT", ROOT / "content" / "Dark Souls Remastered"))
BURG = "m10_01_00_00"


def test_gargoyle_music_and_roof_wind(tmp_path):
    if not GAME.exists():
        pytest.skip("original game unavailable")
    sys.path.insert(0, str(ROOT / "tools"))
    from build_system.ports import audio

    audio.burg_music(GAME, tmp_path)
    folder = tmp_path / "maps" / BURG
    data = (folder / "gargoyle_music.dsb").read_bytes()
    c = F.read_container(data, F.AMBIENCE_MAGIC, F.AMBIENCE_VERSION)
    emitters = c.section("AEMT", F.AMBIENT_EMITTER)
    streams = c.section("ASTR", F.AMBIENT_STREAM)
    assert [e[0] for e in emitters] == [100100000]
    assert len(streams) == 2 and all(s[4] == 2 for s in streams)  # intro + loop, stereo
    # 1013801 and six unnamed type-0 events (entity -1) play sound 100100001; only 1013801 is toggled.
    assert len(AM.emitters_with_sound(folder / "ambience.dsb", 100100001)) == 7
    header = (ROOT / "src/gameplay/boss/bell_gargoyle_source_tables.h").read_text()
    m = re.search(r'kRoofWindName\[\]="([^"]*)"', header)
    name = m.group(1).replace("\\?", "?")
    assert re.search(r"kRoofWindSound=100100001;", header)
    assert len(AM.emitters_named(folder / "ambience.dsb", 100100001, name)) == 1
