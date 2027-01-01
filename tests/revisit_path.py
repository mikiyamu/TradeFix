"""XP2 offline test of repeated plots. Run with the same setup as tests/engine.py.

Exercise CopyPath, traversal and the three route property serializers. The map,
property stream and post lookup are synthetic. No live game,
unit operations, final yield totals or whole-save file handling here.
"""
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from range_probe import image, Uc, UC_ARCH_X86, UC_MODE_64, UC_HOOK_CODE
from TradeFix.solver_pipeline_offline import solve, merge_probe
from unicorn.x86_const import (UC_X86_REG_RDI, UC_X86_REG_R14, UC_X86_REG_RAX, UC_X86_REG_RCX, UC_X86_REG_RDX,
                              UC_X86_REG_R8, UC_X86_REG_R9, UC_X86_REG_RSP, UC_X86_REG_RIP)

BASE = 0x1000000
STOP, STACK = BASE, BASE + 0x8000
NODES, PATH, DATA = BASE + 0x10000, BASE + 0x20000, BASE + 0x20100
RECORD, PLOTS, STREAM = BASE + 0x30000, BASE + 0x31000, BASE + 0x32000
WIDTH = 44


def candidate(double):
    y = 6 if double else 12
    start = (6, y)
    end = (29, 4) if double else (21, 11)
    terrain = {(x, y): 'L' for x in range(6, 10)}
    terrain.update({(x, y-1): 'L' for x in range(9, 22)})
    terrain[9, y+1] = 'P'
    hills = {(8, y+1)}
    if double:
        terrain.update({(x, 4): 'L' for x in range(22, 30)})
        hills.add((21, 6))
        terrain[22, 6] = 'P'
    terrain.update({p: 'L' for p in hills})
    terrain[start], terrain[end] = 'O', 'C'
    w, goal, left, expand = merge_probe.search(
        grid=(WIDTH, 26, start, end, (9, y), terrain), export_steps=True,
        ancient_roads=True, unroaded=hills, tile_costs={p: 3 for p in hills}, pt=False)
    path, cost = solve(expand, w, 6 + w*y, goal, left)
    assert cost == (4200 if double else 2700)*256
    ranges = [left]
    for a, b in zip(path, path[1:]):
        ranges.append(next(r for i, r, _ in expand(a, ranges[-1]) if i == b))
    assert len(path)-len(set(path)) == (2 if double else 1)
    return path, ranges


