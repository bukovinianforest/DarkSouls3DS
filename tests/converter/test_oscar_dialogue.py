import pytest

from dsconv.gameplay.oscar_dialogue import HEADER, RECORD, encode, fnv1a


def dataset():
    return {"talk": {"conversations": [
        {"state": 10, "talk_param": 12000000, "exists": True, "rows": [
            {"row": 12000000, "msg": {"id": 12000000}, "voice_id": 812000000},
            {"row": 12000001, "msg": {"id": 12000001}, "voice_id": 812000001},
        ]},
        {"state": 26, "talk_param": 12000009, "exists": False, "rows": []},
    ], "generic_dialogs": [{"state": 20, "text": {"fmg": "Event_text", "id": 10020040}}]}}


def test_oscar_dialogue_pack_is_deterministic_and_bounded():
    source = dataset()
    text = {12000000: "Line one.", 12000001: "Line two."}
    events = {10020040: "What is your decision?"}
    a = encode(source, text, events)
    b = encode(source, text, events)
    assert a == b
    magic, version, count, payload_len, checksum = HEADER.unpack_from(a)
    assert (magic, version, count, payload_len) == (b"ODLG", 1, 3, len(a) - HEADER.size)
    assert checksum == fnv1a(a[HEADER.size:])
    state, row_id, msg_id, voice_id, text_len = RECORD.unpack_from(a, HEADER.size)
    assert (state, row_id, msg_id, voice_id, text_len) == (10, 12000000, 12000000, 812000000, 9)
    # The prompt is a separate source Event_text row, not invented UI copy.
    offset = HEADER.size
    for _ in range(2):
        _, _, _, _, n = RECORD.unpack_from(a, offset)
        offset += RECORD.size + n
    state, row_id, msg_id, voice_id, text_len = RECORD.unpack_from(a, offset)
    assert (state, row_id, msg_id, voice_id) == (20, 0, 10020040, 0)
    assert a[offset + RECORD.size:offset + RECORD.size + text_len] == b"What is your decision?"


def test_oscar_dialogue_pack_rejects_missing_or_oversize_fmg_text():
    with pytest.raises(ValueError, match="missing Conversation"):
        encode(dataset(), {12000000: "one"}, {10020040: "What is your decision?"})
    with pytest.raises(ValueError, match="invalid text"):
        encode(dataset(), {12000000: "x" * 513, 12000001: "two"}, {10020040: "What is your decision?"})


def test_oscar_dialogue_pack_rejects_empty_conversation_bank():
    with pytest.raises(ValueError, match="record count"):
        encode({"talk": {"conversations": []}}, {})


def test_oscar_dialogue_pack_requires_source_generic_dialog_text():
    with pytest.raises(ValueError, match="generic dialog references missing Event_text"):
        encode(dataset(), {12000000: "one", 12000001: "two"}, {})
