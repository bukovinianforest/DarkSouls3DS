"""Progression graph validator.

Works on the `progression.json` dictionary alone (no game files), so it runs in tests and on data Luna
edits by hand. The graph semantics are the ones `asylum_progression.SEMANTICS` states (the player's
area, forced triggers, death and bonfire rest).

Checks:
- duplicate ids (nodes, areas, edges);
- missing references: unknown areas, lots or nodes; flags a condition needs on that nothing sets;
  items a condition needs that no lot gives;
- contradictory conditions: a flag required on and off, a `requires_any` group that can never hold,
  a node that sets and clears the same flag, a node that requires its own once-flag;
- one-time rewards configured as repeatable: a repeatable node whose lots have rows without an item flag;
- unreachable nodes (errors for `required` nodes and the goal, warnings otherwise);
- dead ends: reachable states from which the goal can no longer be reached;
- conflicting object states: two nodes, both available in a reachable state, each still available after
  the other fired, that leave the same aspect of the same object in different states.

The stats also give a shortest route that never dies or rests: routes that need a reload depend on how
object states (doors, gates) survive it, which the files do not encode.

The search is explicit over (flags, items, fired nodes, area, respawn area). Nodes whose effects no
condition reads ("independent", e.g. traps) are left out of the search and checked for reachability
against the states it found.
"""
from __future__ import annotations

from collections import Counter, deque

MAX_STATES = 400_000


def _item_key(it) -> str:
    return f"{it[0]}:{it[1]}"


def _cond_ok(req: dict, flags, items) -> bool:
    return (all(f in flags for f in req.get("flags_on", ())) and not any(f in flags for f in req.get("flags_off", ()))
            and all(_item_key(i) in items for i in req.get("items", ())))


def _any_ok(groups: list, flags, items) -> bool:
    return not groups or any(_cond_ok(g, flags, items) for g in groups)


class Graph:
    """State: (flags, items, fired, area, respawn)."""

    def __init__(self, prog: dict, skip=frozenset(), reloads: bool = True):
        self.reloads = reloads          # False: no death and no bonfire rest (routes that never reload)
        self.nodes = {}
        for n in prog["nodes"]:
            self.nodes.setdefault(n["id"], n)
        self.lots = prog.get("lots", {})
        self.start = prog["start_area"]
        self.goal = prog["goal"]
        self.adj: dict[str, list] = {}
        for e in prog["edges"]:
            self.adj.setdefault(e["from"], []).append(e)
            if e.get("two_way"):
                self.adj.setdefault(e["to"], []).append({**e, "from": e["to"], "to": e["from"]})
        self.loads = [n for n in self.nodes.values() if n.get("kind") == "map_load"]
        self.forced = [n for n in self.nodes.values() if n.get("forced") and n["id"] not in skip]
        self.choices = [n for n in self.nodes.values()
                        if not n.get("forced") and n.get("kind") != "map_load" and n["id"] not in skip
                        and (reloads or n.get("kind") != "rest")]

    @staticmethod
    def where(n: dict):
        return n.get("areas") or ([n["area"]] if n.get("area") else None)

    def enabled(self, n: dict, s, anywhere: bool = False) -> bool:
        flags, items, fired, area, _ = s
        if not n.get("repeatable") and (n["id"] in fired or (n.get("once_flag") and n["once_flag"] in flags)):
            return False
        w = self.where(n)
        if w and not anywhere and area not in w:
            return False
        return _cond_ok(n.get("requires", {}), flags, items) and _any_ok(n.get("requires_any", []), flags, items)

    def apply(self, n: dict, s):
        flags, items, fired, area, respawn = s
        flags = (set(flags) | set(n.get("sets", ()))) - set(n.get("clears", ()))
        items = set(items)
        for lot in n.get("reward_lots", ()):
            for row in self.lots.get(str(lot), {}).get("chain", ()):
                if row.get("flag") and row["flag"] in flags:
                    continue
                items |= {_item_key(i) for i in row.get("items", ())}
                if row.get("flag"):
                    flags.add(row["flag"])
        if not n.get("repeatable"):
            fired = fired | {n["id"]}
        return frozenset(flags), frozenset(items), fired, area, n.get("respawn_at") or respawn

    def reload(self, s, area):
        flags, items, fired, _, respawn = s
        s = (flags, items, fired, area, respawn)
        for n in self.loads:
            if self.enabled(n, s, anywhere=True):
                s = self.apply(n, s)
        return s

    def settle(self, s):
        """Fire forced nodes until none is available; returns (state, ids fired)."""
        done = []
        for _ in range(64):
            for n in self.forced:
                if self.enabled(n, s):
                    s = self.apply(n, s)
                    done.append(n["id"])
                    break
            else:
                return s, done
        raise RuntimeError("forced nodes keep firing (cycle)")

    def fire(self, n: dict, s):
        t = self.apply(n, s)
        if n.get("kind") == "rest":
            t = self.reload(t, t[3])
        return self.settle(t)

    def successors(self, s):
        """(labels, next state); labels are the choice followed by the forced nodes it set off."""
        flags, items, fired, area, respawn = s
        for e in self.adj.get(area, ()):
            if _cond_ok(e.get("requires", {}), flags, items) and _any_ok(e.get("requires_any", []), flags, items):
                t, forced = self.settle((flags, items, fired, e["to"], respawn))
                yield ["move:" + e["to"]] + forced, t
        for n in self.choices:
            if self.enabled(n, s):
                t, forced = self.fire(n, s)
                yield [n["id"]] + forced, t
        if self.reloads and self.goal not in fired:
            t, forced = self.settle(self.reload(s, respawn))
            yield ["death"] + forced, t

    def objects_after(self, n: dict, s) -> dict:
        flags, items = s[0], s[1]
        return {(o["entity"], o["aspect"]): o["value"] for o in n.get("objects", ())
                if not o.get("when") or _cond_ok(o["when"], flags, items)}


