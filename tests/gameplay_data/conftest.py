import json
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "asset_converter"))

GAME_DIR = ROOT / "content" / "Dark Souls Remastered"
DATA_DIR = ROOT / "data" / "gameplay" / "asylum"
DATASETS = ("progression", "oscar", "enemies", "items", "bonfires", "asylum_demon_events", "level_exit")


@pytest.fixture(scope="session")
def committed():
    return {n: json.loads((DATA_DIR / f"{n}.json").read_text(encoding="utf-8")) for n in DATASETS}


@pytest.fixture(scope="session")
def game_dir():
    if not (GAME_DIR / "DarkSoulsRemastered.exe").exists():
        pytest.skip("Dark Souls Remastered files not available")
    return GAME_DIR


@pytest.fixture(scope="session")
def context(game_dir):
    from dsconv.gameplay import asylum
    return asylum.Context.load(game_dir)


@pytest.fixture(scope="session")
def regenerated(context):
    from dsconv.gameplay import extract
    return extract.build_all(context)
