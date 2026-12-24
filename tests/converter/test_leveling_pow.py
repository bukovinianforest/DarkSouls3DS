"""leveling's powf: glibc's where it exists, a rounded double elsewhere (Windows has no libm.so.6)."""
import ctypes

from dsconv.gameplay import leveling as L

# A CalcCorrectGraph row with both curve directions (positive and negative growth exponents).
ROW = {**{f"stageMaxVal{i}": v for i, v in enumerate((1, 15, 30, 50, 99))},
       **{f"stageMaxGrowVal{i}": v for i, v in enumerate((400, 594, 1100, 1500, 1900))},
       **{f"adjPt_maxGrowVal{i}": v for i, v in enumerate((1.5, 1.1, -1.2, -1.3, 1.0))}}


def test_without_glibc_the_rounded_double_is_used(monkeypatch):
    def missing(name):
        raise FileNotFoundError(f"Could not find module '{name}'")

    monkeypatch.setattr(ctypes, "CDLL", missing)
    assert L._load_pow() is L._pow_rounded


def test_both_implementations_give_the_same_whole_numbers(monkeypatch):
    native = [L.graph(ROW, x) for x in range(100)]
    monkeypatch.setattr(L, "_pow", L._pow_rounded)
    portable = [L.graph(ROW, x) for x in range(100)]
    assert [int(v) for v in portable] == [int(v) for v in native]
    assert portable[1] == 400 and portable[99] == 1900 and portable == sorted(portable)
