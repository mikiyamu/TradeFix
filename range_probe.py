"""Offline XP2 range check. No game process, no writes to game files.
Requires pefile and unicorn. External map/plot/city lookups are synthetic.
C=endpoint city (dual), H=destination harbor (water), L=land, W=water.
A=origin harbor, T=intermediate city, F=intermediate harbor,
D=canal district, B=Panama wonder tile (assumed dual unless specified).
"""
import hashlib, os, sqlite3, struct, sys, tempfile
from pathlib import Path
from collections import deque
import pefile
sys.path.append(str(Path(tempfile.gettempdir())/'siv6-probe-deps'))
from unicorn import Uc, UC_ARCH_X86, UC_MODE_64, UC_HOOK_CODE
from unicorn.x86_const import *

def map_route(path):
    db=sqlite3.connect(path.resolve().as_uri()+'?mode=ro',uri=True)
    w,h,wrap=db.execute('select Width,Height,WrapX from Map').fetchone()
    city=dict(db.execute('select Owner,Plot from Cities'))
    start,end=city[0],city[1]
    seen={r[0] for r in db.execute('select ID from RevealedPlots where Player=0')}
    coast={i for i, in db.execute("select ID from Plots where TerrainType='TERRAIN_COAST' and IsImpassable=0")}
    db.close()
    def adjacent(i):
        y,x=divmod(i,w)
        for dx,dy in ((1,0),(-1,0),(y%2,1),(y%2-1,1),(y%2,-1),(y%2-1,-1)):
            xx=x+dx
            if wrap: xx%=w
            if 0<=xx<w and 0<=y+dy<h: yield (y+dy)*w+xx
    def shortest(allowed):
        q=deque([start]); parent={start:None}
        while q:
            a=q.popleft()
            if a==end:
                route=[]
                while a is not None:
                    route.append(a); a=parent[a]
                return route[::-1]
            for b in adjacent(a):
                if b not in parent and b in allowed:
                    parent[b]=a; q.append(b)
        return []
    full=shortest(coast|{end})
    print('Map',path.name,'cities',[(i%w,i//w) for i in (start,end)],'revealed',len(seen),
          'destination revealed',end in seen,'known route',bool(shortest((coast|{end})&seen)))
    print('Unrestricted terrain distance',len(shortest(set(range(w*h))))-1,
          'coast-only steps',len(full)-1,'water tiles',len(full)-2)
    return len(full)-2

dll=Path(os.environ.get("CIV6_XP2_DLL", r"D:\SteamLibrary\steamapps\common\Sid Meier's Civilization VI\DLC\Expansion2\Binaries\Win64\GameCore_XP2_FinalRelease.dll"))
if not dll.is_file():
    raise FileNotFoundError("Set CIV6_XP2_DLL to your local GameCore_XP2_FinalRelease.dll")
data=dll.read_bytes()
if hashlib.sha256(data).hexdigest()!='4de40abf7c739f53c1f3f825863ace84dc220e5a42d87620e56fceaf3fbd4dc8':
    raise ValueError('Unsupported DLL build')
image=pefile.PE(data=data,fast_load=True).get_memory_mapped_image()
u=Uc(UC_ARCH_X86,UC_MODE_64)
u.mem_map(0x392000,8192)
u.mem_write(0x392000,image[0x392000:0x394000])
u.mem_map(0x10000,0x20000)
ctx,prev,nxt,stack=0x11000,0x12000,0x13000,0x28000
u.mem_write(0x10000,struct.pack("<Q",0x10000))
def put(addr,num,n=4):
    u.mem_write(addr,(num%(1<<(8*n))).to_bytes(n,'little'))
def mock(u,pc,size,_):
    # Only external calls are intercepted. The DLL executes all range branches.
    if pc in answers:
        u.reg_write(UC_X86_REG_RAX,answers[pc])
        u.reg_write(UC_X86_REG_RIP,pc+size)
    elif image[pc]==0xe8 or image[pc]==0xff and image[pc+1]&56==16:
        raise ValueError('unmocked call '+hex(pc))
u.hook_add(UC_HOOK_CODE,mock,begin=0x3921c0,end=0x392450)
def run(route,portugal=True,water=45,center='dual',harbor='water',post=False,
        *, limit_from=None, panama='dual', single_step=None):
    """limit_from selects predecessor types subject to Portugal's cap.

    None retains the game rule. 'dual' selects by domain, not district type.
    Only the permission input changes per step,
    leaving the initial range, domain change and refuel inputs intact.
    """
    domains={'W':'water','H':harbor,'A':harbor,'F':harbor,'L':'land',
             'C':center,'T':center,'D':'dual','B':panama}
    embark='CHAFT'
    base=3 if portugal else 15
    remain=base
    values=[]
    for i,(a,b) in enumerate(zip(route,route[1:])):
        if single_step is not None:
            if i != single_step[0]:continue
            remain=single_step[1]
        def domain(k): return domains[k]
        swap={domain(a),domain(b)}=={'land','water'}
        if swap and a not in embark and b not in embark:return values+['no embark']
        put(ctx+0x1b8,0,8)
        if limit_from == 'dual':
            capped=portugal and domain(a)=='dual' and domain(b)=='land'
        else:
            capped=portugal and (limit_from is None or a in limit_from)
        put(ctx+0x1a2,int(not capped),1)
        for j,r in enumerate((base,base,water,3)):put(ctx+0x1a4+4*j,r)
        put(prev+0x28,remain*256)
        put(prev+0x30,i,2);put(nxt+0x30,i+1,2)
        put(ctx+0xd0,0);put(ctx+0xd8,len(route)-1)
        city_x=0 if i==0 or a=='A' else i if a in 'TF' else len(route)-1
        put(0x19000+0xc0,city_x)
        put(0x18000+0xe1,128 if a in embark else 0,1)
        global answers
        answers={0x392294:0x14000,0x3922a5:0x15000,0x3922b2:int(swap),
                 0x3922d7:int(domain(b)=='land'),0x3922ee:0x16000,
                 0x39231c:0x17000 if a in embark+'D' else 0,0x392335:0x18000,
                 0x392353:0x19000,0x392371:int(post if isinstance(post,bool) else a in post),
                 0x3923d0:int(domain(b)=='land'),
                 0x3923e4:int(domain(b)=='water')}
        put(stack+0x28,ctx,8)
        for reg,v in [(UC_X86_REG_RSP,stack),(UC_X86_REG_RCX,0x10000),
                      (UC_X86_REG_RDX,prev),(UC_X86_REG_R8,nxt)]:u.reg_write(reg,v)
        u.emu_start(0x3921c0,0x392450,count=300)
        assert u.reg_read(UC_X86_REG_RIP)==0x392450
        remain=struct.unpack('<i',u.mem_read(ctx+0x1c8,4))[0]//256
        values.append(remain)
        u.reg_write(UC_X86_REG_R13,ctx)
        u.reg_write(UC_X86_REG_RBX,0)
        u.emu_start(0x3933fc,0x393408,count=4)
        accepted=u.reg_read(UC_X86_REG_EAX)
        assert accepted==int(remain>=0)
        if not accepted:break
    return values


def check_canal_only():
    """Compare distance only. A successful trace does not establish map legality."""
    cases = [
        ('origin harbor r3', 'CLLAWWC', {}, [2,0,-1], [2,1,0,44,43,42]),
        ('target harbor r3', 'CWHLLC', {}, [44,43,2,0,-1], [44,43,2,1,0]),
        ('canal directly to city', 'CWWDC', {}, [44,43,42,41], [44,43,42,41]),
        ('side exit', 'CWWDLC', {}, [44,43,42,0,-1], [44,43,42,0,-1]),
        ('transit city', 'CWTLLLLC', {}, [44,43,0,-1], [44,43,42,41,40,39,38]),
        ('transit city with post', 'CWTLLLLC', {'post': True}, [44,43,2,0,-1], [44,43,2,1,0,-1]),
        ('transit harbor', 'CWFLLLLC', {}, [44,43,0,-1], [44,43,0,-1]),
        ('Panama dual exit', 'CWDBLLLLC', {}, [44,43,42,0,-1], [44,43,42,41,40,39,38,37]),
        ('Panama canal exit', 'CWDBDLLLLC', {}, [44,43,42,41,0,-1], [44,43,42,41,0,-1]),
        ('land four steps', 'CLLLC', {}, [2,0,-1], [2,1,0,-1]),
    ]
    for name,route,opts,expected,alternative in cases:
        baseline=run(route,**opts)
        modified=run(route,limit_from='D',**opts)
        assert (baseline,modified)==(expected,alternative), (name,baseline,modified)
        print(name,baseline,'->',modified)
    # Changing just the assumed domain can invalidate these two counterexamples.
    for domain in ('land','water'):
        assert run('CWTLLLLC',center=domain,limit_from='D')[-1]==-1
        assert run('CWDBLLLLC',panama=domain,limit_from='D')[-1] in (-1,'no embark')
    assert run('CWDBLLLLC',limit_from='DB')[-1]==-1
    print('PASS: canal-only cap, 10 pairs and 5 sensitivity checks')


def check_dual_exit():
    """Only the synthetic land-permission input changes, not the game DLL."""
    def candidate(route, **options):
        return run(route,limit_from='dual',**options)

    def passes(values):
        return isinstance(values[-1],int) and values[-1]>=0

    cases=[
        ('origin r3','CLLAWWC',False,False,[2,1,0,44,43,42]),
        ('destination r3','CWHLLC',False,False,[44,43,2,1,0]),
        ('direct canal','CWWDC',False,True,[44,43,42,41]),
        ('canal side','CWWDLC',False,False,[44,43,42,0,-1]),
        ('Panama side','CWDBLC',False,False,[44,43,42,0,-1]),
        ('Panama via canal','CWDBDLC',False,False,[44,43,42,41,0,-1]),
        ('transit city','CWTLLLLC',False,False,[44,43,0,-1]),
        ('transit city with post','CWTLLLLC','T',False,[44,43,2,1,0,-1]),
        ('transit harbor','CWFLLC',False,False,[44,43,0,-1]),
        ('transit harbor with post','CWFLLC','F',False,[44,43,2,1,0]),
        ('embark via transit post','CLLFWWC','F',False,[2,1,0,44,43,42]),
        ('land three steps','CLLC',False,False,[2,1,0]),
        ('land four steps','CLLLC',False,False,[2,1,0,-1]),
        ('canal in harbor approach','CWHDLC',False,False,[44,43,2,0,-1]),
    ]
    for name,route,post,original_ok,expected in cases:
        before=run(route,post=post)
        after=candidate(route,post=post)
        assert passes(before)==original_ok and after==expected,(name,before,after)
        print(name,before,'->',after)

    count=0
    for center in ('dual','land'):
        for harbor in ('dual','water','land'):
            for post in (False,True):
                opts=dict(center=center,harbor=harbor,post=post)
                for distance in range(1,5):
                    land='L'*(distance-1)
                    for route in ('C'+land+'AWWC','CWWH'+land+'C'):
                        result=candidate(route,**opts)
                        assert passes(result)==(distance<=3),(route,opts,result)
                        count+=1
    for domain in ('dual','water','land'):
        assert not passes(candidate('CWDBLLLLC',panama=domain))
        assert not passes(candidate('CWTLLLLC',center=domain))
    print('PASS: dual exit',len(cases),'pairs,',count,'harbor variants, 6 domain checks')


if __name__=='__main__':
    lengths={44,45,46}
    if len(sys.argv)>1:
        lengths.add(map_route(Path(sys.argv[1])))
    for k in sorted(lengths):
        print('water',k,'last three',run('C'+'W'*k+'C')[-3:])
    for r in ('CLLC','CWWC','CWWHC','CWWHLC','CWWHLLC','CLLHWWC','CWWLC'):
        print(r,'PT',run(r),'PT land center',run(r,center='land'),'normal',run(r,False,30))
    for center in ('dual','land'):
        for harbor in ('dual','water','land'):
            for post in (False,True):
                for pt in (False,True):
                    for dist in (1,2,3):
                        r='CWWH'+'L'*(dist-1)+'C'
                        out=run(r,pt,45 if pt else 30,center,harbor,post)
                        assert (out[-1]<0)==(pt and dist==3), (r,out)
                        if dist==3 and pt: assert out[-3:]==[2,0,-1]
    for pt,limit in ((False,30),(True,45)):
        for steps in (limit-1,limit,limit+1):
            out=run('C'+'W'*(steps-1)+'C',pt,limit)
            assert out[-1]==limit-steps
    print('PASS: 72 harbor and 6 water boundary cases')
    check_canal_only()
    check_dual_exit()
