"""Original source is local/optional; malformed/revision guards always run."""
import os
from pathlib import Path
from types import SimpleNamespace
import pytest
from dsconv.gameplay.bonfire_actions import event_common


def test_unreviewed_event_chunk_rejected(monkeypatch):
    from soulstruct.containers import Binder
    entries=[SimpleNamespace(entry_id=i,data=b'changed original bytecode') for i in (0,1)]
    monkeypatch.setattr(Binder,'from_path',lambda _:SimpleNamespace(entries=entries))
    with pytest.raises(ValueError,match='unreviewed'):
        event_common(SimpleNamespace(path=lambda rel:Path(rel)))


def test_missing_original_chunk_rejected(monkeypatch):
    from soulstruct.containers import Binder
    monkeypatch.setattr(Binder,'from_path',lambda _:SimpleNamespace(entries=[]))
    with pytest.raises(ValueError,match='unreviewed'):
        event_common(SimpleNamespace(path=lambda rel:Path(rel)))


def test_original_kindling_source_deterministic():
    from dsconv.gameplay.sources import Sources
    root=Path(os.environ.get('DSR_GAME_DIR','content/Dark Souls Remastered'))
    if not root.is_dir():pytest.skip('original DSR source not supplied')
    a,b=Sources.open(root),Sources.open(root)
    result=event_common(a)
    assert result==event_common(b) and a.manifest()==b.manifest()
    assert (result['animation'],result['seated'],result['leave'],result['request'])==(7699,7701,7702,10)
    assert abs(result['commit_time']-110/30)<1e-6


def test_original_gradient_native_and_weapon_input():
    from dsconv.gameplay.native_damage import extract
    from dsconv.gameparam import scan_gameparam
    root=Path(os.environ.get('DSR_GAME_DIR','content/Dark Souls Remastered'))
    if not root.is_dir():pytest.skip('original DSR source not supplied')
    native=extract(root/'DarkSoulsRemastered.exe')['action_gradient']
    assert native['handler_rva']==0x33ef00 and native['weapon_input_vtable_offset']==0x588
    tables,_=scan_gameparam(root)
    weapon=tables['EquipParamWeapon'].rows[202000]
    assert weapon['weight']==3 and weapon['weaponWeightRate']==0
