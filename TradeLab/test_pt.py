from read_pt import latest,verdict,root
from subprocess import run
from copy import deepcopy
s=run(['texlua','TradeLab/test_pt.lua'],cwd=root.parent,capture_output=True,text=True,check=True).stdout
sample=latest(s)
side=latest(s.replace('TLPT|','CANAL|').replace('TLPTSIDE|','TLPT|'))
assert side[0]['complete']
assert {y:r['case'] for y,r in side[1].items()}=={4:'direct',10:'side',16:'noCanal',22:'sideHarbor'}
assert all(r['layout']=='true' for r in side[1].values())
rome=latest(s.replace('TLPT|','CANAL|').replace('TLROMESIDE|','TLPT|'))
assert rome==side and 'TLROMESIDE|BEGIN' in s
harbor=latest(s.replace('TLPT|','CANAL|').replace('TLPTH|','TLPT|'))
assert harbor[0]['complete']
assert {y:r['case'] for y,r in harbor[1].items()}=={4:'coastal',10:'ring3',16:'ring2',22:'inland'}
assert all(r['layout']=='true' for r in harbor[1].values())
assert harbor[1][10]['op']=='false' and harbor[1][10]['path']=='none'
assert verdict(sample)=='PT_PATTERN_OBSERVED'
assert verdict(latest(s.split('TLPT|END')[0]))=='NO_COMPLETE_PT_SAMPLE'
for row,field,value,expect in [(0,'event','load','WAIT_FOR_TURN'),(0,'active','1','CHECK_ACTIVE'),(0,'capacity','0','CHECK_CAPACITY'),
    (4,'layout','false','CHECK_MAP'),(10,'contact','false','CHECK_CONTACT_OR_REVEAL'),(10,'road','0','CHECK_MAP'),
    (10,'op','unknown','CHECK_TRADER'),(10,'rules','false','CHECK_RULES'),(4,'path','none','CHECK_PATH'),
    (10,'path','446,451','CHECK_CACHED_PATH'),(22,'path','974,979','CHECK_ALTERNATE_PATH')]:
    h,rows=deepcopy(sample)
    (h if not row else rows[row])[field]=value
    assert verdict((h,rows))==expect,expect
for y,expected in [(4,'CANAL_CONTROL_FAILED'),(16,'WATER_CONTROL_FAILED'),(22,'COST_CONTROL_FAILED')]:
    h,rows=deepcopy(sample)
    rows[y].update(can='false',canFree='false',path='none')
    assert verdict((h,rows))==expected
print('PASS: mock Portugal Lua monitor + 15 negative controls')
