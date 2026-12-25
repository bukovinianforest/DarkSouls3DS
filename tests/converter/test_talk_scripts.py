"""Talk scripts (dsconv/gameplay/talk_scripts.py): the numbers shared with the C++ reader, and the real smith's file."""
import os
import re
from pathlib import Path

import pytest

from dsconv.gameplay import talk_scripts as T

HEADER = Path(__file__).parents[2] / "src/engine/assets/dsm_format.h"
GAME = os.environ.get("DS_SOURCE_ROOT")


def enum(name: str) -> list[str]:
    body = re.search(r"enum %s : uint8_t \{(.*?)\};" % name, HEADER.read_text(), re.S)[1]
    return [w for w in re.findall(r"\bkTalk\w+", body) if not w.endswith("Count")]


def test_numbers_match_the_reader():
    assert len(T.OPS) == len(enum("TalkOp")) and len(T.FUNCTIONS) == len(enum("TalkFunction"))
    operators = enum("TalkOperator")
    assert [operators.index(n) for n in ("kTalkEqual", "kTalkNotEqual", "kTalkLess", "kTalkGreaterEqual")] == [T.EQ, T.NE, T.LT, T.GE]
    assert enum("TalkOp")[:3] == ["kTalkSetFlag", "kTalkToPlayer", "kTalkOneLineHelp"]
    assert T.OPS[:3] == ("SetFlagState", "TalkToPlayer", "DisplayOneLineHelp")


@pytest.mark.skipif(not GAME, reason="needs the game")
def test_andre():
    data, report = T.build(Path(GAME), "m10_01_00_00", [101619])
    assert data[:4] == b"DTK1"
    assert b"gdsparam" not in data            # an ember is named, not numbered
    assert len(report["voices"]) > 50
