"""Read the most recent completed Trade Lab snapshot from a Civ VI Lua log."""
import os,sys
from pathlib import Path
def parse(text):
    current=None
    result=None
    for line in text.splitlines():
        if 'TLROME|' not in line:continue
        msg=line.split('TLROME|',1)[1]
        fields=dict(x.split('=',1) for x in msg.split('|') if '=' in x)
        if msg.startswith('BEGIN|'):current={'header':fields,'rows':{}}
        if current is not None and msg.startswith('ROW|'):
            current['rows'][int(fields['y'])]=fields
        if msg=='END' and current is not None:
            result=current
            current=None
    return result
def classify(snap):
    if not snap:return 'NO_COMPLETE_SAMPLE'
    rows=snap['rows']
    header=snap['header']
    combined=header.get('variant')=='combined'
    if set(rows)!=({6,12,18,22} if combined else {6,12,18}):return 'MISSING_ROW'
    b=rows[12]
    if b.get('paired')=='true':
        if not header.get('active','').isdigit() or int(header['active'])<1:return 'CHECK_ACTIVE_ROUTES'
        return 'B_ACTIVE' if b.get('position') in b.get('path','').split(';') and b.get('unit','').isdigit() else 'B_ACTIVE_VERIFY_UNIT'
    if header.get('active')!='0':return 'CHECK_ACTIVE_ROUTES'
    if header.get('variant')=='unknown':return 'CHECK_MAP'
    hill=header.get('variant')=='hill'
    for y,r in rows.items():
        if r.get('post')!=('none' if y==18 else 'true'):return 'CHECK_TRADING_POST'
        if r.get('rulesFree')!='true':return 'CHECK_RULES'
        unroaded=(hill and y==12) or (combined and y==22)
        if r.get('missingRoad')!=('1' if unroaded else '0'):return 'CHECK_MAP'
        if any(r.get(k)!='0' for k in ('hidden','bad')):return 'CHECK_MAP'
    signature=tuple(rows[y]['canFree'] for y in (6,12,18))
    if combined:
        points=rows[22].get('path','').split(';')
        if rows[22].get('canFree')!='true' or len(points)!=18 or points[0]!='6,22' or points[-1]!='22,22' or '9,23' not in points:
            return 'CHECK_HILL_PATH'
    if hill:
        if signature==('true','false','false'):return 'HILL_STILL_BLOCKED'
        if signature!=('true','true','false'):return 'CHECK_CONTROLS'
        points=b.get('path','').split(';')
        if len(points)!=18 or points[0]!='6,12' or points[-1]!='22,12' or '9,13' not in points:return 'CHECK_HILL_PATH'
        if b.get('paired')!='false':return 'CHECK_ACTIVE_ROUTES'
        if b.get('op')=='true' and b.get('can')=='true':return 'HILL_OPERATION_ALLOWED'
        return 'HILL_PATH_ONLY'
    if signature==('true','false','false'):return 'REPRODUCED_BEHAVIOR'
    if signature==('true','true','false'):return 'NO_LOSS_OBSERVED'
    return 'CHECK_CONTROLS'
if __name__=='__main__':
    path=Path(sys.argv[1]) if len(sys.argv)>1 else Path(os.environ['LOCALAPPDATA'])/"Firaxis Games/Sid Meier's Civilization VI/Logs/Lua.log"
    text=path.read_text(encoding='utf-8-sig',errors='replace')
    for line in text.splitlines():
        if 'TLROME|' in line:print(line)
    print(classify(parse(text)))
