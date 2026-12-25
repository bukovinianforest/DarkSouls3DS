"""Talk scripts of a map's characters for the runtime: `maps/<map>/talk.dtk`.

    python -m dsconv.gameplay.talk_scripts --game-dir <DSR> --map m10_01_00_00 --out <map dir> [--talk 101619 ...]

Without --talk every script the map's character placements name is written. The original's state machines are kept: a
state's commands with their arguments and its transitions in order, each condition as postfix code (dsm_format.h,
TalkCode). Beside them: the lines they speak (TalkParam and its text), the texts of their lists and dialogs, and the
ShopLineupParam rows of the shops they open. The file holds game text and stays local.

A command the port has no use for is left out (IGNORED); one it lacks a system for, and a function it does not know,
which then reads 0, are listed in the report.
"""
from __future__ import annotations

import argparse
import ast
import json
import re
import struct
from collections import Counter
from pathlib import Path

from .. import formats as F
from ..gamedir import map_file
from . import dialogue_data as D, npc_data as N
from .item_catalog import ascii_text, key
from .sources import Sources, fmg_tables

# In the order of dsf::TalkOp and dsf::TalkFunction (tests/converter/test_talk_scripts.py compares them).
OPS = ("SetFlagState", "TalkToPlayer", "DisplayOneLineHelp", "ForceEndTalk", "AddTalkListData", "ClearTalkListData",
       "ShowShopMessage", "CloseShopMessage", "OpenGenericDialog", "ForceCloseGenericDialog", "CloseMenu", "OpenRegularShop",
       "OpenEnhanceShop", "CombineMenuFlagAndEventFlag", "OpenEquipmentChangeOfPurposeShop", "OpenRepairShop",
       "OpenItemAcquisitionMenu", "PlayerEquipmentQuantityChange", "RemoveMyAggro", "ChangePlayerStats", "BreakCovenantPledge",
       "ReplaceTool", "SetAquittalCostMessageTag", "SubtractAcquittalCostFromPlayerSouls", "OpenSellShop")
SAME_OP = {"ForceCloseMenu": "CloseMenu", "ClearPlayerDamageInfo": "RemoveMyAggro"}
# DebugEvent prints; the Clear... of progress and action states reset what the runtime derives anew each step; gestures
# are not part of the port; CollectJustPyromancyFlame hides from a list what its menu flags hide already; the ranking
# commands are for online play; ChangeMotionOffsetID turns a head; nothing reads the random number of the RNG commands;
# the rest only animates or times the original's own menus.
IGNORED = {"CollectJustPyromancyFlame", "OpenArenaRanking", "AddIzalithRankingPoints", "ChangeMotionOffsetID",
           "SetRNGSeed", "ShuffleRNGSeed",
           "DebugEvent", "ClearTalkProgressData", "ClearTalkDisabledState", "ClearTalkActionState", "SetUpdateDistance",
           "SetTalkTime", "RequestUnlockTrophy", "AcquireGesture", "ReportConversationEndToHavokBehavior", "Command_talk_1_77"}
FUNCTIONS = ("", "GetDistanceToPlayer", "GetRelativeAngleBetweenPlayerAndSelf", "GetPlayerYDistance", "CheckSelfDeath",
             "IsCharacterDisabled", "GetFlagState", "GetGenericDialogButtonResult", "IsGenericDialogOpen", "IsMenuOpen",
             "HasTalkEnded", "IsAttackedBySomeone", "GetOneLineHelpStatus", "GetTalkListEntryResult", "IsPlayerDead",
             "IsPlayerTalkingToMe", "HasDisableTalkPeriodElapsed", "IsEquipmentIDObtained", "IsPlayerAttacking",
             "IsPlayerMovingACertainDistance", "DidYouDoSomethingInTheMenu", "GetSelfHP", "IsTalkingToSomeoneElse",
             "ComparePlayerStatus", "GetStatus", "DoesSelfHaveSpEffect", "ComparePlayerAcquittalPrice", "GetPlayerChrType",
             "IsEquipmentIDEquipped", "ComparePlayerInventoryNumber", "GetPlayerRemainingHP",
             "RelativeAngleBetweenTwoPlayers_SpecifyAxis")
