"""Build the TradeFix V5 Workshop mod from source.

    python TradeFixWorkshop/build.py             mod folder and zip in dist/v<version>
    python TradeFixWorkshop/build.py --install   also copy the mod to the local Mods folder

Needs Python 3.9 or later and a 64-bit MinGW-w64 (g++, windres, objdump) on PATH.
Game files are neither needed nor changed.
"""
import argparse
import ctypes
from pathlib import Path
import re
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from zipfile import ZIP_DEFLATED, ZipFile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
SOURCE = HERE / "src"
sys.path.insert(0, str(ROOT / "TradeLab"))
from build_preview import BTS, preview_files
VERSION = re.search(r'"ProductVersion", "([\d.]+)"',
                    (SOURCE / "version.rc").read_text(encoding="utf-8")).group(1)
FOLDER = "TradeFixWorkshop"
MANIFEST = "TradeFix.modinfo"
SHELL = "Binaries/Win64/GameCore_XP2_TradeFix_FinalRelease.dll"
PLUGIN = "Binaries/Win64/Plugins/GameCore/TradeFixV5.dll"
EXPORTS = {SHELL: {"DllCreateGameContext", "DllDestroyGameContext"},
           PLUGIN: {"Civ6PluginKind", "OnLoad", "OnUnload"}}
# Part of every Windows. Anything else would be missing on the player's computer.
SYSTEM_DLLS = {"KERNEL32.dll", "USER32.dll", "msvcrt.dll"}


def require(condition, message):
    if not condition:
        sys.exit(f"Package check failed: {message}")


def run_all(commands):
    """Run these compiler commands at the same time."""
    running = [subprocess.Popen(command, cwd=SOURCE) for command in commands]
    if any([process.wait() for process in running]):
        sys.exit("Compilation failed")


def compile_dlls(mod):
    common = ["patch", "rescue", "log"]
    with tempfile.TemporaryDirectory() as folder:
        objects = {name: Path(folder) / f"{name}.o" for name in ["shell", "plugin", "version", *common]}
        # windres needs the long form, or it fails on a compiler path with spaces.
        run_all([["windres", "--preprocessor=gcc", "--preprocessor-arg=-E",
                  "--preprocessor-arg=-xc-header", "--preprocessor-arg=-DRC_INVOKED",
                  "version.rc", "-O", "coff", "-o", objects["version"]]] +
                [["g++", "-std=c++17", "-O2", "-Wall", "-Wextra", "-c", f"{name}.cpp", "-o", objects[name]]
                 for name in ["shell", "plugin", *common]])
        # A fixed base and no timestamp: the same compiler always builds the same files.
        links = []
        for main, name in (("shell", SHELL), ("plugin", PLUGIN)):
            (mod / name).parent.mkdir(parents=True, exist_ok=True)
            links.append(["g++", "-shared", "-s", "-static",
                          "-Wl,--image-base=0x180000000,--no-insert-timestamp",
                          "-Wl,--dynamicbase,--nxcompat,--high-entropy-va",
                          *(objects[part] for part in [main, *common, "version"]), "-o", mod / name])
        run_all(links)