def _static_checks(prog: dict, err, warn):
    for kind in ("nodes", "areas", "edges"):
        for k, c in Counter(x["id"] for x in prog.get(kind, [])).items():
            if c > 1:
                err("duplicate_id", f"{kind[:-1]} id {k!r} appears {c} times", id=k)
    areas = {a["id"] for a in prog.get("areas", [])}
    nodes = {n["id"] for n in prog.get("nodes", [])}
    lots = prog.get("lots", {})
    if prog.get("start_area") not in areas:
        err("dangling_reference", f"start area {prog.get('start_area')!r} is not an area")
    if prog.get("goal") not in nodes:
        err("dangling_reference", f"goal {prog.get('goal')!r} is not a node")
    for e in prog.get("edges", []):
        for end in (e["from"], e["to"]):
            if end not in areas:
                err("dangling_reference", f"edge {e['id']} names unknown area {end!r}", id=e["id"])
    produced_flags = set(prog.get("initial", {}).get("flags_on", []))
    produced_items = {_item_key(i) for i in prog.get("initial", {}).get("items", [])}
    for n in prog.get("nodes", []):
        produced_flags |= set(n.get("sets", ()))
        for lot in n.get("reward_lots", ()):
            if str(lot) not in lots:
                err("dangling_reference", f"node {n['id']} awards lot {lot}, which is not in `lots`", id=n["id"])
                continue
            for row in lots[str(lot)]["chain"]:
                produced_items |= {_item_key(i) for i in row.get("items", ())}
                if row.get("flag"):
                    produced_flags.add(row["flag"])

    def cond_refs(owner, req, where):
        for f in req.get("flags_on", ()):
            if f not in produced_flags:
                err("missing_reference", f"{owner} needs flag {f} on ({where}), but nothing sets it", id=owner, flag=f)
        for i in req.get("items", ()):
            if _item_key(i) not in produced_items:
                err("missing_reference", f"{owner} needs item {_item_key(i)} ({where}), but no lot gives it", id=owner)
        both = set(req.get("flags_on", ())) & set(req.get("flags_off", ()))
        if both:
            err("contradictory_condition", f"{owner} requires {sorted(both)} both on and off ({where})", id=owner)

    def groups(owner, req, any_groups):
        ok = []
        for g in any_groups:
            cond_refs(owner, {k: v for k, v in g.items() if k != "flags_on"}, "requires_any")
            on, off = set(g.get("flags_on", ())), set(g.get("flags_off", ()))
            ok.append(not ((on & off) or (on & set(req.get("flags_off", ()))) or (off & set(req.get("flags_on", ())))
                           or not (on <= produced_flags)))
        if any_groups and not any(ok):
            err("contradictory_condition", f"{owner}: no requires_any group can hold", id=owner)
        elif not all(ok):
            warn("contradictory_condition", f"{owner}: some requires_any groups can never hold", id=owner)

    for n in prog.get("nodes", []):
        nid, req = n["id"], n.get("requires", {})
        for a in (n.get("areas") or ([n["area"]] if n.get("area") else [])) + ([n["respawn_at"]] if n.get("respawn_at") else []):
            if a not in areas:
                err("dangling_reference", f"node {nid} names unknown area {a!r}", id=nid)
        for dep in req.get("nodes", ()):
            if dep not in nodes:
                err("dangling_reference", f"node {nid} depends on unknown node {dep!r}", id=nid)
        cond_refs(f"node {nid}", req, "requires")
        groups(f"node {nid}", req, n.get("requires_any", []))
        if set(n.get("sets", ())) & set(n.get("clears", ())):
            err("contradictory_effect", f"node {nid} sets and clears {sorted(set(n['sets']) & set(n['clears']))}", id=nid)
        if n.get("once_flag") and n["once_flag"] in req.get("flags_on", ()):
            err("contradictory_condition", f"node {nid} requires its own once_flag {n['once_flag']} on", id=nid)
        if n.get("repeatable"):
            for lot in n.get("reward_lots", ()):
                for row in lots.get(str(lot), {}).get("chain", ()):
                    if row.get("items") and not row.get("flag"):
                        err("repeatable_reward", f"repeatable node {nid} awards lot row {row['lot']} that has no item "
                                                 f"flag, so it can be collected without limit", id=nid, lot=row["lot"])
        elif n.get("reward_lots") and not n.get("once_flag"):
            unflagged = [row["lot"] for lot in n["reward_lots"] for row in lots.get(str(lot), {}).get("chain", ())
                         if row.get("items") and not row.get("flag")]
            if unflagged:
                warn("reward_without_flag", f"node {nid}: lot rows {unflagged} have no item flag and the node has no "
                                            f"once_flag; only the fired-node memory prevents a second award", id=nid)
    for e in prog.get("edges", []):
        cond_refs(f"edge {e['id']}", e.get("requires", {}), "requires")
        groups(f"edge {e['id']}", e.get("requires", {}), e.get("requires_any", []))