SAME_FUNCTION = {"HasPlayerBeenAttacked": "IsAttackedBySomeone"}
# One player, always the host; no ranking is shown; equipment does not wear out.
ZERO = {"IsClientPlayer", "IsMultiplayerInProgress", "IsRankingMenuOpen", "IsPlayerCurrentWeaponDamaged"}
CONSTANT, CALL, OPERATOR, THOUSANDTHS = range(4)
EQ, NE, LT, LE, GT, GE, AND, OR, NOT, ADD = range(10)
COMPARE = {ast.Eq: EQ, ast.NotEq: NE, ast.Lt: LT, ast.LtE: LE, ast.Gt: GT, ast.GtE: GE}
MAX_ARGUMENTS, STACK = 5, 24                              # dsf::kTalkMaxArguments, kTalkStack
KIND = {0: "weapon", 1: "protector", 2: "accessory", 3: "goods", 4: "goods"}   # ShopLineupParam.equipType


class Pool:
    def __init__(self):
        self.rows, self.index = [], {}

    def add(self, value) -> int:
        if value not in self.index:
            self.index[value] = len(self.rows)
            self.rows.append(value)
        return self.index[value]


class Writer:
    def __init__(self):
        self.constants, self.text, self.text_at = Pool(), bytearray(), {}
        self.code, self.arguments, self.commands, self.transitions, self.states, self.scripts = [], [], [], [], [], []
        self.gaps = Counter()

    def string(self, text: str) -> int:
        text = ascii_text(text)
        if text not in self.text_at:
            self.text_at[text] = len(self.text)
            self.text += text.encode("ascii") + b"\0"
        return self.text_at[text]

    def condition(self, source: str) -> list[int]:
        """Postfix words of an ESP condition; none for an unconditional transition."""
        if source in ("always", "else"):
            return []
        words, depth = [], [0, 0]

        def emit(kind: int, operand: int, change: int):
            if not 0 <= operand < 4096:
                raise ValueError(f"talk code operand {operand}")
            words.append(kind << 12 | operand)
            depth[0] += change
            depth[1] = max(depth)

        def visit(n: ast.AST):
            if isinstance(n, ast.Constant) or isinstance(n, ast.UnaryOp) and isinstance(n.op, ast.USub):
                value = ast.literal_eval(n)
                whole = int(value) == value
                emit(CONSTANT if whole else THOUSANDTHS, self.constants.add(int(value) if whole else round(value * 1000)), 1)
            elif isinstance(n, ast.Call):
                name = SAME_FUNCTION.get(n.func.id, n.func.id)
                if n.keywords or name not in FUNCTIONS and name not in ZERO:
                    self.gaps[f"function {name}"] += 1
                if name not in FUNCTIONS:
                    emit(CALL, 0, 1)
                    return
                for a in n.args:
                    visit(a)
                emit(CALL, len(n.args) << 8 | FUNCTIONS.index(name), 1 - len(n.args))
            elif isinstance(n, ast.Compare) and len(n.ops) == 1:
                visit(n.left)
                visit(n.comparators[0])
                emit(OPERATOR, COMPARE[type(n.ops[0])], -1)
            elif isinstance(n, ast.BoolOp):
                visit(n.values[0])
                for v in n.values[1:]:
                    visit(v)
                    emit(OPERATOR, AND if isinstance(n.op, ast.And) else OR, -1)
            elif isinstance(n, ast.UnaryOp) and isinstance(n.op, ast.Not):
                visit(n.operand)
                emit(OPERATOR, NOT, 0)
            elif isinstance(n, ast.BinOp) and isinstance(n.op, ast.Add):
                visit(n.left)
                visit(n.right)
                emit(OPERATOR, ADD, -1)
            else:
                raise ValueError(f"talk condition {ast.dump(n)}")

        visit(ast.parse(source, mode="eval").body)
        if depth[0] != 1 or depth[1] > STACK:
            raise ValueError(f"talk condition stack {depth}")
        return words

    def command_rows(self, commands) -> int:
        count = 0
        for c in commands:
            name = SAME_OP.get(c.name, c.name)
            if name in IGNORED:
                continue
            if name not in OPS:
                self.gaps[f"command {name}"] += 1
                continue
            values = [int(v) for v in c.args.values()]
            if len(values) > MAX_ARGUMENTS:
                raise ValueError(f"{name}: {len(values)} arguments")
            self.commands.append((OPS.index(name), len(values), len(self.arguments)))
            self.arguments += values
            count += 1
        return count

    def script(self, script: D.TalkScript) -> None:
        first, ids = len(self.states), sorted(script.states)
        row = {s: first + k for k, s in enumerate(ids)}
        for s in ids:
            state = script.states[s]
            command, transition = len(self.commands), len(self.transitions)
            enter, leave = self.command_rows(state.enter), self.command_rows(state.exit)
            for t in state.transitions:
                words = self.condition(t.condition)
                self.transitions.append((row[t.target], len(words), len(self.code)))
                self.code += words
            self.states.append((s, command, transition, enter, leave, len(self.transitions) - transition, 0))
        self.scripts.append((script.talk_id, first, len(ids), row[min(ids)], 0))


