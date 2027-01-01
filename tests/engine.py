"""Run the finished TradeFix V5 DLLs against the local Gathering Storm core, without the game.

Needs Windows, a 64-bit MinGW-w64, tests/requirements.txt and CIV6_XP2_DLL, which names the
unmodified core inside the game folder (see docs/testing.md). Works on a temporary copy with
the folder layout of the game. The installed game and its logs are not touched.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import pefile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "TradeFixWorkshop"))
import build  # noqa: E402

CORE = "GameCore_XP2_FinalRelease.dll"
CORE_SHA256 = "4de40abf7c739f53c1f3f825863ace84dc220e5a42d87620e56fceaf3fbd4dc8"
PROGRAMS = Path("Base/Binaries/Win64Steam")
CORES = Path("DLC/Expansion2/Binaries/Win64")
HELPERS = ("DatabaseDLL_FinalRelease.dll", "HavokScript_FinalRelease.dll",
           "Localization_FinalRelease.dll")  # what the core links to


class Game:
    """A folder that looks like the game to the DLLs, with its own log folder."""

    def __init__(self, folder, core, test_program):
        self.folder = folder
        self.core = folder / CORES / CORE
        self.core.parent.mkdir(parents=True)
        shutil.copyfile(core, self.core)
        (folder / PROGRAMS).mkdir(parents=True)
        for name in HELPERS:
            shutil.copyfile(core.parents[4] / PROGRAMS / name, folder / PROGRAMS / name)
        shutil.copyfile(test_program, folder / PROGRAMS / "engine.exe")

    def run(self, name, *args):
        """Run one test. Returns what the DLL wrote to its log."""
        local = self.folder / "local" / name
        logs = local / "Firaxis Games/Sid Meier's Civilization VI/Logs"
        logs.mkdir(parents=True)
        result = subprocess.run([self.folder / PROGRAMS / "engine.exe", *map(str, args)],
                                cwd=self.folder / PROGRAMS, env={**os.environ, "LOCALAPPDATA": str(local)},
                                capture_output=True, text=True, errors="replace")
        print(f"{name}: {result.stdout.strip()}", flush=True)
        if result.returncode:
            raise SystemExit(f"{name} failed with exit code {result.returncode:#x}\n{result.stderr}")
        return (logs / "TradeFixV5.log").read_text()


def expect(log, **counts):
    for word, count in counts.items():
        found = log.count(f" {word}: ")
        if found != count:
            raise SystemExit(f"Expected {count} '{word}' lines in the log, found {found}:\n{log}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    parser.add_argument("--maps", type=int, default=60, help="random maps in each of the four parts")
    parser.add_argument("--speed", action="store_true", help="only measure the time on maps of the largest size")
    args = parser.parse_args()
    core = Path(os.environ["CIV6_XP2_DLL"]).resolve()
    if hashlib.sha256(core.read_bytes()).hexdigest() != CORE_SHA256:
        raise SystemExit(f"{core} is not the unmodified core. After installing V4, use its .orig file.")

    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor() as pool:
        folder = Path(folder)
        program = folder / "engine.exe"
        compiled = pool.submit(subprocess.run, [
            "g++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-municode", "-static",
            "tests/engine.cpp", "-o", program], cwd=ROOT, check=True)
        build.build(folder / "mod")
        compiled.result()
        shell, plugin = folder / "mod" / build.SHELL, folder / "mod" / build.PLUGIN

        original = Game(folder / "original", core, program)
        log = original.run("Rome", "foldback", shell, "both")
        if log.count(" foldback route=") != 4:
            raise SystemExit(f"Expected both repeated routes through both callers:\n{log}")
        if args.speed:
            original.run("speed", "search", shell, 100, 4, "speed")
            return
        patched = Game(folder / "v4", core, program)
        subprocess.run([sys.executable, "TradeFix/filepatch.py", patched.core, "--in-place"],
                       cwd=ROOT, check=True, stdout=subprocess.DEVNULL)
        changed = Game(folder / "changed", core, program)
        image = pefile.PE(str(core), fast_load=True)
        code = bytearray(core.read_bytes())
        code[image.get_offset_from_rva(0x392600)] ^= 1  # inside the trade range rule
        changed.core.write_bytes(code)

        jobs = {
            "original core": pool.submit(original.run, "original core", "shell", shell, "active"),
            "core with V4": pool.submit(patched.run, "core with V4", "shell", shell, "active"),
            "unknown core": pool.submit(changed.run, "unknown core", "shell", shell, "inactive"),
            "plugin": pool.submit(original.run, "plugin", "plugin", plugin, original.core),
        }
        searches = [pool.submit(game.run, f"search {part}", "search", shell, 1 + 1000 * part, args.maps)
                    for part, game in enumerate((original, original, original, patched))]
        # Every load of a core leaves exactly one line that tells whether the fix is on.
        expect(jobs["original core"].result(), active=4, inactive=0, note=0, statistics=4)
        expect(jobs["core with V4"].result(), active=4, inactive=0, note=4, statistics=4)
        expect(jobs["unknown core"].result(), active=0, inactive=4, note=0, statistics=0)
        expect(jobs["plugin"].result(), active=3, inactive=3, note=0, statistics=2)
        for search in searches:
            log = search.result()
            expect(log, active=1, statistics=1)
            if " found (" not in log:
                raise SystemExit(f"No restored route in the log:\n{log}")
    print("PASS: TradeFix V5 with the local core")


if __name__ == "__main__":
    main()
