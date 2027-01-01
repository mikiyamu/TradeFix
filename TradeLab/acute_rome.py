"""Build from the Rome Combined WorldBuilder map. Use --replay for XP2 checks."""
import sqlite3
import sys
import time
from contextlib import closing
from pathlib import Path

from four_traders import verify

ROOT = Path(__file__).resolve().parent
SOURCE = ROOT / "TradeLab_Rome_Combined.Civ6Map"
OUTPUT = ROOT / "TradeLab_Rome_Acute.Civ6Map"
UID = "6B1E2314-5DAC-4E97-A7DC-B305747A8B76"
TITLE = "Trade Lab - Rome 60 Degree Turn"


def build(db):
    with closing(sqlite3.connect(SOURCE.as_uri() + "?mode=ro", uri=True)) as source:
        source.backup(db)
    old, = db.execute("SELECT Value FROM MetaData WHERE Name='ID'").fetchone()
    for table in ("MetaData", "ModProperties", "ModSettings_Properties", "ModText"):
        col = "ID" if table == "ModText" else "Value"
        db.execute(f"UPDATE {table} SET {col}=replace(replace({col},?,?),?,?)",
                   (old, UID, old.replace("-", ""), UID.replace("-", "")))
    db.execute("UPDATE MetaData SET Value=? WHERE Name='DisplayName'", (TITLE,))
    db.execute("UPDATE MetaData SET Value=? WHERE Name='LastUpdated'", (str(int(time.time())),))
    for language, name, description in [
        ("en_US", TITLE, "Trajan | Row 12: Aquileia to Arretium via Ravenna. Compare vanilla and TradeFix."),
        ("zh_Hans_CN", "商路实验室 - 罗马锐角弯", "图拉真 | 第12行经拉文纳转出60°夹角，对比原版与 TradeFix。"),
    ]:
        db.execute("""UPDATE ModText SET Value=CASE WHEN ID LIKE '%DESCRIPTION'
                      THEN ? ELSE ? END WHERE Language=?""", (description, name, language))

    # Remove the western approach to Ravenna. A and B remain connected.
    db.execute("DELETE FROM PlotRoutes WHERE ID=580")
    db.execute("UPDATE Plots SET TerrainType='TERRAIN_GRASS_MOUNTAIN', IsImpassable=1 WHERE ID=580")
    assert db.execute("SELECT ID FROM Plots WHERE IsImpassable=0 AND ID IN "
                      "(537,538,580,582,625,626) ORDER BY ID").fetchall() == [(537,), (538,)]
    assert db.execute("SELECT Name FROM Cities WHERE Owner=0 AND Plot=581").fetchone() == ("LOC_CITY_NAME_RAVENNA",)
    verify(db, (6, 12, 18, 22), (6, 18, 22))
    db.commit()


def replay(db):
    sys.path.insert(0, str(ROOT.parent))
    from merge_probe import search
    from TradeFix.solver_pipeline_offline import solve

    cells = {(i % 44, i // 44): "L" for i, in db.execute(
        "SELECT ID FROM Plots WHERE IsImpassable=0 AND ID/44 BETWEEN 11 AND 14")}
    cells.update({(6, 12): "O", (9, 13): "P", (22, 12): "C"})
    roads = {(i % 44, i // 44) for i, in db.execute("SELECT ID FROM PlotRoutes")}
    case = dict(grid=(44, 26, (6, 12), (22, 12), (10, 12), cells),
                pt=False, ancient_roads=True, unroaded=cells.keys() - roads)
    path, visits = search(**case)
    print("Vanilla:", path, "arrivals at B:", visits)
    assert not path
    expected = [*range(534, 538), 581, *range(538, 551)]
    for active in (True, False):
        width, target, left, expand = search(**case, post_active=active, export_steps=True)
        result = solve(expand, width, 534, target, left)
        print("Multi-label, trading post", active, result)
        assert (result and result[0]) == (expected if active else None)


if __name__ == "__main__":
    with closing(sqlite3.connect(":memory:")) as db:
        build(db)
        if "--replay" in sys.argv:
            replay(db)
        with closing(sqlite3.connect(OUTPUT)) as dest:
            db.backup(dest)
        print(OUTPUT)
