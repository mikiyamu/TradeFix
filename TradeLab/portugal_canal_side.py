"""Portugal trade experiment and optional matching Rome control."""
import argparse
from four_traders import verify
from portugal_harbor import portugal_template, root, rows, save_map

dest = root / 'TradeLab_Portugal_CanalSide.Civ6Map'
uid = 'F6B9C183-F2AF-41A7-8151-DBBB0CDA2DD0'
rome_dest = root / 'TradeLabRomeCanalSide' / 'TradeLab_Rome_CanalSide.Civ6Map'
rome_uid = '405FD8CA-332A-40B4-9839-517421CB7E28'


def neighbors(i):
    shift = (i//44) % 2
    return {i-1, i+1, i-45+shift, i-44+shift, i+43+shift, i+44+shift}


def check(db, rome=False):
    verify(db, rows, (4, 16, 22) if rome else (4, 16))
    expected = rome_uid if rome else uid
    assert db.execute("SELECT Value FROM MetaData WHERE Name='ID'").fetchone() == (expected,)
    assert db.execute("SELECT * FROM ModSettings").fetchall() == [('WorldBuilder', 'WORLDBUILDER')]
    assert db.execute("SELECT * FROM ModSettings_Items").fetchall() == [
        ('WorldBuilder', 'WORLDBUILDER', 'File', '[self]')]
    assert db.execute("SELECT * FROM Map").fetchone()[-1] == 'MAPSIZE_DUEL'
    assert db.execute("SELECT LeaderType FROM Players WHERE ID IN (0,1) ORDER BY ID").fetchall() == [
        ('LEADER_TRAJAN' if rome else 'LEADER_JOAO_III',), ('LEADER_CLEOPATRA',)]
    if rome:
        assert db.execute("SELECT Value FROM PlayerAttributes WHERE ID=0 AND Name='TECH_CELESTIAL_NAVIGATION'").fetchone() == ('100',)
    water = {i for i, in db.execute("SELECT ID FROM Plots WHERE TerrainType='TERRAIN_COAST'")}
    land = {i for i, in db.execute("SELECT ID FROM Plots WHERE TerrainType='TERRAIN_GRASS'")}
    visible = {i for i, in db.execute("SELECT ID FROM RevealedPlots WHERE Player=0")}
    districts = db.execute("""SELECT d.Plot,d.DistrictType,d.CityID,o.CityOwner,o.Owner
        FROM Districts d LEFT JOIN PlotOwners o ON o.ID=d.Plot
        WHERE d.DistrictType IN ('DISTRICT_CANAL','DISTRICT_HARBOR')""").fetchall()
    assert len(districts) == 4
    for y in rows:
        city = 44*y+11
        gate = city-1 if y == 4 else city-2
        assert not neighbors(city) & water
        assert set(range(city-4, gate)) <= water
        assert set(range(gate, city+1)) <= land
        assert neighbors(gate) | set(range(city-5, city+3)) <= visible
        # The bend connects west and southeast. Its east neighbor must stay dry.
        mouths = {gate-1} if y == 4 else {gate-1, gate-44}
        assert neighbors(gate) & water == mouths
        assert neighbors(gate) - mouths <= land
        if y != 16:
            assert (gate, 'DISTRICT_CANAL', city, city, 1) in districts
        if y == 22:
            assert (city+2, 'DISTRICT_HARBOR', city, city, 1) in districts
            assert city+2 in water and not neighbors(city+2) & water


def build(rome=False):
    if rome:
        db = portugal_template(rome_uid, 'Trade Lab - Rome Canal Side', '商路实验室 - 罗马运河侧面上岸')
        db.execute("""UPDATE Players SET CivilizationType='CIVILIZATION_ROME', LeaderType='LEADER_TRAJAN',
            AgendaType='AGENDA_OPTIMUS_PRINCEPS', Color='LEADER_TRAJAN' WHERE ID=0""")
        db.execute("DELETE FROM ModDependencies WHERE ID='FFDF4E79-DEE2-47BB-919B-F5739106627A'")
        db.execute("UPDATE ModText SET Value=replace(replace(Value,'Joao III','Trajan'),'若昂三世','图拉真')")
        for y, name in zip(rows, ('OSTIA','ROME','CUMAE','ANTIUM')):
            db.execute("UPDATE Cities SET Name=? WHERE Plot=?", ('LOC_CITY_NAME_'+name, 44*y+6))
        # Match Portugal's early embarkation and first-contact capacity.
        db.execute("INSERT INTO PlayerAttributes VALUES (0,'Tech','TECH_CELESTIAL_NAVIGATION','100')")
        db.execute("INSERT INTO Districts VALUES ('DISTRICT_COMMERCIAL_HUB',974,973)")
        db.execute("INSERT INTO Buildings VALUES ('BUILDING_MARKET',973)")
    else:
        db = portugal_template(uid, 'Trade Lab - Portugal Canal Side', '商路实验室 - 葡萄牙运河侧面上岸')
    for y in rows:
        city = 44*y+11
        gate = city-1 if y == 4 else city-2
        sea = set(range(city-4, gate))
        sea.update(44*(y+dy)+x for dy in (1, 2) for x in range(4, 8))
        sea.update((city-44-5, city-44-4))
        if y != 4:
            sea.add(gate-44)
        if y == 22:
            sea.add(city+2)
        for i in neighbors(gate) | sea | {gate}:
            terrain = ('TERRAIN_COAST', '') if i in sea else ('TERRAIN_GRASS', 'CONTINENT_AFRICA')
            db.execute("UPDATE Plots SET TerrainType=?, ContinentType=?, IsImpassable=0 WHERE ID=?",
                       (*terrain, i))
        for i in (city-2, city-2-44, city+2):
            db.execute("INSERT OR REPLACE INTO PlotOwners VALUES (?,1,?,?)", (i, city, city))
        if y != 16:
            db.execute("INSERT INTO Districts VALUES ('DISTRICT_CANAL',?,?)", (city, gate))
        if y == 22:
            db.execute("INSERT INTO Districts VALUES ('DISTRICT_HARBOR',?,?)", (city, city+2))
    save_map(db, rome_dest if rome else dest, lambda conn: check(conn, rome))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--rome', action='store_true', help='Build the Trajan control map')
    build(parser.parse_args().rome)
