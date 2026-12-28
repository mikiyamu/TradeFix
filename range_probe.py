"""Offline XP2 range check. No game process, no writes to game files.
Requires pefile and unicorn. External map/plot/city lookups are synthetic.
C=endpoint city (dual), H=destination harbor (water), L=land, W=water.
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
def run(route,portugal=True,water=45,center='dual',harbor='water',post=False):
    base=3 if portugal else 15
    remain=base
    values=[]
    for i,(a,b) in enumerate(zip(route,route[1:])):
        def domain(k): return {'W':'water','H':harbor,'L':'land','C':center}[k]
        swap={domain(a),domain(b)}=={'land','water'}
        if swap and a not in 'CH' and b not in 'CH':return values+['no embark']
        put(ctx+0x1b8,0,8)
        put(ctx+0x1a2,int(not portugal),1)
        for j,r in enumerate((base,base,water,3)):put(ctx+0x1a4+4*j,r)
        put(prev+0x28,remain*256)
        put(prev+0x30,i,2);put(nxt+0x30,i+1,2)
        put(ctx+0xd0,0);put(ctx+0xd8,len(route)-1)
        put(0x19000+0xc0,0 if i==0 else len(route)-1)
        put(0x18000+0xe1,128 if a in 'CH' else 0,1)
        global answers
        answers={0x392294:0x14000,0x3922a5:0x15000,0x3922b2:int(swap),
                 0x3922d7:int(domain(b)=='land'),0x3922ee:0x16000,
                 0x39231c:0x17000 if a in 'CH' else 0,0x392335:0x18000,
                 0x392353:0x19000,0x392371:int(post),0x3923d0:int(domain(b)=='land'),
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
