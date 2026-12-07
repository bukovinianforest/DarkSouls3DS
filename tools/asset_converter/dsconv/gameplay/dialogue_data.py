"""Talk scripts (ESD) and conversation rows (TalkParam) as facts.

soulstruct reads a map's talkesdbnd and writes each talk ESD as ESP, Python syntax: a class per state
with `enter`, `test` and `exit`; `test` is a list of `if <condition>: return State_N`. The ESP is
parsed with `ast` like the EVS (`event_data`).

DSR binders store entry paths with backslashes, which `TalkESDBND` does not match on Linux (it logs
"Ignoring unknown entry" and loads nothing), so the binder is opened generically and each entry is
read as `TalkESD` here.

Conversation rows: `TalkToPlayer(talk_param_id=N)` names a TalkParam row; the row gives the FMG
Conversation text id (`msgId`) and the voice id. The rows that follow a start row form one
conversation (`conversation_rows`, an INFERRED rule: consecutive ids until the first missing one).
"""
from __future__ import annotations

import ast
import re
from dataclasses import dataclass, field

from .sources import Sources, binder_entry_name

_STATE = re.compile(r"State_(\d+)$")


@dataclass
class Command:
    name: str
    args: dict

    def to_dict(self) -> dict:
        return {"name": self.name, "args": self.args}


@dataclass
class Transition:
    condition: str                   # ESP source text; "else" for the final else branch
    target: int
    flags: list[tuple[int, int]]     # (flag, value) pairs the condition compares with GetFlagState
    functions: list[str]             # other functions the condition calls


@dataclass
class State:
    state_id: int
    enter: list[Command]
    exit: list[Command]
    transitions: list[Transition]


@dataclass
class TalkScript:
    talk_id: int
    file: str
    entry: str
    states: dict[int, State]
    esp: str                         # kept local

    def commands(self, name: str) -> list[tuple[int, Command]]:
        return [(s.state_id, c) for s in self.states.values() for c in s.enter + s.exit if c.name == name]


def _value(node: ast.AST):
    if isinstance(node, ast.Constant):
        return node.value
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.USub) and isinstance(node.operand, ast.Constant):
        return -node.operand.value
    return ast.unparse(node)


def _commands(fn: ast.FunctionDef | None) -> list[Command]:
    out = []
    for s in fn.body if fn else []:
        if isinstance(s, ast.Expr) and isinstance(s.value, ast.Call) and isinstance(s.value.func, ast.Name):
            c = s.value
            args = {f"_{i}": _value(a) for i, a in enumerate(c.args)}
            args.update({k.arg: _value(k.value) for k in c.keywords})
            out.append(Command(c.func.id, args))
    return out


def _condition_facts(node: ast.AST) -> tuple[list[tuple[int, int]], list[str]]:
    flags, funcs = [], set()
    for n in ast.walk(node):
        if isinstance(n, ast.Compare) and isinstance(n.left, ast.Call) and isinstance(n.left.func, ast.Name) \
                and n.left.func.id == "GetFlagState" and n.left.args and len(n.comparators) == 1:
            flags.append((int(_value(n.left.args[0])), int(_value(n.comparators[0]))))
        if isinstance(n, ast.Call) and isinstance(n.func, ast.Name) and n.func.id != "GetFlagState":
            funcs.add(n.func.id)
    return flags, sorted(funcs)


def _target(stmts: list[ast.stmt]) -> int | None:
    for s in stmts:
        if isinstance(s, ast.Return) and isinstance(s.value, ast.Name):
            m = _STATE.match(s.value.id)
            if m:
                return int(m.group(1))
    return None


def _transitions(fn: ast.FunctionDef | None) -> list[Transition]:
    out: list[Transition] = []

    def walk(stmts):
        for s in stmts:
            if isinstance(s, ast.If):
                t = _target(s.body)
                if t is not None:
                    flags, funcs = _condition_facts(s.test)
                    out.append(Transition(ast.unparse(s.test), t, flags, funcs))
                if s.orelse:
                    t = _target(s.orelse)
                    if t is not None and not isinstance(s.orelse[0], ast.If):
                        out.append(Transition("else", t, [], []))
                    else:
                        walk(s.orelse)
            elif isinstance(s, ast.Return):
                t = _target([s])
                if t is not None:
                    out.append(Transition("always", t, [], []))
    walk(fn.body if fn else [])
    return out


def parse_esp(text: str, talk_id: int, file: str, entry: str) -> TalkScript:
    states: dict[int, State] = {}
    for node in ast.parse(text).body:
        if not isinstance(node, ast.ClassDef):
            continue
        m = _STATE.match(node.name)
        if not m:
            continue
        fns = {f.name: f for f in node.body if isinstance(f, ast.FunctionDef)}
        sid = int(m.group(1))
        states[sid] = State(sid, _commands(fns.get("enter")), _commands(fns.get("exit")),
                            _transitions(fns.get("test")))
    for s in states.values():
        for t in s.transitions:
            if t.target not in states:
                raise ValueError(f"t{talk_id}: state {s.state_id} goes to missing state {t.target}")
    return TalkScript(talk_id, file, entry, states, text)


def load_talk_scripts(src: Sources, map_id: str) -> dict[int, TalkScript]:
    from soulstruct.containers import Binder
    from soulstruct.darksouls1r.ezstate.esd import TalkESD
    rel = f"script/talk/{map_id}.talkesdbnd.dcx"
    out = {}
    for e in Binder.from_path(src.path(rel)).entries:
        entry = binder_entry_name(e)
        m = re.match(r"t(\d+)\.esd$", entry)
        if not m:
            continue
        esd = e.to_binary_file(TalkESD)
        if len(esd.state_machines) != 1:
            raise ValueError(f"{entry}: {len(esd.state_machines)} state machines (one expected for talk)")
        out[int(m.group(1))] = parse_esp(esd.to_esp(), int(m.group(1)), rel, entry)
    return out


@dataclass
class ConversationRow:
    row: int
    msg_id: int
    voice_id: int


def conversation_rows(talk_param: dict[int, dict], start: int) -> list[ConversationRow]:
    """TalkParam rows from `start` while consecutive ids exist (INFERRED grouping rule)."""
    rows, rid = [], start
    while rid in talk_param:
        r = talk_param[rid]
        rows.append(ConversationRow(rid, int(r["msgId"]), int(r["voiceId"])))
        rid += 1
    return rows


@dataclass
class Graph:
    """Reachability over a talk script's transitions (ignores conditions)."""
    edges: dict[int, set[int]] = field(default_factory=dict)

    @classmethod
    def of(cls, script: TalkScript) -> "Graph":
        return cls({s.state_id: {t.target for t in s.transitions} for s in script.states.values()})

    def reachable(self, start: int = 0) -> set[int]:
        seen, todo = set(), [start]
        while todo:
            s = todo.pop()
            if s in seen:
                continue
            seen.add(s)
            todo += sorted(self.edges.get(s, ()))
        return seen
