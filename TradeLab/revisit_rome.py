"""Build the V5 repeated-plot controls from the four-trader Rome Combined map."""
from contextlib import closing
from pathlib import Path
import sqlite3
import time

from four_traders import verify

ROOT = Path(__file__).resolve().parent
SOURCE = ROOT / "TradeLab_Rome_Combined.Civ6Map"
OUTPUT = ROOT / "TradeLab_Rome_Revisit.Civ6Map"
UID = "63774A19-84C8-42A2-84E7-574142CF7C6C"
TITLE = "Trade Lab - Rome Repeated Plots"


def plot(x, y):
    return 44*y + x


def city(db, x, y, name):
    center = plot(x, y)
    db.execute("INSERT INTO Cities VALUES(0,?,?)", (center, name))
    db.execute("INSERT INTO Districts VALUES('DISTRICT_CITY_CENTER',?,?)", (center, center))
    for dy in (-1, 0, 1):
        for dx in (range(y % 2 - 1, y % 2 + 1) if dy else range(-1, 2)):
            db.execute("INSERT INTO PlotOwners VALUES(?,0,?,?)",
                       (plot(x+dx, y+dy), center, center))


def build(db):
    with closing(sqlite3.connect(SOURCE.as_uri()+"?mode=ro", uri=True)) as src:
        src.backup(db)
    old, = db.execute("SELECT Value FROM MetaData WHERE Name='ID'").fetchone()
    for table in ("MetaData", "ModProperties", "ModSettings_Properties", "ModText"):
        col = "ID" if table == "ModText" else "Value"
        db.execute(f"UPDATE {table} SET {col}=replace(replace({col},?,?),?,?)",
                   (old, UID, old.replace("-", ""), UID.replace("-", "")))
    db.execute("UPDATE MetaData SET Value=? WHERE Name='DisplayName'", (TITLE,))
    db.execute("UPDATE MetaData SET Value=? WHERE Name='LastUpdated'", (str(int(time.time())),))
    for lang, title, desc in [
        ("zh_Hans_CN", "商路实验室 - 罗马折返测试", "图拉真 | 从西向东测试双折返、单折返、换路和原版对照。"),
        ("en_US", TITLE, "Trajan | Test two repeated plots, one repeated plot and two controls west to east.")]:
        db.execute("""UPDATE ModText SET Value=CASE WHEN ID LIKE '%DESCRIPTION'
                      THEN ? ELSE ? END WHERE Language=?""", (desc, title, lang))

    # Keep both capitals, the original traders, markets and the row 22 control.
    for y, group in [(6, "双折返"), (12, "单折返"), (18, "换路"), (22, "原版")]:
        db.execute("UPDATE Cities SET Name=? WHERE Plot=?", (group+"起点", plot(6, y)))
        if y == 22:
            continue
        old_end = plot(22, y)
        db.execute("DELETE FROM Districts WHERE CityID=?", (old_end,))
        db.execute("DELETE FROM PlotOwners WHERE CityOwner=?", (old_end,))
        db.execute("DELETE FROM Cities WHERE Plot=?", (old_end,))
        if y == 18:
            city(db, 9, 19, "换路站")
        else:
            db.execute("UPDATE Cities SET Name=? WHERE Plot=?", (group+"甲站", plot(9, y+1)))
        if y == 6:
            city(db, 22, 6, "双折返乙站")
            city(db, 29, 4, "双折返终点")
        else:
            city(db, 21, y-1, group+"终点")

        # The two single-post lanes differ only in which approach is a rough tile.
        db.execute("DELETE FROM PlotRoutes WHERE ID/44 BETWEEN ? AND ? AND ID%44 BETWEEN 6 AND 29",
                   (y-2, y+1))
        db.execute("""UPDATE Plots SET TerrainType='TERRAIN_GRASS_MOUNTAIN', IsImpassable=1
                      WHERE ID/44 BETWEEN ? AND ? AND ID%44 BETWEEN 6 AND 29""", (y-2, y+1))
        cells = {(x, y) for x in range(6, 10)} | {(8, y+1), (9, y+1)}
        cells.update((x, y-1) for x in range(9, 22))
        rough = {(9, y)} if y == 18 else {(8, y+1)}
        if y == 6:
            cells.update({(21, 6), (22, 6)})
            cells.update((x, 4) for x in range(22, 30))
            rough.add((21, 6))
        for p in sorted(cells):
            i = plot(*p)
            terrain = "TERRAIN_GRASS_HILLS" if p in rough else "TERRAIN_GRASS"
            db.execute("UPDATE Plots SET TerrainType=?, IsImpassable=0 WHERE ID=?", (terrain, i))
            if p in rough:
                db.execute("INSERT INTO PlotFeatures VALUES(?,'FEATURE_FOREST')", (i,))
            else:
                db.execute("INSERT INTO PlotRoutes VALUES(?,'ROUTE_ANCIENT_ROAD','ERA_ANCIENT',0)", (i,))
    db.execute("INSERT OR IGNORE INTO RevealedPlots SELECT ID,0 FROM Plots WHERE ID%44 BETWEEN 3 AND 30")
    assert not db.execute("""SELECT Plot FROM Cities c LEFT JOIN PlotOwners o ON c.Plot=o.ID
        JOIN Plots p ON p.ID=c.Plot WHERE o.CityOwner IS NOT c.Plot OR p.IsImpassable""").fetchall()
    assert not db.execute("""SELECT ID FROM PlotRoutes JOIN Plots USING(ID) WHERE IsImpassable""").fetchall()
    verify(db, (6, 12, 18, 22), (6, 18, 22))
    db.execute("UPDATE Cities SET Name='原版终点' WHERE Plot=990")
    db.commit()


if __name__ == "__main__":
    with closing(sqlite3.connect(":memory:")) as db:
        build(db)
        with closing(sqlite3.connect(OUTPUT)) as dest:
            db.backup(dest)
        print(OUTPUT)