def shop_rows(tables: dict, ranges: list[tuple[int, int]]) -> list[tuple]:
    out = []
    for ident, r in sorted(tables["ShopLineupParam"].rows.items()):
        if not any(a <= ident <= b for a, b in ranges):
            continue
        if int(r["qwcId"]) != -1:
            raise ValueError(f"shop row {ident}: tendency {r['qwcId']}")
        trade = (0, 0)
        if int(r["mtrlId"]) >= 0:
            m = tables["EquipMtrlSetParam"].rows[int(r["mtrlId"])]
            need = [(int(m[f"materialId{i:02d}"]), int(m[f"itemNum{i:02d}"])) for i in range(1, 6)
                    if int(m[f"materialId{i:02d}"]) > 0 and int(m[f"itemNum{i:02d}"]) > 0]
            if len(need) != 1:
                raise ValueError(f"shop row {ident}: materials {need}")
            trade = need[0]
        out.append((ident, key(KIND[int(r["equipType"])], int(r["equipId"])), int(r["value"]), max(0, int(r["eventFlag"])),
                    trade[0], int(r["sellQuantity"]), trade[1], 0))
    return out


def people(src: Sources, map_id: str, placements) -> set[int]:
    """Talk ids of the placed characters that have a script, without the bonfires' menus."""
    scripts = D.load_talk_scripts(src, map_id)
    return {p["talk_id"] for p in placements if p["talk_id"] in scripts
            and not scripts[p["talk_id"]].commands("StartBonfireAnimLoop")}


