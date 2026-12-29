"""Event scripts (EMEVD, Dark Souls layout) read from their binary tables: instructions keep their raw argument bytes.

`gameplay.event_data` reads the same files as decompiled text for people and one-off tables. The runtime interpreter
needs the bytes: an instruction is (category, index) plus an argument block, and an event started with arguments
copies them over bytes of that block (`Parameter`). Offsets of the arguments used here were taken from soulstruct's
instruction definitions; `tests/converter/test_map_events.py` compares both on every script of the game.
"""
from __future__ import annotations

import struct
from dataclasses import dataclass
from pathlib import Path

RUN_EVENT = (2000, 0)
CONTINUE_ON_REST, RESTART_ON_REST, END_ON_REST = 0, 1, 2
FIRST_EVENTS = (0, 50)  # started by the game itself on every map load
_HEADER = struct.Struct("<4s4x19i")
_EVENT = struct.Struct("<7i")
_INSTRUCTION = struct.Struct("<6i")
_PARAMETER = struct.Struct("<5i")


@dataclass(frozen=True)
class Parameter:
    line: int      # instruction it changes
    write: int     # byte offset in that instruction's arguments
    read: int      # byte offset in the arguments the event was started with
    size: int


@dataclass(frozen=True)
class Instruction:
    category: int
    index: int
    args: bytes

    @property
    def kind(self) -> tuple[int, int]:
        return self.category, self.index

    def int(self, offset: int) -> int:
        return struct.unpack_from("<i", self.args, offset)[0]


@dataclass(frozen=True)
class Event:
    id: int
    rest: int
    instructions: tuple[Instruction, ...]
    parameters: tuple[Parameter, ...]

    def resolved(self, args: bytes) -> list[Instruction]:
        """The instructions of an instance started with `args`."""
        blocks = [bytearray(i.args) for i in self.instructions]
        for p in self.parameters:
            blocks[p.line][p.write:p.write + p.size] = args[p.read:p.read + p.size].ljust(p.size, b"\0")
        return [Instruction(i.category, i.index, bytes(b)) for i, b in zip(self.instructions, blocks)]


@dataclass(frozen=True)
class Instance:
    event: int
    slot: int
    args: bytes
    started_by: int


def parse(data: bytes) -> dict[int, Event]:
    magic, *h = _HEADER.unpack_from(data)
    if magic != b"EVD\0" or h[1] != len(data):
        raise ValueError("not a Dark Souls EMEVD")
    events_n, events_at, ins_n, ins_at, _, _, layers_n, _, params_n, params_at, _, _, args_n, args_at = h[2:16]
    if layers_n:
        raise ValueError("event layers are not used by this game")
    if events_at + events_n * _EVENT.size > len(data) or ins_at + ins_n * _INSTRUCTION.size > len(data) or \
            params_at + params_n * _PARAMETER.size > len(data) or args_at + args_n > len(data):
        raise ValueError("EMEVD table outside the file")
    out: dict[int, Event] = {}
    for k in range(events_n):
        eid, count, at, pcount, pat, rest, _ = _EVENT.unpack_from(data, events_at + k * _EVENT.size)
        instructions = []
        for i in range(count):
            category, index, size, args, _, _ = _INSTRUCTION.unpack_from(data, ins_at + at + i * _INSTRUCTION.size)
            block = data[args_at + args:args_at + args + size] if size else b""
            if len(block) != size:
                raise ValueError(f"event {eid} line {i}: arguments outside the file")
            instructions.append(Instruction(category, index, block))
        parameters = tuple(Parameter(*_PARAMETER.unpack_from(data, params_at + pat + i * _PARAMETER.size)[:4])
                           for i in range(pcount))
        for p in parameters:
            if p.line >= count or p.write + p.size > len(instructions[p.line].args):
                raise ValueError(f"event {eid}: parameter outside its instruction")
        if eid in out:
            raise ValueError(f"event {eid} defined twice")
        out[eid] = Event(eid, rest, tuple(instructions), parameters)
    return out


def load(path: Path) -> dict[int, Event]:
    from soulstruct.dcx import decompress
    data = decompress(Path(path).read_bytes())
    return parse(bytes(data[0] if isinstance(data, tuple) else data))


def script_path(game: Path, map_id: str) -> Path:
    """Block variants (m12_00_00_01) share the script of their block."""
    return Path(game) / "event" / f"{map_id[:6]}_00_00.emevd.dcx"


def instances(events: dict[int, Event]) -> list[Instance]:
    """Every event the game can start on this map, with its arguments: the closure of RunEvent from events 0 and 50."""
    found, seen, queue = [], set(), [Instance(e, 0 if e != 50 else -1, b"", 0) for e in FIRST_EVENTS if e in events]
    while queue:
        inst = queue.pop(0)
        if (inst.event, inst.slot, inst.args) in seen:
            continue
        seen.add((inst.event, inst.slot, inst.args))
        found.append(inst)
        for i in events[inst.event].resolved(inst.args):
            if i.kind == RUN_EVENT and i.int(4) in events:
                queue.append(Instance(i.int(4), i.int(0), i.args[8:], inst.event))
    return found


