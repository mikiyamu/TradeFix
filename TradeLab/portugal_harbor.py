"""Build the harbor experiment from the tracked four-trader Portugal map."""
from pathlib import Path
import sqlite3

from four_traders import verify

root = Path(__file__).resolve().parent
source = root / 'TradeLab_Portugal.Civ6Map'
dest = root / 'TradeLab_Portugal_Harbor.Civ6Map'
uid = 'A7DC845D-3E5A-46D7-BD51-F5667FA49E8B'
rows = (4, 10, 16, 22)


def check(db):
    verify(db, rows, (4, 16))
    assert db.execute("SELECT Value FROM MetaData WHERE Name='ID'").fetchone() == (uid,)
    water = {p for p, in db.execute("SELECT ID FROM Plots WHERE TerrainType='TERRAIN_COAST'")}
    harbors = dict(db.execute("""SELECT d.CityID,d.Plot FROM Districts d
        JOIN PlotOwners o ON o.ID=d.Plot AND o.CityOwner=d.CityID AND o.Owner=1
        WHERE d.DistrictType='DISTRICT_HARBOR'"""))
    assert len(harbors) == 2
    assert not db.execute("SELECT 1 FROM Districts WHERE DistrictType='DISTRICT_CANAL'").fetchone()
    for y, ring in zip(rows, (0, 3, 2, 0)):
        city = 44*y + 11
        adjacent = (-45, -44, -1, 1, 43, 44)  # even row
        assert any(city+i in water for i in adjacent) == (y == 4)
        assert (city in harbors) == bool(ring)
        if ring:
            plot = harbors[city]
            py, px = divmod(plot, 44)
            dq = px - py//2 - (11 - y//2)
            dr = py - y
            assert plot in water and max(abs(dq), abs(dr), abs(dq+dr)) == ring
        assert all(44*y+x in water for x in (7, 8))
        assert all((44*y+x in water) == (y == 4) for x in (9, 10))


def portugal_template(map_id, title, chinese):
    db = sqlite3.connect(':memory:')
    src = sqlite3.connect(source.as_uri()+'?mode=ro', uri=True)
    src.backup(db)
    src.close()
    old, = db.execute("SELECT Value FROM MetaData WHERE Name='ID'").fetchone()
    for table in ('MetaData', 'ModProperties', 'ModSettings_Properties', 'ModText'):
        col = 'ID' if table == 'ModText' else 'Value'
        db.execute(f"UPDATE {table} SET {col}=replace(replace({col},?,?),?,?)",
                   (old, map_id, old.replace('-', ''), map_id.replace('-', '')))
    db.execute("UPDATE MetaData SET Value=? WHERE Name='DisplayName'", (title,))
    for lang, name in [('en_US', title), ('zh_Hans_CN', chinese)]:
        db.execute("UPDATE ModText SET Value=? WHERE Language=? AND ID NOT LIKE '%DESCRIPTION'", (name, lang))

    db.execute("DELETE FROM Districts WHERE DistrictType='DISTRICT_CANAL'")
    db.execute("DELETE FROM PlotFeatures")
    db.execute("INSERT INTO PlayerAttributes VALUES (1,'Tech','TECH_CELESTIAL_NAVIGATION','100')")
    return db


def build():
    db = portugal_template(uid, 'Trade Lab - Portugal Harbor', '商路实验室 - 葡萄牙三环港口')
    for y in rows:
        base = 44*y
        city = base+11
        # Same shoreline for all inland targets. Keep the water bodies separate.
        sea = {base+7, base+8, base-44+7, base-44+8, base-44+9}
        sea.update(base+44*dy+x for dy in (1, 2) for x in range(5, 9))
        if y == 4:
            sea.update((base+9, base+10))
        db.executemany("UPDATE Plots SET TerrainType='TERRAIN_COAST',ContinentType='',IsImpassable=0 WHERE ID=?",
                       [(p,) for p in sea])
        if y != 4:
            db.execute("UPDATE Plots SET TerrainType='TERRAIN_GRASS',ContinentType='CONTINENT_AFRICA' WHERE ID IN (?,?)",
                       (base+9, base+10))
        # Transfer the old canal tile and connect it to Egypt through the second ring.
        db.executemany("INSERT OR REPLACE INTO PlotOwners VALUES (?,1,?,?)",
                       [(p, city, city) for p in (base+8, base+9, base-44+9)])
        if y in (10, 16):
            db.execute("INSERT INTO Districts VALUES ('DISTRICT_HARBOR',?,?)",
                       (city, base+8 if y == 10 else base-44+9))
    save_map(db, dest, check)


def save_map(db, dest, check):
    check(db)
    db.commit()
    if dest.exists():
        prev = sqlite3.connect(dest.as_uri()+'?mode=ro', uri=True)
        check(prev)
        prev.close()
    target = sqlite3.connect(dest)
    db.backup(target)
    check(target)
    target.close()
    db.close()
    print(dest)


if __name__ == '__main__':
    build()