def check(path, ranges):
    cpu = Uc(UC_ARCH_X86, UC_MODE_64)
    cpu.mem_map(BASE, 0x70000)
    for page in (0x5f000, 0x8f000, 0x325000, 0x38d000, 0x38e000,
                 0x32000, 0x42000, 0x50000, 0x57000, 0x59000, 0x140000, 0x244000,
                 0x324000, 0x383000, 0x41e000, 0x4c4000, 0x4e4000, 0x510000, 0x64a000):
        cpu.mem_map(page, 4096)
        cpu.mem_write(page, image[page:page+4096])

    def put(addr, value, size=8):
        cpu.mem_write(addr, value.to_bytes(size, 'little'))

    def get(addr, size=8):
        return int.from_bytes(cpu.mem_read(addr, size), 'little')

    def call(pc, a, b=0):
        put(STACK, STOP)
        for reg, val in ((UC_X86_REG_RCX, a), (UC_X86_REG_RDX, b), (UC_X86_REG_RSP, STACK)):
            cpu.reg_write(reg, val)
        cpu.emu_start(pc, STOP, count=10000)
        assert cpu.reg_read(UC_X86_REG_RIP) == STOP
        return cpu.reg_read(UC_X86_REG_RAX) & 0xffffffff

    # One node per visit. All pointers must remain valid through CopyPath.
    parent = 0
    for j, (tile, left) in enumerate(zip(path, ranges)):
        node = NODES + j*0x58
        put(node, parent)
        put(node+0x28, left, 4)
        put(node+0x30, tile % WIDTH, 2)
        put(node+0x32, tile // WIDTH, 2)
        parent = node
    put(PATH, DATA)
    put(PATH+8, 64)
    call(0x57c60, parent, PATH)
    count = get(PATH+16, 4)
    assert count == len(path)
    copied = []
    for j in reversed(range(count)):
        addr = DATA + 16*j
        copied.append((get(addr+12, 2)+WIDTH*get(addr+14, 2), get(addr, 4)))
    assert copied == list(zip(path, ranges))

    # Run the original coordinate conversion and plot vector assignment.
    # Only the repeated junction is marked as a railroad for scoring.
    world, vector, counters = BASE+0x33000, BASE+0x34000, BASE+0x35000
    repeated = next(i for i in path if path.count(i) > 1)
    posts = {path[i] for i in range(len(path)-1) if ranges[i+1] > ranges[i]}
    put(world, world)
    put(world+0x28, WIDTH, 4)

    def plot(tile):
        return BASE+0x40000+128*tile

    for tile in set(path):
        p = plot(tile)
        put(p, p)
        put(p+0x28, tile % WIDTH, 2)
        put(p+0x2a, tile // WIDTH, 2)
        put(p+0x47, 4 if tile == repeated else 0, 1)

    def copy_bytes(dest, src):
        length = cpu.reg_read(UC_X86_REG_R8)
        if length:
            cpu.mem_write(dest, bytes(cpu.mem_read(src, length)))
        return dest

    # External map, district, road and city lookups, plus CRT memcpy.
    calls = {
        0x38ed02: lambda a, b: plot(get(b, 4)+WIDTH*get(b+4, 4)),
        0x5f2e2: lambda a, b: world,
        0x8f641: copy_bytes, 0x8f66e: copy_bytes,
        0x38d625: lambda a, b: world,
        0x38d67d: lambda a, b: plot(b),
        0x38d692: lambda a, b: a,
        0x38d698: lambda a, b: int((a-plot(0))//128 in posts),
        0x38d6a3: lambda a, b: world,
        0x38d6ba: lambda a, b: 1,
        0x38d6db: lambda a, b: 0,
        0x38d72a: lambda a, b: plot(b),
        0x38d74c: lambda a, b: 1,
        0x38d768: lambda a, b: world,
        0x38d770: lambda a, b: 4,
        0x38d788: lambda a, b: 0,
    }

    def external(u, pc, size, _):
        value = calls[pc](u.reg_read(UC_X86_REG_RCX), u.reg_read(UC_X86_REG_RDX))
        u.reg_write(UC_X86_REG_RAX, value)
        u.reg_write(UC_X86_REG_RIP, pc+size)

    for pc in calls:
        cpu.hook_add(UC_HOOK_CODE, external, begin=pc, end=pc)
    put(vector, vector+256)
    put(vector+8, vector+256)
    put(vector+16, vector+512)
    cpu.reg_write(UC_X86_REG_RDI, vector)
    cpu.reg_write(UC_X86_REG_R14, world)
    cpu.reg_write(UC_X86_REG_RSP, STACK)
    cpu.mem_write(STACK+0x40, bytes(cpu.mem_read(PATH, 24)))
    cpu.emu_start(0x38eccc, 0x38ed4e, count=10000)
    assert cpu.reg_read(UC_X86_REG_RIP) == 0x38ed4e
    put(RECORD+0x180, PLOTS)
    put(RECORD+0x188, PLOTS)
    put(RECORD+0x190, PLOTS+4*64)
    call(0x324fd0, RECORD+0x170, vector)
    assert get(RECORD+0x188) == PLOTS+4*count
    assert [get(PLOTS+4*i, 4) for i in range(count)] == path
    def score():
        cpu.mem_write(counters, bytes(24))
        cpu.reg_write(UC_X86_REG_R8, 0)
        cpu.reg_write(UC_X86_REG_R9, counters)
        put(STACK+0x28, 0)
        call(0x38d600, 0, RECORD+0x180)
        return struct.unpack('<6I', cpu.mem_read(counters, 24))

    rail = score()
    put(plot(repeated)+0x47, 0, 1)
    ordinary = score()
    # Counter-only sensitivity test. The original junction was not a city.
    posts.add(repeated)
    city = score()
    posts.remove(repeated)
    assert ordinary == (0, len(posts), 0, 0, 0, 0)
    assert rail == (0, len(posts), 0, 0, 2, 0)
    assert city == (0, len(posts)+2, 0, 0, 0, 0)
    print('Route counters (ordinary / rail junction / city junction):', ordinary, rail, city)
    put(RECORD+0x138, 1, 1)
    put(RECORD+0x1c8, 1, 1)

    # Only the underlying stream transport is replaced. XP2 serializes the
    # vector, current traversal index, and direction using its own methods.
    buffer = bytearray()
    put(STREAM, STREAM+0x100)
    write, read, finish = STREAM+0x200, STREAM+0x210, STREAM+0x220
    for offset, fn in ((0x28, write), (0x30, read), (0x40, finish)):
        put(STREAM+0x100+offset, fn)
        cpu.mem_write(fn, b'\xc3')

    def transfer(u, pc, size, data):
        if pc == write:
            buffer.extend(u.mem_read(u.reg_read(UC_X86_REG_RDX), u.reg_read(UC_X86_REG_R8)))
        elif pc == read:
            length = u.reg_read(UC_X86_REG_R9)
            assert length <= len(buffer)
            u.mem_write(u.reg_read(UC_X86_REG_R8), bytes(buffer[:length]))
            del buffer[:length]

    cpu.hook_add(UC_HOOK_CODE, transfer, begin=write, end=finish)

    def roundtrip():
        props = ((0x170, 0x41e600, 0x3245a0), (0x1a0, 0x4e4f70, 0x4c4020),
                 (0x1b8, 0x140ae0, 0x42b00))
        index, direction = get(RECORD+0x1b0, 4), get(RECORD+0x1c8, 1)
        for offset, writer, _ in props:
            call(writer, RECORD+offset, STREAM)
        assert buffer == struct.pack(f'<I{count}IIB', count, *path, index, direction)
        cpu.mem_write(PLOTS, bytes(count*4))
        put(RECORD+0x188, PLOTS)
        put(RECORD+0x1b0, 0xffffffff, 4)
        put(RECORD+0x1c8, 1-direction, 1)
        for offset, _, reader in props:
            call(reader, RECORD+offset, STREAM)
        assert not buffer and get(RECORD+0x188) == PLOTS+4*count
        assert [get(PLOTS+4*j, 4) for j in range(count)] == path
        assert (get(RECORD+0x1b0, 4), get(RECORD+0x1c8, 1)) == (index, direction)

    # Save and reload on both sides of every turn, including repeated plots.
    for _ in range(2):
        for direction, indices in ((1, range(1, count)), (0, range(count-2, -1, -1))):
            for j in indices:
                assert call(0x3836c0, RECORD) == path[j]
                assert get(RECORD+0x1b0, 4) == j and get(RECORD+0x1c8, 1) == direction
                roundtrip()
    print('PASS: CopyPath, traversal and property roundtrips:', count, 'plots,',
          4*(count-1), 'steps, repeats:', [(i, t, ranges[i]//256) for i, t in enumerate(path)
                                             if path.count(t) > 1])


if __name__ == '__main__':
    for double in (False, True):
        check(*candidate(double))
