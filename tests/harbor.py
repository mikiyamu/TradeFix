"""Feed the C++ harbor solver unmodified XP2 step results with synthetic tile roles."""
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root))
from range_probe import run


def query(proc, route, post=False, blocked=None):
    print(route, file=proc.stdin, flush=True)
    while True:
        command, *data = proc.stdout.readline().split()
        if command == 'result':
            return list(map(int, reversed(data)))
        assert command == 'step'
        i, left = map(int, data)
        value, = run(route, post=post, single_step=(i, left))
        if value == 'no embark' or i == blocked:
            value = -1
        print(value, file=proc.stdin, flush=True)


with tempfile.TemporaryDirectory() as folder:
    exe = Path(folder) / 'harbor.exe'
    subprocess.run(['g++', '-std=c++17', '-O2', '-Wall', '-Wextra',
                    'tests/harbor.cpp', '-o', exe], cwd=root, check=True)
    with subprocess.Popen([exe], text=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as p:
        try:
            for route, expected in {
                'CLLAWWC': [3,2,1,0,44,43,42],
                'CWHLLC': [3,44,43,2,1,0],
                'CLLAWWWHLLC': [3,2,1,0,44,43,42,41,2,1,0],
                'CWHDLC': [3,44,43,2,1,0],
                'CWWHLC': [3,44,43,42,2,1],
                'CWWDC': [3,44,43,42,41],
            }.items():
                actual = query(p, route)
                assert actual == expected, (route,actual)
            for route in ('CLLC','CLLLC','CWDLC','CWDBLC','CWTLLLLC','CLLLAWWC',
                          'CWHLLLC','CLLFWWC','CWFLLC','CWALLC','CLLHWWC'):
                assert not query(p, route, post='FT'), route
            for edge in range(5):
                assert not query(p, 'CWHLLC', blocked=edge)
        finally:
            p.stdin.close()
        assert p.wait() == 0
print('PASS: endpoint harbors, 6 paths, 11 negative controls and 5 blocked edges')
