"""Run mock tests, optionally followed by local XP2 offline replay."""
import argparse
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "TradeFixWorkshop"))
import build  # noqa: E402


def check_mods():
    for folder in ("PortugalProbe", "TradeLab/TradeLabUI", "TradeLab/TradeOriginFix"):
        path = ROOT / folder
        manifest = path / (path.name + ".modinfo")
        files = ET.parse(manifest).findall("./Files/File")
        if not files:
            raise ValueError(f"No files listed in {manifest}")
        for item in files:
            if not (path / item.text).is_file():
                raise FileNotFoundError(path / item.text)
    print("PASS: three mod manifests", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--xp2", action="store_true", help="Include licensed local XP2 replay")
    parser.add_argument("--native", action="store_true",
                        help="Test the C++17 solver and build the V5 Workshop mod with g++")
    args = parser.parse_args()
    check_mods()
    if args.native:
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / "solver-test.exe"
            subprocess.run(["g++", "-std=c++17", "-O2", "-Wall", "-Wextra",
                            "tests/solver.cpp", "-o", exe], cwd=ROOT, check=True)
            subprocess.run([exe], check=True)
            build.build(Path(folder) / "mod")
            print("PASS: V5 Workshop mod builds and is complete", flush=True)
    jobs = [
        ("texlua", "tests/foldback_preview.lua"),
        ("texlua", "test_probe.lua"),
        ("texlua", "TradeLab/test_origin.lua"),
        (sys.executable, "TradeLab/test_log.py"),
        (sys.executable, "TradeLab/test_pt.py"),
    ]
    if args.xp2:
        jobs.extend([(sys.executable, "range_probe.py"),
                     (sys.executable, "tests/revisit_path.py"),
                     (sys.executable, "TradeFix/solver_pipeline_offline.py")])
        if args.native:
            jobs.append((sys.executable, "tests/harbor.py"))
            jobs.append((sys.executable, "tests/engine.py"))
    for cmd in jobs:
        print(f"Running {cmd[1]}", flush=True)
        subprocess.run(cmd, cwd=ROOT, check=True)


if __name__ == "__main__":
    main()