def _independent(prog: dict) -> set[str]:
    """Choice nodes whose effects no condition reads; they cannot change what else is reachable."""
    read_flags, read_items = set(), set()
    conds = [n.get("requires", {}) for n in prog["nodes"]] + [g for n in prog["nodes"] for g in n.get("requires_any", [])]
    conds += [e.get("requires", {}) for e in prog["edges"]] + [g for e in prog["edges"] for g in e.get("requires_any", [])]
    for c in conds:
        read_flags |= set(c.get("flags_on", ())) | set(c.get("flags_off", ()))
        read_items |= {_item_key(i) for i in c.get("items", ())}
    once = {n["id"]: n.get("once_flag") for n in prog["nodes"] if n.get("once_flag")}
    lots = prog.get("lots", {})
    out = set()
    for n in prog["nodes"]:
        if n["id"] == prog["goal"] or n.get("forced") or n.get("respawn_at") or n.get("kind") in ("rest", "map_load"):
            continue
        writes = set(n.get("sets", ())) | set(n.get("clears", ()))
        gives = set()
        for lot in n.get("reward_lots", ()):
            for row in lots.get(str(lot), {}).get("chain", ()):
                gives |= {_item_key(i) for i in row.get("items", ())}
                if row.get("flag"):
                    writes.add(row["flag"])
        others = {f for k, f in once.items() if k != n["id"]}
        if not (writes & (read_flags | others)) and not (gives & read_items):
            out.add(n["id"])
    return out


