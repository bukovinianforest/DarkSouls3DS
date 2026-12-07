import sys
import os
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "asset_converter"))
sys.path.insert(0, str(ROOT / "tests" / "fixtures"))

# Isolated dirty-source worktrees reuse the owner's original read-only dataset.
GAME_DIR = Path(os.environ.get("DS_SOURCE_ROOT", ROOT / "content" / "Dark Souls Remastered"))
CONVERTED = ROOT / "assets" / "generated" / "low" / "sdmc" / "3ds" / "DarkSouls3DS" / "maps" / "m18_01_00_00"


@pytest.fixture(scope="session")
def fixture_dir(tmp_path_factory):
    import make_fixture
    out = tmp_path_factory.mktemp("fixture")
    make_fixture.build(out)
    return out


@pytest.fixture(scope="session")
def game_dir():
    if not (GAME_DIR / "DarkSoulsRemastered.exe").exists():
        pytest.skip("Dark Souls Remastered files not available")
    return GAME_DIR
