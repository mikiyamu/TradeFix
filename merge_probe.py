"""Offline XP2 hex search using synthetic terrain. Run with python merge_probe.py."""
from range_probe import image, Uc, UC_ARCH_X86, UC_MODE_64, UC_HOOK_CODE
from unicorn.x86_const import *

def search(mode="both",pt=True,dual=True,short=False,land_cost=1,trace=False,parallel=False,
           tail=None,post_map=False,post_active=True,ancient_roads=False,
           export_steps=False,unroaded=(),tile_costs=None,grid=None,driver=None,blocked_edge=None,corridor=None):
    u=Uc(UC_ARCH_X86,UC_MODE_64)
    for base,size in [(0x57000,0xa000),(0x392000,8192),(0xb61000,4096),(0x9c0000,4096)]:
        u.mem_map(base,size)
        u.mem_write(base,image[base:base+size])
    u.mem_map(0x10000,0x30000)
    put=lambda a,v,n=8:u.mem_write(a,int(v).to_bytes(n,'little',signed=v<0))
    get=lambda a,n=8:int.from_bytes(u.mem_read(a,n),'little')
    R,W=u.reg_read,u.reg_write
    ctx,stack,table=0x11000,0x38000,0x13000
    target=3 if short or parallel else 4
    terrain={(0,0):'O',(target,0):'C',(2,0):'D' if dual else 'W'}
    if mode!='sea':terrain[1,0]='L'
    if mode!='land':terrain.update({(0,1):'W',(1,1):'W'})
    if not short:terrain[3,0]='W'
    if parallel:
        terrain={(0,0):'O',(3,0):'C'}
        if mode!='sea':terrain.update({(1,0):'L',(2,0):'L'})
        if mode!='land':terrain.update({(0,1):'W',(1,1):'W',(2,1):'W'})
    if tail is not None:
        target=2+tail
        terrain.update({(i,0):'W' for i in range(3,target)})
        terrain[target,0]='C'
    if post_map:
        target=16
        terrain={(i,0):'L' for i in range(1,target)}
        terrain.update({(0,0):'O',(target,0):'C',(2,1):'L',(3,1):'P'})
        if mode=='detour':del terrain[3,0]
        if mode=='direct':del terrain[3,1]
    width=max(5,target+1)
    height=2
    origin=(0,0)
    end=(target,0)
    focus=(4 if post_map else 2,0)
    if grid is not None:
        width,height,origin,end,focus,terrain=grid
        if not (2<=width<=128 and 2<=height<=96 and origin in terrain and end in terrain):
            raise ValueError('invalid map')
        target=end[1]*width+end[0]
        u.mem_map(0x1000000,0x200000)
        u.mem_map(0x1400000,0x400000)
    else:
        assert width<=32
    # Offset coordinates. D is a dual-domain tile without TradeEmbark.
    nodes={};plots={};pos={}
    for x in range(width):
        col=0x14000+x*0x200 if grid is None else 0x1000000+x*height*0x58
        put(table+8*x,col)
        for y in range(height):
            n=col+0x58*y
            pos[n]=(x,y);nodes[x,y]=n;plots[n]=(0x20000 if grid is None else 0x1400000)+0x100*(height*x+y)
            put(n+0x30,x,2);put(n+0x32,y,2);put(n+0x34,2,2);put(n+0x48,6,2)
            put(plots[n]+0x47,0 if ancient_roads and (x,y) not in unroaded else 0xff,1)
            put(plots[n]+0x2c,15 if terrain.get((x,y))=='W' else 0,2)
            put(plots[n]+0x14,5 if terrain.get((x,y)) in ('O','C','D','P') else 0,2)
    start=nodes[origin];goal=nodes[end];merge=nodes[focus]
    kind={p:terrain.get(pos[n],'#') for n,p in plots.items()}
    for off,val in {0:ctx,0x10:ctx,0x40:ctx,0x48:0x392d30,0x50:ctx,0x58:0x393100,
                    0x60:ctx,0x68:0x392cc0,0xc0:ctx,0xf0:start,0xf8:start,0x128:table}.items():
        put(ctx+off,val)
    base=3 if pt else 15
    for off,val in {0xc8:width,0xcc:height,0xd0:origin[0],0xd4:origin[1],0xd8:end[0],0xdc:end[1],0x1a4:base,0x1a8:base,
                    0x1ac:45 if pt else 30,0x1b0:3}.items():put(ctx+off,val,4)
    put(ctx+0x1a2,int(not pt),1);put(start+0x28,base*256,4);put(start+0x34,0,2)
    if ancient_roads:put(ctx+0x1b4,-1,4)
    put(0x27000+0xe1,128,1)
    visits=[]
    successors=[]
    coords={p:pos[n] for n,p in plots.items()}
    def hook(u,pc,size,_):
        def answer(v):
            W(UC_X86_REG_RAX,int(v));W(UC_X86_REG_RIP,pc+size)
        def jump(addr):W(UC_X86_REG_RIP,addr)
        if pc==0x58fa5: answer(R(UC_X86_REG_RDX)==end[0] and R(UC_X86_REG_R8)==end[1])
        elif pc==0x393135:answer(plots[R(UC_X86_REG_RDI)])
        elif pc==0x39314a:
            a,b=R(UC_X86_REG_R15),R(UC_X86_REG_RDI)
            put(R(UC_X86_REG_RSP)+0x80,R(UC_X86_REG_R14))
            W(UC_X86_REG_RBX,0)
            # Synthetic accessibility: no hidden cells, only designated tiles open.
            # A replay may further restrict the graph, never open a blocked edge.
            if not a and driver is not None:
                # Starting node has no predecessor. The supplied grid already checks its presence.
                W(UC_X86_REG_RAX,int(pos[b]==origin));jump(0x393408)
            elif pos[b] not in terrain or (blocked_edge is not None and a and
                                         (pos[a],pos[b]) == blocked_edge) or (corridor is not None and a and
                                         (pos[a],pos[b]) not in corridor):
                W(UC_X86_REG_RAX,0);jump(0x393408)
            else:jump(0x3932f2)
        elif pc==0x393331:answer(plots[R(UC_X86_REG_R15)])
        elif pc in (0x393362,0x39336d):answer(0xffffffff)
        elif pc in (0x3929a9,0x392a29,0x392e00):answer(kind[R(UC_X86_REG_RCX)] in ('O','C','D','P'))
        elif pc in (0x3929b6,0x3929d0,0x392a36,0x392a50,0x392e0d,0x39335c):answer(R(UC_X86_REG_RCX))
        elif pc==0x60839:answer(0x29000)
        elif pc in (0x392294,0x3922a5,0x392d67,0x392d7f):
            n=R({0x392294:UC_X86_REG_RSI,0x3922a5:UC_X86_REG_R14,0x392d67:UC_X86_REG_RBP,0x392d7f:UC_X86_REG_RSI}[pc])
            answer(plots[n])
        elif pc==0x3922ee:answer(0x26000)
        elif pc==0x39231c:
            a=R(UC_X86_REG_RSI)
            put(0x28000+0xc0,pos[a][0],4)
            put(0x28000+0xc4,pos[a][1],4)
            answer(0x26000 if kind[plots[a]] in ('O','C','P') else 0)
        elif pc==0x392335:answer(0x27000)
        elif pc==0x392353:answer(0x28000)
        elif pc==0x392371:answer(post_active and kind[plots[R(UC_X86_REG_RSI)]]=='P')
        elif pc in (0x392e18,0x392e5b):answer(0)
        elif pc==0x392e55:answer(0x26000)
        elif pc==0x392e9e:
            plot=R(UC_X86_REG_RCX)
            value=land_cost if kind[plot]=='L' else 1
            answer(tile_costs.get(coords[plot],value) if tile_costs else value)
        elif pc in (0x589d6,0x58a6e) and R(UC_X86_REG_R14)==merge and trace:
            print("compare",hex(pc),"kept cost/range",get(merge+0x1c,4)//256,get(merge+0x28,4)//256,
                  "new cost/range",R(UC_X86_REG_EDI)//256,get(ctx+0x1c8,4)//256,
                  "skip",bool(R(UC_X86_REG_EFLAGS)&0x80)==bool(R(UC_X86_REG_EFLAGS)&0x800))
        elif pc==0x589b9 and export_steps:
            # The emulator has validated and priced this edge. Record it before
            # the original queue decides whether to retain the new arrival.
            x,y=pos[R(UC_X86_REG_R14)]
            successors.append((x+y*width,get(ctx+0x1c8,4),R(UC_X86_REG_EDI)))
            jump(0x58bc2)
        elif pc==0x589b9 and R(UC_X86_REG_R14)==merge:
            visits.append((pos[R(UC_X86_REG_RBP)],R(UC_X86_REG_EDI)//256,get(ctx+0x1c8,4)//256))
    for pc in (0x58fa5,0x393135,0x39314a,0x392294,0x3922a5,0x392d67,0x392d7f,0x393331,
               0x393362,0x39336d,0x3929a9,0x392a29,0x3929b6,0x3929d0,0x392a36,0x392a50,
               0x392e0d,0x39335c,0x60839,0x3922ee,0x39231c,0x392335,0x392353,0x392371,
               0x392e00,0x392e5b,0x392e55,0x392e18,0x392e9e,0x589b9,0x589d6,0x58a6e):
        u.hook_add(UC_HOOK_CODE,hook,begin=pc,end=pc)
    if driver is not None:
        if export_steps:raise ValueError('choose either driver or export_steps')
        return driver(u,ctx,origin,end,base,visits)
    if export_steps:
        def expand(index,left):
            node=nodes[index%width,index//width]
            if pos[node] not in terrain or left<0:raise ValueError('invalid source')
            successors.clear()
            # Reset the last-edge memo: two arrivals at the same coordinates
            # can have different remaining range.
            put(ctx+0x1b8,0);put(ctx+0x1c0,0)
            put(node+0x28,left,4);put(node+0x1c,0,4)
            put(stack,0x59fff);W(UC_X86_REG_RSP,stack)
            W(UC_X86_REG_RCX,ctx);W(UC_X86_REG_RDX,node)
            u.emu_start(0x57d40,0x59fff,count=25000)
            if R(UC_X86_REG_RIP)!=0x59fff:raise RuntimeError('edge step limit')
            return tuple(successors)
        return width,target,base*256,expand
    for step in range(width*height*2+2):
        put(stack,0x59fff);W(UC_X86_REG_RSP,stack);W(UC_X86_REG_RCX,ctx)
        try:u.emu_start(0x58f40,0x59fff,count=25000)
        except Exception:
            print('at',hex(R(UC_X86_REG_RIP)));raise
        assert R(UC_X86_REG_RIP)==0x59fff
        if R(UC_X86_REG_EAX):break
    else:raise RuntimeError('not terminated')
    path=[]
    n=goal if R(UC_X86_REG_EAX)==1 else 0
    while n:
        path.append(terrain[pos[n]] if grid is None else pos[n]);n=get(n)
        assert len(path)<=height*width
    if grid is not None:return list(reversed(path)),visits
    return ''.join(reversed(path)) or 'fail',visits
if __name__=='__main__':
    cases=[
        ('parallel land only',dict(parallel=True,mode='land'),'fail'),
        ('parallel sea only',dict(parallel=True,mode='sea'),'OWWWC'),
        ('parallel both',dict(parallel=True),'OWWWC'),
        ('parallel ordinary',dict(parallel=True,pt=False),'OLLC'),
        ('land approach only',dict(mode='land'),'fail'),
        ('sea approach only',dict(mode='sea'),'OWWDWC'),
        ('both approaches',dict(trace=True),'fail'),
        ('ordinary',dict(pt=False),'OLDWC'),
        ('water merge',dict(dual=False),'OWWWWC'),
        ('near',dict(short=True),'OLDC'),
        ('tie',dict(land_cost=2),'OWWDWC'),
        ('expensive land',dict(land_cost=3),'OWWDWC')]
    for name,params,expected in cases:
        path,visits=search(**params)
        print(name,path,visits)
        assert path==expected,(name,path,expected)
        if name=='both approaches':
            assert visits==[((1,0),400,1),((1,1),500,42)]
    print('PASS:',len(cases),'search cases')