def removed_effects(events: dict[int, Event]) -> set[int]:
    """Placed effects the constructor of a new single-player game deletes at once (the walls of multiplayer sessions)."""
    out, line, code = set(), 0, events[0].instructions
    while line < len(code):
        i = code[line]
        line += 1
        if i.kind == (1000, 3):                             # skip lines
            line += i.args[0]
        elif i.kind == (1003, 1) and i.args[1] == 0:        # skip if a flag is off: nothing has happened yet
            line += i.args[0]
        elif i.kind == (1003, 5) and i.args[1] != 1:        # skip if this is (0) a host, (3) alone; 1 is a guest
            line += i.args[0] if i.args[1] in (0, 3) else 0
        elif i.kind == (2006, 1):
            out.add(i.int(0))
    return out


# Entity ids named by an instruction: (category, index) -> ((byte offset, what), ...). "any" may be a character, an
# object or a region; an anchor's type is another argument, so it is "any" too.
ENTITIES: dict[tuple[int, int], tuple[tuple[int, str], ...]] = {
    (3, 2): ((4, "any"), (8, "region")), (3, 3): ((4, "any"), (8, "any")), (3, 5): ((8, "any"),),
    (3, 7): ((4, "region"),), (3, 14): ((4, "region"),), (2003, 34): ((4, "region"),), (3, 18): ((8, "any"), (36, "object")), (3, 19): ((8, "any"), (36, "object")),
    (4, 0): ((4, "character"),), (4, 1): ((4, "any"), (8, "any")), (4, 2): ((4, "character"),),
    (4, 3): ((4, "character"),), (4, 4): ((4, "character"), (8, "character")), (4, 5): ((4, "character"),),
    (4, 6): ((4, "character"),), (4, 7): ((4, "character"),), (4, 8): ((4, "character"),),
    (4, 9): ((4, "character"),), (4, 14): ((4, "character"),), (5, 0): ((4, "object"),),
    (5, 1): ((4, "object"), (8, "any")), (11, 2): ((4, "collision"),), (1005, 1): ((4, "object"),),
    (1005, 2): ((4, "object"),), (2002, 4): ((8, "region"),), (2003, 1): ((0, "any"),), (2003, 3): ((0, "spawner"),),
    (2003, 5): ((0, "any"), (4, "any")), (2003, 11): ((4, "character"),), (2003, 13): ((0, "navmesh"),),
    (2003, 18): ((0, "any"),), (2003, 25): ((4, "character"), (8, "region")), (2003, 44): ((0, "any"),),
    (2003, 35): ((0, "region"), (4, "region")), (2003, 46): ((0, "any"),), (2003, 48): ((0, "any"),), (2003, 49): ((0, "character"),),
    (2004, 3): ((0, "character"), (8, "any")), (2004, 13): ((0, "character"), (4, "region")),
    (2004, 14): ((0, "character"), (4, "any")), (2004, 18): ((0, "character"), (4, "region")),
    (2004, 33): ((0, "character"), (4, "character")), (2004, 39): ((0, "any"),),
    (2004, 40): ((0, "character"), (8, "any"), (16, "character")), (2004, 41): ((0, "character"), (8, "any")),
    (2004, 42): ((0, "character"), (8, "any"), (16, "character")), (2005, 9): ((4, "object"),),
    (2005, 11): ((0, "object"), (4, "character")), (2006, 1): ((0, "vfx"),), (2006, 2): ((0, "vfx"),),
    (2006, 3): ((4, "any"),), (2007, 1): ((8, "any"),), (2009, 0): ((8, "object"),), (2009, 3): ((4, "object"),),
    (2010, 2): ((0, "any"),), (2010, 3): ((0, "sound"),), (2011, 1): ((0, "collision"),), (2012, 1): ((0, "piece"),),
}
ENTITIES.update({(2004, i): ((0, "character"),) for i in range(1, 53) if (2004, i) not in ENTITIES and
                 i not in (38, 46, 47, 50, 51, 52)})
ENTITIES.update({(2005, i): ((0, "object"),) for i in range(1, 15) if (2005, i) not in ENTITIES and i != 12})
ENTITIES.update({(2006, i): ((0, "object"),) for i in (4, 5)})

# Clips a script plays: (category, index) -> (entity offset, clip offsets)
CLIPS = {(2003, 1): (0, (4,)), (2003, 18): (0, (4,)), (2003, 44): (0, (4,)), (2003, 46): (0, (4,)),
         (2004, 9): (0, (4, 8, 12, 16, 20)), (2005, 7): (0, (4,))}
# Dummy points a script names: (category, index) -> (entity offset, dummy offset, struct code)
DUMMIES = {(3, 5): (8, 16, "h"), (3, 18): (8, 16, "h"), (3, 19): (8, 16, "h"), (2003, 5): (4, 8, "i"),
           (2004, 3): (8, 12, "i"), (2004, 40): (8, 12, "i"), (2004, 41): (8, 12, "i"), (2004, 42): (8, 12, "i"),
           (2005, 9): (4, 8, "i"), (2006, 3): (4, 8, "i"), (2006, 4): (0, 4, "i")}   # 2006[04]: KB 271
LINE_DUMMIES = (201, 202)  # ends of the line an action button tests (native 0x7D3F40 asks for 201; 202 is the other end
                           # on every object such a button names)
