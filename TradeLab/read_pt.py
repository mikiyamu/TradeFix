"""Read the most recent Portugal canal test. Do not infer results on incomplete data."""
import os,sys,json
from pathlib import Path
root=Path(__file__).resolve().parent
log=Path(os.environ['LOCALAPPDATA'])/"Firaxis Games/Sid Meier's Civilization VI/Logs/Lua.log"
def latest(text):
    sample=None
    for line in text.splitlines():
        if 'TLPT|' not in line: continue
        part=line.split('TLPT|',1)[1]
        data=dict(f.split('=',1) for f in part.split('|') if '=' in f)
        if part.startswith('BEGIN|'):sample=(data,{})
        elif sample and part.startswith('ROW|'):
            if not data.get('y','').isdigit() or int(data['y']) in sample[1]:sample=None
            else:sample[1][int(data['y'])]=data
        elif part=='END' and sample:sample[0]['complete']=True
    return sample

def verdict(sample):
    if not sample or not sample[0].get('complete'):return 'NO_COMPLETE_PT_SAMPLE'
    h,rows=sample
    if set(rows)!={4,10,16,22}:return 'CHECK_ROWS'
    if h['event']=='load':return 'WAIT_FOR_TURN'
    if h.get('active')!='0':return 'CHECK_ACTIVE'
    if not h.get('capacity','').isdigit() or int(h['capacity'])<1:return 'CHECK_CAPACITY'
    for y,r in rows.items():
        if r.get('contact')!='true':return 'CHECK_CONTACT_OR_REVEAL'
        if r.get('layout')!='true' or r.get('road')!='-1':return 'CHECK_MAP'
        if r.get('rules')!='true' or r.get('player')!='1':return 'CHECK_RULES'
        if r.get('canFree') not in ('true','false') or r.get('can')!=r.get('canFree'):return 'CHECK_ELIGIBILITY'
        if r.get('can')=='false':
            if r.get('path')!='none':return 'CHECK_CACHED_PATH'
        else:
            path=r.get('path','').split(',')
            if not all(i.isdigit() for i in path) or path[0]!=str(44*y+6) or path[-1]!=str(44*y+11):
                return 'CHECK_PATH'
    if rows[16]['can']!='true':return 'WATER_CONTROL_FAILED'
    if rows[4]['can']!='true':return 'CANAL_CONTROL_FAILED'
    if rows[10]['can']=='true':return 'NO_LOSS_OBSERVED'
    if rows[10].get('op')!='false':return 'CHECK_TRADER'
    if rows[22]['can']!='true':return 'COST_CONTROL_FAILED'
    for y in (4,16,22):
        expected=[44*y+x for x in (6,50,51,8,9,10,11)]
        if rows[y]['path']!=','.join(map(str,expected)):return 'CHECK_ALTERNATE_PATH'
    return 'PT_PATTERN_OBSERVED'

if __name__=='__main__':
    sample=latest((Path(sys.argv[1]) if len(sys.argv)>1 else log).read_text(encoding='utf-8-sig',errors='replace'))
    if sample:
        print(sample[0])
        for y,v in sample[1].items():print(y,v)
    print(verdict(sample))