def build(game: Path, map_id: str, wanted: list[int] | None) -> tuple[bytes, dict]:
    from ..gameparam import scan_gameparam
    src = Sources.open(game)
    scripts = D.load_talk_scripts(src, map_id)
    if not map_id.endswith("_00"):  # another state of a map: its characters keep the first one's scripts
        scripts = D.load_talk_scripts(src, map_id[:-2] + "00") | scripts
    if wanted is None:
        from soulstruct.darksouls1r.maps import MSB
        placed = N.character_placements(MSB.from_path(src.path(map_file(map_id))))
        wanted = sorted(people(src, map_id, placed))
    tables, _ = scan_gameparam(src.root)
    text, _ = fmg_tables(src)
    w = Writer()
    for ident in sorted(set(wanted)):
        w.script(scripts[ident])
    ops = {n: OPS.index(n) for n in OPS}
    called = [(op, w.arguments[first:first + n]) for op, n, first in w.commands]
    def spoken_text(raw: str) -> str:
        """The game puts an item's name where a line names one by its id."""
        return re.sub(r"<\?gdsparam@(\d+)\?>", lambda m: text["Item_name"].get(int(m[1])) or f"Item {m[1]}", raw)

    lines = {}
    for start in {a[0] for op, a in called if op == ops["TalkToPlayer"]}:
        for r in D.conversation_rows(tables["TalkParam"].rows, start):
            spoken = text["Conversation"].get(r.msg_id)
            if not spoken:
                w.gaps[f"line {r.row} without text"] += 1
            lines[r.row] = (r.row, r.voice_id, w.string(spoken_text(spoken or "")))
    texts = {}
    for op, a in called:
        ids = [a[1]] if op == ops["AddTalkListData"] else [a[1]] if op == ops["OpenGenericDialog"] else \
            [a[0]] if op == ops["DisplayOneLineHelp"] and a[0] > 0 else []
        for i in ids:
            if i not in texts:
                found = text["Event_text"].get(i)
                if not found:
                    w.gaps[f"text {i} missing"] += 1
                texts[i] = (i, w.string(spoken_text(found or "")))
    shop = shop_rows(tables, [(a[0], a[1]) for op, a in called if op == ops["OpenRegularShop"]])
    for name, rows, limit in (("states", w.states, 65536), ("commands", w.commands, 65536), ("arguments", w.arguments, 65536),
                              ("transitions", w.transitions, 65536)):
        if len(rows) >= limit:
            raise ValueError(f"{map_id}: {len(rows)} talk {name}")
    c = F.ContainerWriter(F.TALK_MAGIC, F.TALK_VERSION)
    packed = lambda layout, rows: b"".join(layout.pack(*r) for r in rows)
    c.add_section("TALK", packed(F.TALK_SCRIPT, w.scripts), len(w.scripts))
    c.add_section("STAT", packed(F.TALK_STATE, w.states), len(w.states))
    c.add_section("CMDS", packed(F.TALK_COMMAND, w.commands), len(w.commands))
    c.add_section("ARGS", struct.pack(f"<{len(w.arguments)}i", *w.arguments), len(w.arguments))
    c.add_section("TRNS", packed(F.TALK_TRANSITION, w.transitions), len(w.transitions))
    c.add_section("CODE", struct.pack(f"<{len(w.code)}H", *w.code), len(w.code))
    c.add_section("CNST", struct.pack(f"<{len(w.constants.rows)}i", *w.constants.rows), len(w.constants.rows))
    c.add_section("LINE", packed(F.TALK_LINE, [lines[k] for k in sorted(lines)]), len(lines))
    c.add_section("TEXT", packed(F.TALK_TEXT, [texts[k] for k in sorted(texts)]), len(texts))
    c.add_section("TXTD", bytes(w.text) or b"\0", len(w.text) or 1)
    c.add_section("SHOP", packed(F.TALK_SHOP, shop), len(shop))
    data = c.build()
    return data, dict(map=map_id, talks=[s[0] for s in w.scripts], states=len(w.states), lines=len(lines), texts=len(texts),
                      shop=len(shop), bytes=len(data), voices=sorted(v for _, v, _ in lines.values() if v > 0),
                      gaps=dict(sorted(w.gaps.items())))


def main(argv=None) -> int:
    ap = argparse.ArgumentParser(description="talk scripts of a map")
    ap.add_argument("--game-dir", type=Path, required=True)
    ap.add_argument("--map", required=True)
    ap.add_argument("--out", type=Path, required=True, help="maps/<map>")
    ap.add_argument("--talk", type=int, nargs="*", help="talk ids, default: all of the map's characters")
    a = ap.parse_args(argv)
    data, report = build(a.game_dir, a.map, a.talk)
    a.out.mkdir(parents=True, exist_ok=True)
    (a.out / "talk.dtk").write_bytes(data)
    print(json.dumps(report))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
