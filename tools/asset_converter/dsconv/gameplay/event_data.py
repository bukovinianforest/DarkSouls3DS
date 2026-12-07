"""EMEVD event scripts as facts.

soulstruct decompiles an EMEVD into EVS, which is Python syntax: one decorated function per event,
`@ContinueOnRest(11810001) def Event_11810001(_, character: Character | int): ...`, instructions as
calls, conditions as `AND_1.Add(...)` / `MAIN.Await(...)` / `if ...:`. The EVS is parsed here with
`ast`, so nothing is re-implemented from the binary format. Positional arguments are named from
soulstruct's own instruction stubs (`darksouls1r/events/instructions.pyi`), keyword arguments are
already named by the decompiler.

What a parsed script gives:
- `Event`: id, rest behaviour, parameters, and every call in order with its arguments, whether it is
  part of a condition, and the enclosing `if` guards (as EVS source text);
- `Instance`: an event started from another event (`Event_11810100(3, obj_act_id=11810103, ...)`),
  with its slot and arguments; `resolved()` gives the event's calls with those arguments filled in.

Line numbers refer to the EVS text, which depends on the soulstruct version (recorded with the data).
"""
from __future__ import annotations

import ast
import re
from dataclasses import dataclass, field
from functools import lru_cache
from pathlib import Path

# EVS helpers that are not single instructions (the compiler expands them); their EVS signatures.
_EVS_HELPERS = {
    "AwardItemLot": [("item_lot", "int"), ("host_only", "bool")],
    "PlayCutscene": [("cutscene_id", "int"), ("cutscene_flags", "CutsceneFlags | int"), ("player_id", "int"),
                     ("move_to_region", "Region | int"), ("game_map", "Map")],
    "Move": [("character", "Character | int"), ("destination", "Region | int")],
    "DisableObjectActivation": [("obj", "Object | int"), ("obj_act_id", "int"), ("relative_index", "int")],
    "EnableObjectActivation": [("obj", "Object | int"), ("obj_act_id", "int"), ("relative_index", "int")],
}
_EVENT_NAME = re.compile(r"Event_(\d+)$")


@lru_cache(maxsize=1)
def instruction_signatures() -> dict[str, list[tuple[str, str]]]:
    """{instruction or test name: [(parameter, annotation)]} from soulstruct's DSR stubs."""
    import soulstruct.darksouls1r.events as ev
    stub = Path(ev.__file__).with_name("instructions.pyi")
    sigs: dict[str, list[tuple[str, str]]] = {}
    for node in ast.parse(stub.read_text(encoding="utf-8")).body:
        if isinstance(node, ast.FunctionDef):
            sigs[node.name] = [(a.arg, ast.unparse(a.annotation) if a.annotation else "") for a in node.args.args]
    sigs.update(_EVS_HELPERS)
    return sigs


@dataclass
class Call:
    name: str
    args: dict                       # parameter -> literal value (int / float / bool / str for names)
    types: dict                      # parameter -> annotation from the stub ("" when unknown)
    line: int
    in_condition: bool               # inside AND_n.Add / OR_n.Add / MAIN.Await / an if test
    guards: tuple = ()               # enclosing if tests (EVS text); "not (...)" for else / after return
    params: dict = field(default_factory=dict)  # parameter -> event parameter name it is bound to

    def to_dict(self) -> dict:
        d = {"name": self.name, "args": self.args, "line": self.line}
        if self.in_condition:
            d["condition"] = True
        if self.guards:
            d["guards"] = list(self.guards)
        if self.params:
            d["bound_to_event_args"] = self.params
        return d


@dataclass
class Event:
    event_id: int
    function: str                    # Event_11810001, Constructor, Preconstructor
    rest: str                        # ContinueOnRest / RestartOnRest / EndOnRest
    params: list[tuple[str, str]]
    calls: list[Call]
    line: int


@dataclass
class Instance:
    event_id: int
    slot: int
    args: dict
    caller: int
    guards: tuple
    line: int


