"""Upload the built V5 package to the Steam Workshop through the running Steam client.

    python TradeFixWorkshop/upload.py                 check the package, upload nothing
    python TradeFixWorkshop/upload.py --upload NOTE   upload it with this change note

Run build.py first. Steam must be signed in to the account that owns the Workshop item. The first
upload creates a private item and keeps its number in workshop/item.txt. Later uploads update that
item and leave its visibility alone. Texts and picture come from the workshop folder.
"""
import argparse
import ctypes
from ctypes import c_bool, c_char_p, c_int32, c_uint32, c_uint64, c_void_p
import os
from pathlib import Path
import re
import sys
import time
import winreg
import xml.etree.ElementTree as ET

from build import FOLDER, HERE, MANIFEST, ROOT, VERSION, check

GAME = 289070
# The Development Tools, which every owner of the game has. The official uploader runs as this app
# too. Steam grants the game itself no cloud space, and without that the picture is refused.
TOOLS = 404350
GATHERING_STORM = 947510
PRIVATE = 2

TITLE = "TradeFix 商路寻路修复 | Trade Route Pathfinding Fix"
TAGS = ["Mod", "Gameplay", "Gathering Storm"]
TEXTS = HERE / "workshop"
ITEM = TEXTS / "item.txt"


# Answers of the Steamworks SDK, with the number that identifies each of them.
class CreateItemResult(ctypes.Structure):
    number = 3403
    _fields_ = [("result", c_int32), ("item", c_uint64), ("must_accept_agreement", c_bool)]


class SubmitItemUpdateResult(ctypes.Structure):
    number = 3404
    _fields_ = [("result", c_int32), ("must_accept_agreement", c_bool), ("item", c_uint64)]


class AddAppDependencyResult(ctypes.Structure):
    number = 3414
    _fields_ = [("result", c_int32), ("item", c_uint64), ("app", c_uint32)]


class Strings(ctypes.Structure):
    _fields_ = [("values", ctypes.POINTER(c_char_p)), ("count", c_int32)]


def find_game():
    """Return the game folder, from Steam's list of its libraries."""
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam") as key:
        steam = Path(winreg.QueryValueEx(key, "SteamPath")[0])
    libraries = (steam / "steamapps/libraryfolders.vdf").read_text(encoding="utf-8")
    for library in re.findall(r'"path"\s+"([^"]+)"', libraries):
        game = Path(library.replace("\\\\", "\\")) / "steamapps/common/Sid Meier's Civilization VI"
        if game.is_dir():
            return game
    sys.exit("Civilization VI was not found in any Steam library")