def validate(prog: dict, max_states: int = MAX_STATES) -> dict:
    errors, warnings = [], []
    err = lambda code, msg, **kw: errors.append({"code": code, "message": msg, **kw})
    warn = lambda code, msg, **kw: warnings.append({"code": code, "message": msg, **kw})
    _static_checks(prog, err, warn)
    if any(e["code"] in ("duplicate_id", "dangling_reference") for e in errors):
        return {"ok": False, "errors": errors, "warnings": warnings, "stats": {"searched": False}}
    indep = _independent(prog)
    g = Graph(prog, skip=indep)
    ini = prog.get("initial", {})
    start, start_forced = g.settle((frozenset(ini.get("flags_on", [])), frozenset(_item_key(i) for i in ini.get("items", [])),
                                    frozenset(), ini.get("area", g.start), ini.get("area", g.start)))
    parent, succ = {start: None}, {}
    order, queue, truncated = [start], deque([start]), False
    while queue:
        s = queue.popleft()
        succ[s] = []
        for label, t in g.successors(s):
            if t == s:
                continue
            succ[s].append(t)
            if t not in parent:
                if len(parent) >= max_states:
                    truncated = True
                    continue
                parent[t] = (s, label)
                order.append(t)
                queue.append(t)

    def path(s, moves=False):
        out = []
        while parent[s] is not None:
            s, labels = parent[s]
            out.append([x for x in labels if moves or not x.startswith("move:")])
        return start_forced + [x for step in out[::-1] for x in step]

    goal_states = {s for s in order if g.goal in s[2]}
    seen_enabled = set(start_forced)
    for s in order:
        seen_enabled |= s[2]
        for nid, n in g.nodes.items():
            if nid not in seen_enabled and n.get("kind") != "map_load" and g.enabled(n, s):
                seen_enabled.add(nid)
    for n in g.loads:
        if any(g.enabled(n, s, anywhere=True) for s in order):
            seen_enabled.add(n["id"])
    for nid, n in g.nodes.items():
        if nid not in seen_enabled:
            if n.get("required") or nid == g.goal:
                err("unreachable_required", f"required node {nid} can never fire", id=nid)
            else:
                warn("unreachable_optional", f"optional node {nid} can never fire", id=nid)
    if not goal_states:
        err("goal_unreachable", f"goal {g.goal} cannot be reached")
    dead = []
    if goal_states and not truncated:
        pred: dict = {}
        for s, outs in succ.items():
            for t in outs:
                pred.setdefault(t, []).append(s)
        can, todo = set(goal_states), list(goal_states)
        while todo:
            t = todo.pop()
            for s in pred.get(t, ()):
                if s not in can:
                    can.add(s)
                    todo.append(s)
        dead = [s for s in order if s not in can]
        for s in sorted(dead, key=lambda s: len(path(s, True)))[:5]:
            err("dead_end", "the goal cannot be reached after: " + " -> ".join(path(s) or ["(start)"]) + f" (in {s[3]})",
                path=path(s, True), flags=sorted(s[0]), items=sorted(s[1]))
        if len(dead) > 5:
            err("dead_end", f"{len(dead) - 5} more dead-end states")
    conflicts = set()
    for s in order:
        en = [n for n in g.nodes.values() if n.get("objects") and n.get("kind") != "map_load" and g.enabled(n, s)]
        for i, a in enumerate(en):
            for b in en[i + 1:]:
                oa, ob = g.objects_after(a, s), g.objects_after(b, s)
                clash = {k for k in oa.keys() & ob.keys() if oa[k] != ob[k]}
                if not clash:
                    continue
                sa, sb = g.apply(a, s), g.apply(b, s)
                if g.enabled(b, sa) and g.enabled(a, sb):
                    for k in sorted(clash):
                        key = (k, *sorted((a["id"], b["id"])))
                        if key not in conflicts:
                            conflicts.add(key)
                            err("conflicting_object_state",
                                f"object {k[0]} {k[1]}: {a['id']} leaves {oa[k]!r}, {b['id']} leaves {ob[k]!r}, and "
                                f"both orders are possible after: " + " -> ".join(path(s) or ["(start)"]),
                                entity=k[0], aspect=k[1], nodes=[a["id"], b["id"]], path=path(s, True))
    if truncated:
        warn("search_truncated", f"state search stopped at {max_states} states; dead ends were not checked")
    shortest = lambda states: path(min(states, key=lambda s: len(path(s, True)))) if states else None
    no_reload = shortest_route(prog, skip=indep, reloads=False)
    required = {nid for nid, n in g.nodes.items() if n.get("required") and not n.get("repeatable")}
    full = [s for s in goal_states if required <= s[2]]
    return {"ok": not errors, "errors": errors, "warnings": warnings,
            "stats": {"searched": True, "states": len(order), "goal_states": len(goal_states),
                      "dead_end_states": len(dead), "independent_nodes": sorted(indep), "truncated": truncated,
                      "shortest_path_to_goal": shortest(goal_states),
                      "shortest_path_through_all_required": shortest(full),
                      "shortest_path_without_reload": no_reload}}


def shortest_route(prog: dict, skip=frozenset(), reloads: bool = True, max_states: int = MAX_STATES):
    """Fewest-step route from the initial state to the goal with the nodes in `skip` left out (labels of
    the choices and forced nodes, moves omitted), or None when the goal cannot be reached."""
    g = Graph(prog, skip=frozenset(skip), reloads=reloads)
    ini = prog.get("initial", {})
    start, start_forced = g.settle((frozenset(ini.get("flags_on", [])), frozenset(_item_key(i) for i in ini.get("items", [])),
                                    frozenset(), ini.get("area", g.start), ini.get("area", g.start)))
    parent, queue = {start: None}, deque([start])
    while queue and len(parent) < max_states:
        s = queue.popleft()
        if g.goal in s[2]:
            out = []
            while parent[s] is not None:
                s, labels = parent[s]
                out.append([x for x in labels if not x.startswith("move:")])
            return start_forced + [x for step in out[::-1] for x in step]
        for label, t in g.successors(s):
            if t not in parent:
                parent[t] = (s, label)
                queue.append(t)
    return None