@dataclass
class EventScript:
    name: str                        # m18_01_00_00 / common
    file: str                        # path relative to the game root
    events: dict[int, Event]
    instances: list[Instance]
    evs: str                         # decompiled text (kept local, never committed)

    def event(self, event_id: int) -> Event:
        if event_id not in self.events:
            raise KeyError(f"{self.name}: no event {event_id}")
        return self.events[event_id]

    def instances_of(self, event_id: int) -> list[Instance]:
        return [i for i in self.instances if i.event_id == event_id]

    def instance(self, event_id: int, slot: int) -> Instance:
        for i in self.instances:
            if i.event_id == event_id and i.slot == slot:
                return i
        raise KeyError(f"{self.name}: event {event_id} slot {slot} is never started")

    def resolved(self, inst: Instance) -> list[Call]:
        """The event's calls with the instance's arguments in place of its parameters."""
        out = []
        ev = self.event(inst.event_id)
        own = {p for p, _ in ev.params}
        for c in ev.calls:
            args = dict(c.args)
            for k, pname in c.params.items():
                if pname in inst.args:
                    args[k] = inst.args[pname]
            for k, v in args.items():         # tuples of parameters, e.g. DisableFlagRange((first, last))
                if isinstance(v, list) and any(isinstance(x, str) and x in own for x in v):
                    args[k] = [inst.args.get(x, x) if isinstance(x, str) and x in own else x for x in v]
            out.append(Call(c.name, args, c.types, c.line, c.in_condition, c.guards, {}))
        return out


def slot_flag(event_id: int, slot: int) -> int:
    """Flag a `ThisEventSlotFlag*` test reads: the event id plus the slot (DERIVED rule; the slot flags
    of event 11810100 coincide with the ObjAct flags its slots are given, 11810100..11810106)."""
    return event_id + slot


def find(calls: list[Call], name: str, condition: bool | None = None, /, **match) -> list[Call]:
    return [c for c in calls if c.name == name and (condition is None or c.in_condition == condition)
            and all(c.args.get(k) == v for k, v in match.items())]


def _value(node: ast.AST):
    if isinstance(node, ast.Constant):
        return node.value
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.USub) and isinstance(node.operand, ast.Constant):
        return -node.operand.value
    if isinstance(node, ast.Name):
        return node.id
    if isinstance(node, (ast.Tuple, ast.List)):
        return [_value(e) for e in node.elts]
    return ast.unparse(node)


class _Walker:
    def __init__(self, sigs: dict, event_params: dict[str, list[tuple[str, str]]]):
        self.sigs = sigs
        self.event_params = event_params
        self.calls: list[Call] = []
        self.own_params: set[str] = set()

    def call(self, node: ast.Call, cond: bool, guards: tuple, compare=None):
        f = node.func
        if isinstance(f, ast.Attribute) and f.attr in ("Add", "Await"):
            for a in node.args:
                self.expr(a, True, guards)
            return
        if not isinstance(f, ast.Name):
            return
        name = f.id
        m = _EVENT_NAME.match(name)
        sig = self.event_params.get(name) if m else self.sigs.get(name, [])
        if m:
            sig = [("slot", "int")] + list(sig or [])
        args, types, params = {}, {}, {}
        for i, a in enumerate(node.args):
            pname, ann = sig[i] if sig and i < len(sig) else (f"_{i}", "")
            args[pname], types[pname] = _value(a), ann
            if isinstance(a, ast.Name) and a.id in self.own_params:
                params[pname] = a.id
        ann_of = dict(sig or [])
        for kw in node.keywords:
            args[kw.arg], types[kw.arg] = _value(kw.value), ann_of.get(kw.arg, "")
            if isinstance(kw.value, ast.Name) and kw.value.id in self.own_params:
                params[kw.arg] = kw.value.id
        if compare is not None:
            args["compare"], args["value"] = compare
        self.calls.append(Call(name, args, types, node.lineno, cond, guards, params))
        for a in list(node.args) + [k.value for k in node.keywords]:
            if isinstance(a, ast.Call):
                self.call(a, cond, guards)

    def expr(self, node: ast.AST, cond: bool, guards: tuple):
        if isinstance(node, ast.Call):
            self.call(node, cond, guards)
        elif isinstance(node, ast.Compare) and isinstance(node.left, ast.Call) and len(node.ops) == 1:
            op = {ast.LtE: "<=", ast.Lt: "<", ast.GtE: ">=", ast.Gt: ">", ast.Eq: "==", ast.NotEq: "!="}
            self.call(node.left, cond, guards, (op.get(type(node.ops[0]), "?"), _value(node.comparators[0])))
        else:
            for child in ast.iter_child_nodes(node):
                self.expr(child, cond, guards)

    def body(self, stmts: list[ast.stmt], guards: tuple):
        for s in stmts:
            if isinstance(s, ast.Expr):
                self.expr(s.value, False, guards)
            elif isinstance(s, ast.If):
                test = ast.unparse(s.test)
                self.expr(s.test, True, guards)
                self.body(s.body, guards + (test,))
                if s.orelse:
                    self.body(s.orelse, guards + (f"not ({test})",))
                elif s.body and isinstance(s.body[-1], ast.Return):
                    guards = guards + (f"not ({test})",)
            elif isinstance(s, ast.Return):
                value = _value(s.value) if s.value is not None else None
                self.calls.append(Call("<return>", {"value": value}, {}, s.lineno, False, guards, {}))


