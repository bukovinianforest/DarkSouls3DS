import pytest
from dsconv.collision import source_filter_flags
from dsconv import formats as F


def test_source_filter_roundtrip_and_bounds():
    for value in range(256):
        flags=source_filter_flags(value)
        assert flags&F.COLL_PART_SOURCE_FILTER
        assert flags>>8==value
    for value in (-1,256):
        with pytest.raises(ValueError):source_filter_flags(value)


def test_map_names_do_not_define_role():
    # Different arbitrary names with the same source filter produce the same semantics.
    assert source_filter_flags(20)==4|(20<<8)
    assert source_filter_flags(8)!=source_filter_flags(9)
