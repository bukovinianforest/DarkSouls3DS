"""EVS / ESP readers on small hand-written scripts (no game files; soulstruct supplies the stubs)."""
import pytest

from dsconv.gameplay import dialogue_data as D
from dsconv.gameplay import event_data as E
from dsconv.gameplay import item_data as I

EVS = '''
@ContinueOnRest(0)
def Constructor():
    """Event 0"""
    RegisterBonfire(bonfire_flag=11810992, obj=1811960, reaction_distance=1.0)
    Event_11810100(3, obj=1811103, obj_act_id=11810103, text=10010869)
    if FlagEnabled(16):
        DisableObject(1811990)
    else:
        Event_11810001()


@ContinueOnRest(11810100)
def Event_11810100(_, obj: Object | int, obj_act_id: int, text: EventText | int):
    """Event 11810100"""
    if ThisEventSlotFlagEnabled():
        return
    MAIN.Await(ObjectActivated(obj_act_id=obj_act_id))
    EnableFlag(obj_act_id)
    DisableFlagRange((1060, 1062))


@RestartOnRest(11810001)
def Event_11810001():
    """Event 11810001"""
    AND_1.Add(HealthRatio(1810800) <= 0.0)
    MAIN.Await(AND_1)
    EnableFlag(16)
    AwardItemLot(2660, host_only=True)
'''

ESP = '''
class State_0(State):
    def test(self):
        return State_1

class State_1(State):
    def enter(self):
        TalkToPlayer(talk_param_id=100, unk1=-1, unk2=-1)
    def test(self):
        if GetFlagState(500) == 1 and IsPlayerTalkingToMe() == 1:
            return State_2
        elif GetFlagState(500) == 0:
            return State_3
        else:
            return State_1

class State_2(State):
    def enter(self):
        SetFlagState(flag=500, state=1)

class State_3(State):
    def exit(self):
        DebugEvent(message='x')
'''


@pytest.fixture(scope="module")
def script():
    return E.parse_evs(EVS, "m00", "event/m00.emevd.dcx")


def test_events_rest_and_params(script):
    assert script.event(11810100).rest == "ContinueOnRest"
    assert script.event(11810001).rest == "RestartOnRest"
    assert [p for p, _ in script.event(11810100).params] == ["obj", "obj_act_id", "text"]


def test_positional_arguments_are_named_from_stubs(script):
    bonfire = E.find(script.event(0).calls, "RegisterBonfire")[0]
    assert bonfire.args == {"bonfire_flag": 11810992, "obj": 1811960, "reaction_distance": 1.0}
    award = E.find(script.event(11810001).calls, "AwardItemLot")[0]
    assert award.args["item_lot"] == 2660


def test_instances_slots_and_resolution(script):
    inst = script.instance(11810100, 3)
    assert inst.args == {"obj": 1811103, "obj_act_id": 11810103, "text": 10010869}
    resolved = script.resolved(inst)
    assert E.find(resolved, "EnableFlag", flag=11810103)
    assert E.find(resolved, "ObjectActivated", True, obj_act_id=11810103)
    assert E.slot_flag(11810100, 3) == 11810103
    with pytest.raises(KeyError):
        script.instance(11810100, 4)


def test_conditions_guards_and_returns(script):
    calls = script.event(11810001).calls
    hr = E.find(calls, "HealthRatio")[0]
    assert hr.in_condition and hr.args["compare"] == "<=" and hr.args["value"] == 0.0
    assert not E.find(calls, "EnableFlag")[0].in_condition
    disable = E.find(script.event(0).calls, "DisableObject")[0]
    assert disable.guards == ("FlagEnabled(16)",)
    started_in_else = [i for i in script.instances if i.event_id == 11810001][0]
    assert started_in_else.guards == ("not (FlagEnabled(16))",)
    after_return = E.find(script.resolved(script.instance(11810100, 3)), "EnableFlag")[0]
    assert after_return.guards == ("not (ThisEventSlotFlagEnabled())",)


def test_flag_writes_expand_ranges(script):
    writes = E.flag_writes(script.resolved(script.instance(11810100, 3)))
    assert sorted((f, v) for f, v, _ in writes) == [(1060, 0), (1061, 0), (1062, 0), (11810103, 1)]


def test_undefined_event_is_an_error():
    with pytest.raises(ValueError):
        E.parse_evs(EVS + "\n\n@ContinueOnRest(1)\ndef Event_1():\n    Event_99()\n", "m00", "f")


def test_esp_states_transitions_and_flags():
    t = D.parse_esp(ESP, 1, "f", "t000001.esd")
    assert sorted(t.states) == [0, 1, 2, 3]
    tr = t.states[1].transitions
    assert [(x.target, x.flags) for x in tr] == [(2, [(500, 1)]), (3, [(500, 0)]), (1, [])]
    assert tr[0].functions == ["IsPlayerTalkingToMe"] and tr[2].condition == "else"
    assert t.commands("SetFlagState")[0][1].args == {"flag": 500, "state": 1}
    assert t.commands("DebugEvent")[0][0] == 3
    assert D.Graph.of(t).reachable(0) == {0, 1, 2, 3}


def test_esp_missing_target_is_an_error():
    with pytest.raises(ValueError):
        D.parse_esp("class State_0(State):\n    def test(self):\n        return State_9\n", 1, "f", "e")


def test_conversation_rows_run_until_a_gap():
    rows = {100: {"msgId": 1, "voiceId": 2}, 101: {"msgId": 3, "voiceId": 4}, 103: {"msgId": 5, "voiceId": 6}}
    assert [r.row for r in D.conversation_rows(rows, 100)] == [100, 101]
    assert D.conversation_rows(rows, 102) == []


def test_lot_rows_and_chain():
    def lot(cat, item, flag):
        r = {f"{k}0{i}": 0 for k in ("lotItemCategory", "lotItemId", "lotItemNum", "lotItemBasePoint", "getItemFlagId")
             for i in range(1, 9)}
        r.update({"lotItemCategory01": cat, "lotItemId01": item, "lotItemNum01": 1, "lotItemBasePoint01": 100,
                  "getItemFlagId": flag, "lotItem_Rarity": 0})
        return r

    class T:
        rows = {10: lot(0x40000000, 2011, 50), 11: lot(0, 852000, 51), 20: lot(-1, -1, -1)}

    tables = {"ItemLotParam": T}
    assert I.lot_chain(tables, 10) == [10, 11]
    d = I.read_lot(tables, 10).to_dict()
    assert d["get_item_flag"] == 50 and d["slots"][0]["category"] == "goods"
    assert I.read_lot(tables, 11).items()[0].category == "weapon"
    assert I.read_lot(tables, 20).items() == [] and I.read_lot(tables, 20).slots[0].category == "none"
    assert I.read_lot(tables, 99) is None
