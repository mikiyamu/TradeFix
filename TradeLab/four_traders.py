"""Set up the four-corridor WorldBuilder maps without changing game rules."""
from pathlib import Path
import sqlite3


def configure(db):
    civ, = db.execute("SELECT CivilizationType FROM Players WHERE ID=0").fetchone()
    # Keep the original traders' IDs and the Portuguese scout (ID 2).
    if civ == 'CIVILIZATION_ROME':
        rows = (6, 12, 18, 22)
        extra = ((3, 6), (4, 18))
        markets = (6, 18, 22)
        db.execute("UPDATE Cities SET Name='塔兰托' WHERE Owner=0 AND Plot=990")
    elif civ == 'CIVILIZATION_PORTUGAL':
        rows = (4, 10, 16, 22)
        extra = ((3, 4), (4, 16), (5, 22))
        markets = (4, 16)
    else:
        raise ValueError(civ)
    assert db.execute("SELECT Width,Height FROM Map").fetchone() == (44, 26)
    # Upgrades can also be applied to copies of the previous two maps.
    for unit, y in extra:
        db.execute("INSERT OR IGNORE INTO Units VALUES (?, 'UNIT_TRADER', 0, ?, NULL)",
                   (unit, 44*y+6))
    for y in markets:
        center = 44*y+6
        # Western dead end, already owned. Building.Plot is the district tile.
        db.execute("INSERT OR IGNORE INTO Districts VALUES ('DISTRICT_COMMERCIAL_HUB', ?, ?)",
                   (center, center-1))
        db.execute("INSERT OR IGNORE INTO Buildings VALUES ('BUILDING_MARKET', ?)", (center-1,))
    verify(db, rows, markets)


def verify(db, rows, markets):
    traders = db.execute("""SELECT u.Plot FROM Units u JOIN Cities c ON c.Plot=u.Plot
        WHERE u.UnitType='UNIT_TRADER' AND u.Owner=0 AND c.Owner=0 ORDER BY u.Plot""").fetchall()
    assert traders == [(44*y+6,) for y in rows]
    assert db.execute("SELECT count(*) FROM Units WHERE UnitType='UNIT_TRADER'").fetchone() == (4,)
    hubs = db.execute("""SELECT d.CityID,d.Plot FROM Districts d
        JOIN Buildings b ON b.Plot=d.Plot AND b.BuildingType='BUILDING_MARKET'
        JOIN PlotOwners o ON o.ID=d.Plot AND o.CityOwner=d.CityID AND o.Owner=0
        JOIN Plots p ON p.ID=d.Plot AND p.TerrainType='TERRAIN_GRASS' AND p.IsImpassable=0
        WHERE d.DistrictType='DISTRICT_COMMERCIAL_HUB' ORDER BY d.CityID""").fetchall()
    assert hubs == [(44*y+6, 44*y+5) for y in markets]
    assert db.execute("""SELECT 1 FROM PlayerAttributes WHERE ID=0 AND Type='Civic'
        AND Name='CIVIC_FOREIGN_TRADE' AND Value='100'""").fetchone()
    if rows[0] == 4:
        assert db.execute("SELECT Plot FROM Units WHERE UnitType='UNIT_SCOUT' AND Owner=0").fetchall() == [(539,)]
    else:
        assert db.execute("SELECT Name FROM Cities WHERE Plot=990").fetchone() == ('塔兰托',)
    # Foreign Trade + one per market + João III's first major-civ contact.
    civ, = db.execute("SELECT CivilizationType FROM Players WHERE ID=0").fetchone()
    assert 1 + len(hubs) + int(civ == 'CIVILIZATION_PORTUGAL') == 4
    assert not db.execute('PRAGMA foreign_key_check').fetchall()
    assert db.execute('PRAGMA integrity_check').fetchone() == ('ok',)


if __name__ == '__main__':
    for name in ('Rome_Combined', 'Portugal'):
        path = Path(__file__).with_name('TradeLab_'+name+'.Civ6Map')
        with sqlite3.connect(path.as_uri()+'?mode=rw', uri=True) as db:
            configure(db)
        db.close()
        print(path.name, 'OK')