def check(mod):
    """Stop on a package that the game would not load, or not load completely."""
    root = ET.parse(mod / MANIFEST).getroot()
    listed = {item.text for item in root.findall("./Files/File")}
    used = {item.text for item in root.findall("./FrontEndActions//File") +
            root.findall("./InGameActions//File")}
    present = {path.relative_to(mod).as_posix() for path in mod.rglob("*") if path.is_file()}
    require(listed == present - {MANIFEST, "LICENSE.txt"}, f"listed {listed}, present {present}")
    require(used <= listed, f"used but not listed: {used - listed}")
    require(root.get("version") == VERSION.replace(".", ""), "the modinfo has another version number")
    for text in root.findall("./LocalizedText/Text[@id='LOC_TRADEFIX_V5_DESCRIPTION']/*"):
        require(VERSION in text.text, f"the {text.tag} description names another version")

    rule = root.find("./ActionCriteria/Criteria[@id='TradeFixBTS']/ModInUse")
    require(rule is not None and rule.text == BTS, "missing Better Trade Screen condition")
    action = root.find("./InGameActions/ImportFiles[@id='TradeFixBTSPreview']")
    require(action is not None and action.findtext("Criteria") == "TradeFixBTS",
            "preview must only load with Better Trade Screen")
    require({f.text for f in action.findall(".//File")} == {"UI/TradeSupport.lua", "UI/Choosers/TradeRouteChooser.lua"},
            "unexpected preview files")

    # The redirect, applied to the game's own table and to one another mod has changed.
    sql = (mod / "Config/TradeFixV5_GameCore.sql").read_text(encoding="ascii")
    for prefix, expected in (("GameCore_XP2", (root.get("id"), Path(SHELL).name)),
                             ("Other_Shell", ("other", "Other_Shell_FinalRelease.dll"))):
        db = sqlite3.connect(":memory:")
        db.execute("CREATE TABLE GameCores (GameCore TEXT, PackageId TEXT, DllPrefix TEXT)")
        db.executemany("INSERT INTO GameCores VALUES (?, ?, ?)", [
            ("Base", None, "GameCore_Base"), ("Expansion1", "other", "GameCore_XP1"),
            ("Expansion2", "other", prefix)])
        before = db.execute("SELECT * FROM GameCores WHERE GameCore <> 'Expansion2'").fetchall()
        db.executescript(sql)
        package, name = db.execute(
            "SELECT PackageId, DllPrefix FROM GameCores WHERE GameCore = 'Expansion2'").fetchone()
        require((package, name + "_FinalRelease.dll") == expected, f"the SQL leads to {package}, {name}")
        require(before == db.execute("SELECT * FROM GameCores WHERE GameCore <> 'Expansion2'").fetchall(),
                "the SQL changes other rule sets")
        db.close()

    for name, exports in EXPORTS.items():
        dump = subprocess.run(["objdump", "-p", mod / name], capture_output=True, text=True,
                              check=True).stdout
        require("pei-x86-64" in dump, f"{name} is not a 64-bit DLL")
        found = set(re.findall(r"^\s+\[\s*\d+\] (\w+)$", dump, re.MULTILINE))
        require(found == exports, f"{name} exports {found}")
        foreign = set(re.findall(r"DLL Name: (\S+)", dump)) - SYSTEM_DLLS
        require(not foreign, f"{name} needs {foreign}")


def build(mod):
    """Create the complete mod in the new folder mod."""
    shutil.copytree(HERE / "mod", mod)
    shutil.copyfile(ROOT / "LICENSE", mod / "LICENSE.txt")
    source = HERE / "vendor" / "BetterTradeScreen"
    for relative, lua in preview_files(source, focus=True).items():
        dest = mod / relative
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_text(lua, encoding="utf-8")
    shutil.copyfile(source / "LICENSE.md", mod / "BetterTradeScreen-LICENSE.txt")
    compile_dlls(mod)
    check(mod)


def install(mod):
    documents = ctypes.create_unicode_buffer(260)
    ctypes.windll.shell32.SHGetFolderPathW(None, 5, None, 0, documents)  # also if moved
    mods = Path(documents.value) / "My Games/Sid Meier's Civilization VI/Mods"
    require(mods.parent.is_dir(), f"{mods.parent} not found, start the game once first")
    target = mods / FOLDER
    require(not target.exists() or (target / MANIFEST).is_file(), f"{target} is something else")
    shutil.copytree(mod, target, dirs_exist_ok=True)  # fails while the game uses the DLLs
    print(f"Installed {target}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    parser.add_argument("--install", action="store_true", help="copy the mod to the local Mods folder")
    args = parser.parse_args()
    out = ROOT / "dist" / f"v{VERSION}"
    with tempfile.TemporaryDirectory() as folder:
        fresh = Path(folder) / FOLDER
        build(fresh)
        mod = out / FOLDER
        if mod.exists():
            shutil.rmtree(mod)  # only ever holds an earlier build
        shutil.copytree(fresh, mod)
    archive = out / f"TradeFix-V{VERSION}.zip"
    with ZipFile(archive, "w", ZIP_DEFLATED) as package:
        for path in sorted(mod.rglob("*")):
            if path.is_file():
                package.write(path, f"{FOLDER}/{path.relative_to(mod).as_posix()}")
    print(f"Built {mod / MANIFEST}\nBuilt {archive}")
    if args.install:
        install(mod)


if __name__ == "__main__":
    main()