def parse_evs(text: str, name: str, file: str) -> EventScript:
    tree = ast.parse(text)
    defs = [n for n in tree.body if isinstance(n, ast.FunctionDef)]
    event_params: dict[str, list[tuple[str, str]]] = {}
    for d in defs:
        event_params[d.name] = [(a.arg, ast.unparse(a.annotation) if a.annotation else "") for a in d.args.args[1:]]
    sigs = instruction_signatures()
    events: dict[int, Event] = {}
    instances: list[Instance] = []
    for d in defs:
        deco = d.decorator_list[0] if d.decorator_list else None
        if not (isinstance(deco, ast.Call) and isinstance(deco.func, ast.Name) and deco.args):
            raise ValueError(f"{name}: {d.name} has no rest decorator")
        event_id = int(_value(deco.args[0]))
        if event_id in events:
            raise ValueError(f"{name}: event {event_id} defined twice")
        w = _Walker(sigs, event_params)
        w.own_params = {p for p, _ in event_params[d.name]}
        w.body(d.body, ())
        events[event_id] = Event(event_id, d.name, deco.func.id, event_params[d.name], w.calls, d.lineno)
        for c in w.calls:
            m = _EVENT_NAME.match(c.name)
            if m:
                args = {k: v for k, v in c.args.items() if k != "slot"}
                instances.append(Instance(int(m.group(1)), int(c.args.get("slot", 0)), args, event_id, c.guards, c.line))
    for inst in instances:
        if inst.event_id not in events:
            raise ValueError(f"{name}: event {inst.event_id} is started but not defined")
    return EventScript(name, file, events, instances, text)


def decompile(path: Path) -> str:
    from soulstruct.darksouls1r.events import EMEVD
    return EMEVD.from_path(path).to_evs()


def load_script(src, rel: str, name: str) -> EventScript:
    return parse_evs(decompile(src.path(rel)), name, rel)


# Calls that write flags and the flags they write: (name, parameter(s), state written)
_FLAG_WRITERS = {"EnableFlag": ("flag", 1), "DisableFlag": ("flag", 0), "SetFlagState": ("flag", None),
                 "EnableFlagRange": ("flag_range", 1), "DisableFlagRange": ("flag_range", 0)}
_FLAG_READERS = {"FlagEnabled": 1, "FlagDisabled": 0}


def flag_writes(calls: list[Call]) -> list[tuple[int, int | None, Call]]:
    out = []
    for c in calls:
        spec = _FLAG_WRITERS.get(c.name)
        if not spec or c.in_condition:
            continue
        key, state = spec
        if state is None:
            state = c.args.get("state")
            state = 1 if state in (1, "FlagSetting.On", "On") else 0 if state in (0, "FlagSetting.Off", "Off") else None
        v = c.args.get(key, c.args.get("_0"))
        if isinstance(v, list) and len(v) == 2 and all(isinstance(x, int) for x in v):
            out += [(f, state, c) for f in range(v[0], v[1] + 1)]
        elif isinstance(v, int):
            out.append((v, state, c))
    return out


def flag_reads(calls: list[Call]) -> list[tuple[int, int, Call]]:
    out = []
    for c in calls:
        if c.name in _FLAG_READERS and isinstance(c.args.get("flag"), int):
            out.append((c.args["flag"], _FLAG_READERS[c.name], c))
    return out


def event_summary(script: EventScript, event_id: int) -> dict:
    """Local, JSON-ready view of one event (for the generated dump, not for committed data)."""
    e = script.event(event_id)
    return {"event_id": e.event_id, "rest": e.rest, "params": [p for p, _ in e.params],
            "calls": [c.to_dict() for c in e.calls],
            "instances": [{"slot": i.slot, "args": i.args, "caller": i.caller, "guards": list(i.guards)}
                          for i in script.instances_of(event_id)]}
