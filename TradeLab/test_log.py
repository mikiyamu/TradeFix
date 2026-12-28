from read_log import parse,classify
import subprocess
from pathlib import Path
raw=subprocess.run(['texlua','TradeLab/test_monitor.lua'],cwd=Path(__file__).resolve().parent.parent,capture_output=True,text=True,check=True).stdout
for msg,want in [(raw,'REPRODUCED_BEHAVIOR'),(raw.split("TLROME|END")[0],'NO_COMPLETE_SAMPLE'),(raw.replace('post=true','post=false'),'CHECK_TRADING_POST'),(raw.replace('hidden=0','hidden=1'),'CHECK_MAP'),(raw.replace('active=0','active=1'),'CHECK_ACTIVE_ROUTES'),(raw.replace('rulesFree=true','rulesFree=false'),'CHECK_RULES'),(raw.replace('canFree=false','canFree=true',1),'NO_LOSS_OBSERVED')]:
    assert classify(parse(msg))==want,(classify(parse(msg)),want)
print('7 parser checks passed')
hill=subprocess.run(['texlua','TradeLab/test_monitor.lua','hill'],cwd=Path(__file__).resolve().parent.parent,capture_output=True,text=True,check=True).stdout
preview=hill.split('TLROME|END')[0]+'TLROME|END'
for sample,want in [(preview,'HILL_OPERATION_ALLOWED'),(preview.replace('op=true','op=false'),'HILL_PATH_ONLY'),
        (hill,'B_ACTIVE'),(hill.replace('position=8,13','position=99,99'),'B_ACTIVE_VERIFY_UNIT'),
        (preview.replace('9,13;',''),'CHECK_HILL_PATH'),(preview.replace('missingRoad=1','missingRoad=0'),'CHECK_MAP')]:
    assert classify(parse(sample))==want, (sample,want)
print('6 hill and active route checks passed')
combined=parse(raw)
combined['header']['variant']='combined'
assert classify(combined)=='MISSING_ROW'
control=parse(preview)['rows'][12].copy()
control['y']='22'
control['path']=control['path'].replace(',12',',22').replace(',13',',23')
combined['rows'][22]=control
assert classify(combined)=='REPRODUCED_BEHAVIOR'
combined['rows'][12]=dict(parse(preview)['rows'][12],missingRoad='0')
assert classify(combined)=='NO_LOSS_OBSERVED'
control['missingRoad']='0'
assert classify(combined)=='CHECK_MAP'
control.update(missingRoad='1',path='none')
assert classify(combined)=='CHECK_HILL_PATH'
print('5 combined map checks passed')
