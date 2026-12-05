"""Every lock (evt_mobj_zyo) whose open script sets the story value: the IF/CASE instructions on the story
value (GSW(0)) around the lock in its map's script, and the SETs in its open script. For
mod/source/lock_flags.cpp, which makes each lock follow a flag of its own instead.
Usage: py -3 -E tools/lock_gates.py   (offsets are relF.rel file offsets; the mod's are these - 0xAF300)"""
import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import locscan  # noqa: E402

COND = set(locscan.COND_OPS)
RELF_SECTION = 0xAF300

sc = locscan.Scanner()
maps = json.load(open(locscan.MAPS))
zyo = sc.fn["evt_mobj_zyo"]


def gates(script):
    """Yields (instruction, [open IF/CASE instructions on GSW(0) around it])."""
    stack = []  # one entry per block: the instruction that opened it, if it tests GSW(0)
    switch_on_story = []
    for ins in script:
        pos, name, argpos = ins
        if name in COND:
            stack.append(ins if sc.var(argpos[0]) == "GSW(0)" else None)
        elif name == "END_IF" and stack:
            stack.pop()
        elif name in ("SWITCH", "SWITCHI"):
            switch_on_story.append(sc.var(argpos[0]) == "GSW(0)")
            stack.append(None)
        elif name.startswith("CASE_") and switch_on_story and stack:
            stack[-1] = ins if switch_on_story[-1] else None
        elif name == "END_SWITCH" and switch_on_story:
            switch_on_story.pop()
            if stack:
                stack.pop()
        yield ins, [g for g in stack if g is not None]


def describe(ins):
    pos, name, argpos = ins
    args = ", ".join(sc.var(a) for a in argpos)
    return f"{pos:#x} {name}({args})"


def kids_of(argpos):
    """The scripts an instruction's arguments point at (as story_gates.refs finds them)."""
    kids = set()
    for p in argpos:
        t = sc.self_ptr.get(p)
        if t is None:
            continue
        if sc.decode(t):
            kids.add(t)
            continue
        for q in range(t, min(t + locscan.DATA_SCAN, len(sc.data)), 4):
            t2 = sc.self_ptr.get(q)
            if t2 is not None and sc.decode(t2):
                kids.add(t2)
    return kids


def scripts_from(start):
    """Every script reachable from start through argument pointers."""
    out, stack = set(), [start]
    while stack:
        s = stack.pop()
        if s in out:
            continue
        out.add(s)
        for _, _, argpos in sc.decode(s):
            stack.extend(kids_of(argpos))
    return out


seen = set()
for m in maps:
    if m["init_rel"] is None:
        continue
    for s in scripts_from(m["init_rel"]):
        for ins, around in gates(sc.decode(s)):
            pos, name, argpos = ins
            if name != "USER_FUNC" or sc.dol_ptr.get(argpos[0]) != zyo or pos in seen:
                continue
            seen.add(pos)
            key = sc.const(argpos[2])
            sets = []
            for k in kids_of(argpos):
                for r in scripts_from(k):
                    for (p2, n2, a2) in sc.decode(r):
                        if n2 == "SET" and sc.var(a2[0]) == "GSW(0)":
                            sets.append((p2, sc.const(a2[1])))
            if not sets and not around:
                continue
            print(f"{m['name']}: key {key} ({sc.item_name(key)}) lock at {pos:#x}  script {s:#x}")
            for g in around:
                print(f"    gate {describe(g)}   [mod {g[0] - RELF_SECTION:#x}]")
            for p2, v in sorted(set(sets)):
                print(f"    open SET(GSW(0), {v}) at {p2:#x}   [mod {p2 - RELF_SECTION:#x}]")
