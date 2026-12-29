"""Offline proof + spec for the V4-dev multi-label solver integration.

Runs the WHOLE rescue pipeline against the real engine code (merge_probe drives
the actual GameCore_XP2 functions under Unicorn):

  1. engine cost-only GeneratePath            -> fails (the bug)
  2. our multi-label (Pareto cost x range) solver, fed by the real
     CreateChildren oracle (0x57D40)          -> recovers the path
  3. write the path's predecessor chain into the engine node array
     ([node+0]=pred, +0x28=range, +0x34=status)
  4. the REAL CopyPath (0x57C60)              -> emits exactly our path

This is the executable specification for the in-DLL C++ port (TradeFix/hook.cpp):
the wrapper's rescue branch does steps 2-3, sets [this+0x108]=target node and
returns al=1, after which TestPath's CopyPath (step 4) yields the path.

Run:  python TradeFix/solver_pipeline_offline.py
Needs pefile, unicorn (see tests/requirements.txt) and a
local licensed XP2 DLL (path/SHA checked by range_probe.py).
"""
import sys, struct, heapq
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import merge_probe
from unicorn.x86_const import (UC_X86_REG_RSP, UC_X86_REG_RCX,
                               UC_X86_REG_RDX, UC_X86_REG_RIP)

COPYPATH = 0x57c60
SENTINEL = 0x59fff
OUTVEC, OUTBUF = 0x50000, 0x50040


def solve(expand, width, origin, target, init_range):
    """Multi-label Dijkstra. Label=(node,cost,range,parent). Keeps Pareto-optimal
    (cost,range) per node (lower cost & higher range dominate). Returns (path,cost)
    or None. Mirrors TradeFix/solver.hpp; this is the C++ port reference."""
    labels = [(origin, 0, init_range, -1)]
    front = {origin: [(0, init_range)]}

    def dominated(node, cost, rng):
        return any(c <= cost and r >= rng for c, r in front.get(node, ()))

    def add_front(node, cost, rng):
        kept = [(c, r) for c, r in front.get(node, []) if not (cost <= c and rng >= r)]
        kept.append((cost, rng)); front[node] = kept

    pq = [(0, -init_range, 0)]
    best = None
    while pq:
        cost, negr, lid = heapq.heappop(pq)
        node, lcost, lrange, _ = labels[lid]
        if (lcost, -negr) != (cost, lrange):
            continue
        if node == target:
            if best is None or lcost < labels[best][1]:
                best = lid
            continue
        edges = sorted(expand(node, lrange), key=lambda e: (e[0], e[2], -e[1]))
        for child, crange, ecost in edges:
            if crange < 0 or ecost < 0 or cost + ecost > 0x7fffffff:
                continue
            ncost = lcost + ecost
            if dominated(child, ncost, crange):
                continue
            add_front(child, ncost, crange)
            labels.append((child, ncost, crange, lid))
            heapq.heappush(pq, (ncost, -crange, len(labels) - 1))
    if best is None:
        return None
    path = []
    lid = best
    while lid != -1:
        path.append(labels[lid][0]); lid = labels[lid][3]
    return list(reversed(path)), labels[best][1]


def writeback_and_copypath(path_idx, ranges, width):
    """Fresh emulator: write the chain into the node array, call the real CopyPath,
    return the emitted (x,y,range) entries (target-first)."""
    def driver(u, ctx, origin, end, base, visits):
        put = lambda a, v, n=8: u.mem_write(a, int(v).to_bytes(n, 'little', signed=v < 0))
        get = lambda a, n=8: int.from_bytes(u.mem_read(a, n), 'little')
        table = get(ctx + 0x128)
        def node_addr(idx):
            x, y = idx % width, idx // width
            return get(table + 8 * x) + 0x58 * y
        nodes = [node_addr(i) for i in path_idx]
        for pos, n in enumerate(nodes):
            put(n + 0x00, nodes[pos - 1] if pos else 0, 8)  # predecessor (null at origin)
            put(n + 0x28, ranges[pos], 4)                   # remaining range
            put(n + 0x2c, 0, 4)                             # aux
            put(n + 0x34, 1, 2)                             # status finalized
        u.mem_map(0x50000, 0x1000)
        put(OUTVEC + 0, OUTBUF, 8); put(OUTVEC + 8, 64, 8); put(OUTVEC + 0x10, 0, 4)
        put(0x38000, SENTINEL, 8)
        u.reg_write(UC_X86_REG_RSP, 0x38000)
        u.reg_write(UC_X86_REG_RCX, nodes[-1])   # result = target node
        u.reg_write(UC_X86_REG_RDX, OUTVEC)
        u.emu_start(COPYPATH, SENTINEL, count=100000)
        assert u.reg_read(UC_X86_REG_RIP) == SENTINEL
        out = []
        for i in range(get(OUTVEC + 0x10, 4)):
            e = OUTBUF + i * 16
            out.append((get(e + 0xc, 2), get(e + 0xe, 2),
                        struct.unpack('<i', u.mem_read(e, 4))[0]))
        return out
    return merge_probe.search(driver=driver, mode='both')


def main():
    case = dict(mode='both')   # engine cost-only fails; a range-feasible path exists
    assert merge_probe.search(**case)[0] == 'fail', "expected engine to fail this case"

    width, target, init_range, expand = merge_probe.search(export_steps=True, **case)
    res = solve(expand, width, 0, target, init_range)
    assert res, "solver found no path"
    def reverse_edges(node, left):
        return reversed(list(expand(node, left)))

    assert solve(reverse_edges, width, 0, target, init_range) == res
    path_idx, cost = res
    coords = [(i % width, i // width) for i in path_idx]

    cur, ranges = init_range, [init_range]
    for a, b in zip(path_idx, path_idx[1:]):
        cur = {c: r for c, r, _ in expand(a, cur)}[b]
        ranges.append(cur)

    out = writeback_and_copypath(path_idx, ranges, width)
    expected = [(c[0], c[1]) for c in reversed(coords)]
    got = [(x, y) for x, y, _ in out]

    print("engine cost-only : fail")
    print("solver path      :", coords, "cost", cost // 256)
    print("CopyPath emitted :", got, "(target-first)")
    assert got == expected, f"MISMATCH expected {expected}"
    print("PASS: engine-fail -> solver -> writeback -> real CopyPath, path matches")


if __name__ == '__main__':
    main()