class Steam:
    """The few Steamworks calls needed here, made through the library that comes with the game."""

    def __init__(self):
        os.environ["SteamAppId"] = os.environ["SteamGameId"] = str(TOOLS)
        self.library = ctypes.CDLL(str(find_game() / "LaunchPad/steam_api64.dll"))
        if not self.call("SteamAPI_Init", c_bool):
            sys.exit("Steam did not answer. Start it, sign in and try again")
        self.ugc = c_void_p(self.call("SteamAPI_SteamUGC_v014", c_void_p))
        self.utils = c_void_p(self.call("SteamAPI_SteamUtils_v009", c_void_p))

    def call(self, name, result, *arguments):
        function = getattr(self.library, name)
        function.restype = result
        return function(*arguments)

    def set(self, name, *arguments):
        if not self.call(f"SteamAPI_ISteamUGC_{name}", c_bool, self.ugc, *arguments):
            sys.exit(f"Steam refused {name}")

    def ask(self, kind, name, *arguments):
        """Make a call that Steam answers later, and wait for the answer."""
        request = c_uint64(self.call(f"SteamAPI_ISteamUGC_{name}", c_uint64, self.ugc, *arguments))
        failed, answer, end = c_bool(), kind(), time.monotonic() + 300
        while not self.call("SteamAPI_ISteamUtils_IsAPICallCompleted", c_bool,
                            self.utils, request, ctypes.byref(failed)):
            if time.monotonic() > end:
                sys.exit(f"Steam did not answer {name} within five minutes")
            time.sleep(0.1)
        received = self.call("SteamAPI_ISteamUtils_GetAPICallResult", c_bool, self.utils, request,
                             ctypes.byref(answer), c_int32(ctypes.sizeof(answer)),
                             c_int32(kind.number), ctypes.byref(failed))
        if not received or failed or answer.result != 1:
            sys.exit(f"{name} failed with result {answer.result}. "
                     "See EResult at https://partner.steamgames.com/doc/api/steam_api")
        return answer

    def update(self, item, note=None, **values):
        """Change these properties of the item in one step."""
        handle = c_uint64(self.call("SteamAPI_ISteamUGC_StartItemUpdate", c_uint64,
                                    self.ugc, c_uint32(GAME), c_uint64(item)))
        for name, value in values.items():
            if name == "KeyValueTags":
                for key, text in value.items():
                    self.set("RemoveItemKeyValueTags", handle, key.encode())
                    self.set("AddItemKeyValueTag", handle, key.encode(), text.encode())
            elif name == "Tags":
                texts = (c_char_p * len(value))(*(text.encode() for text in value))
                self.set("SetItemTags", handle, ctypes.byref(Strings(texts, len(value))))
            elif name == "Visibility":
                self.set("SetItemVisibility", handle, c_int32(value))
            else:
                self.set(f"Set{name}", handle, str(value).encode())
        return self.ask(SubmitItemUpdateResult, "SubmitItemUpdate", handle, note and note.encode())


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    parser.add_argument("--upload", metavar="NOTE", help="upload with this change note")
    args = parser.parse_args()

    mod = ROOT / "dist" / f"v{VERSION}" / FOLDER
    picture = TEXTS / "preview.png"
    texts = {"english": "description_en.txt", "schinese": "description_zh.txt"}
    texts = {language: (TEXTS / name).read_text(encoding="utf-8") for language, name in texts.items()}
    if not (mod / MANIFEST).is_file():
        sys.exit("Run build.py first")
    check(mod)
    if any(len(text.encode()) >= 8000 for text in texts.values()) or picture.stat().st_size >= 1 << 20:
        sys.exit("Steam allows 8000 bytes for each description and 1 MB for the picture")
    manifest = ET.parse(mod / MANIFEST).getroot()
    item = int(ITEM.read_text()) if ITEM.is_file() else None
    print(f"Version {VERSION}, {mod}\n" + (f"Updates item {item}" if item else "Creates a new private item"))
    if args.upload is None:
        print("Nothing uploaded. Add --upload NOTE to do it")
        return

    steam = Steam()
    try:
        new = item is None
        if new:
            item = steam.ask(CreateItemResult, "CreateItem", c_uint32(GAME), c_int32(0)).item
            print(f"Created item {item}")
            steam.update(item, Visibility=PRIVATE)
            ITEM.write_text(f"{item}\n")  # from here on, a failed upload can simply be repeated
        answer = steam.update(
            item, args.upload, ItemUpdateLanguage="english", ItemTitle=TITLE, ItemDescription=texts["english"],
            Tags=TAGS, KeyValueTags={"ModId": manifest.get("id"), "ModVersion": manifest.get("version")},
            ItemPreview=picture, ItemContent=mod)
        steam.update(item, ItemUpdateLanguage="schinese", ItemTitle=TITLE, ItemDescription=texts["schinese"])
        if new:
            steam.ask(AddAppDependencyResult, "AddAppDependency", c_uint64(item), c_uint32(GATHERING_STORM))
    finally:
        steam.call("SteamAPI_Shutdown", None)
    print(f"Uploaded https://steamcommunity.com/sharedfiles/filedetails/?id={item}")
    if answer.must_accept_agreement:
        print("Steam keeps the item hidden until you accept its terms:\n"
              "https://steamcommunity.com/sharedfiles/workshoplegalagreement")


if __name__ == "__main__":
    main()
