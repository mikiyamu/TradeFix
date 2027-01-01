"""Build a separate UI-only compatibility mod from local Better Trade Screen 4.2."""
from pathlib import Path
import argparse
import re
import shutil
import xml.etree.ElementTree as ET
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parent
BTS = "8d4fa23a-ef43-440c-8422-2bec11f8f5d7"
NAME = "TradeFixFoldbackPreview"
OUT = ROOT.parent / "dist" / "preview-ui"


def preview_files(source, focus=False):
    base = ET.parse(source / "Better Trade Screen.modinfo").getroot() if (source / "Better Trade Screen.modinfo").is_file() else None
    if base is not None and (base.get("id") != BTS or base.get("version") != "4.2"):
        raise ValueError("Expected Better Trade Screen 4.2")
    helper = (ROOT / "FoldbackPreview.lua").read_text(encoding="utf-8")
    files = {}
    for relative, count in (("UI/TradeSupport.lua", 1), ("UI/Choosers/TradeRouteChooser.lua", 2)):
        lua = (source / relative).read_text(encoding="utf-8-sig")
        if lua.count("UILens.SetLayerHexesPath(") != count:
            raise ValueError(f"Unexpected drawing calls in {relative}")
        if focus and relative.endswith("/TradeRouteChooser.lua"):
            condition = "if showAllRoutePaths then"
            if lua.count(condition) != 1:
                raise ValueError("Unexpected BTS overview condition")
            lua = lua.replace(condition, "if showAllRoutePaths and m_destinationCity == nil then")
        # Only change the three rendering queries. Leave the duration calculator alone.
        lua, queries = re.subn(r"(?m)^([ \t]*)pathPlots = tradeManager:GetTradeRoutePath\(",
                               r"\1local pathPlots, tfIn, tfOut = tradeManager:GetTradeRoutePath(", lua)
        def draw(match):
            args = match.group(1).strip()
            selected = "false" if "kUnselectedColor" in args else "true"
            return f"TradeFixDrawPath({args}, tfIn, tfOut, {selected});"
        lua, draws = re.subn(r"UILens\.SetLayerHexesPath\(([^\n]*?)\);", draw, lua)
        if queries != count or draws != count:
            raise ValueError("Unexpected preview call format")
        lua = re.sub(r"(?m)^([ \t]*)(local pathPlots, tfIn, tfOut = [^\n]+)$",
                     r"\1\2\n\1pathPlots = pathPlots or {}", lua)
        if relative.endswith("TradeRouteChooser.lua"):
            anchor = "    -- Send Trade Route Paths to Engine"
            if lua.count(anchor) != 1:
                raise ValueError("Missing lens refresh")
            lua = lua.replace(anchor, anchor + """
    if not UILens.IsLensActive(m_TradeRouteLens) then
        UILens.SetActive(m_TradeRouteLens)
    end""")
        files[relative] = helper + "\n" + lua
    return files


def build(source, focus=False):
    files = preview_files(source, focus)
    output = OUT / "focus" if focus else OUT
    target = output / NAME
    for relative, lua in files.items():
        dest = target / relative
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_text(lua, encoding="utf-8")
    shutil.copyfile(source / "LICENSE.md", target / "LICENSE.md")
    items = "".join(f"<File>{name}</File>" for name in files)
    description = "折返、长航线和跨边界分段预览。适配 Better Trade Screen 4.2。"
    if focus:
        description += "选城前沿用总览设置，选城后只绘制所选路线。"
    manifest = f"""<Mod id="b7ee9859-8f22-4593-989d-b45c3ca455a9" version="4">
  <Properties>
    <Name>TradeFix 商路预览 v4（Better Trade Screen）</Name>
    <Description>{description}</Description>
    <Authors>TradeFix, astog (Better Trade Screen)</Authors>
    <AffectsSavedGames>0</AffectsSavedGames><CompatibleVersions>2.0</CompatibleVersions>
  </Properties>
  <Dependencies><Mod id="{BTS}" title="Better Trade Screen"/></Dependencies>
  <InGameActions>
    <ImportFiles id="TradeFixFoldbackPreview">
      <Properties><LoadOrder>150</LoadOrder></Properties>
      <Items>{items}</Items>
    </ImportFiles>
  </InGameActions>
  <Files>{items}</Files>
</Mod>"""
    ET.fromstring(manifest)
    (target / (NAME+".modinfo")).write_text(manifest, encoding="utf-8")
    with ZipFile(output / (NAME+".zip"), "w", ZIP_DEFLATED) as archive:
        for name in [*files, NAME+".modinfo", "LICENSE.md"]:
            archive.write(target / name, NAME+"/"+name)
    print(target)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--focus", action="store_true", help="hide other previews after selecting a city")
    args = parser.parse_args()
    build(args.source, args.focus)
