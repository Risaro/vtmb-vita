# Discrete model of game thread / render thread / chip / display. Inputs are chosen, outputs are a model's, not measurements.
def run(G,R,pre=78,screen=100,rcpu=7,dcpu=8,fence=0,yield_=0,rest=0,limit=2,secs=60):
    dt=0.25; t=0.0
    chip=[]; chip_free=0.0    # (kind,id,done)
    def send(cost):
        nonlocal chip_free
        chip_free=max(chip_free,t)+cost; return chip_free
    done={-1:0,0:0}; redraws=[]; shown=0; real=0
    # game: phases
    gstate='pre'; gleft=pre; frame=1; produced=0.0; presents=0; presented=0; waited=0
    rframe=1; consumed=0.0; busy=0.0; block=None; due=0; resting=0; back=1; calm=0; partial=0.0; lastt=0
    have=False; final=False; nwait=0
    while t<secs*1000:
        t+=dt
        # game
        if gstate=='pre':
            gleft-=dt
            if gleft<=0: gstate='screen'; gleft=screen; produced=0
        elif gstate=='screen':
            gleft-=dt; produced=1-max(gleft,0)/screen
            if gleft<=0: presents+=1; gstate='wait'
        if gstate=='wait':
            if presents-presented<=1: gstate='pre'; gleft=pre; real+=1
            else: waited+=dt
        # render thread
        if busy>0: busy-=dt; continue
        if block is not None:
            if t>=block: block=None; presented+=1; rframe+=1; consumed=0; partial=0; have=True; final=False; due=t
            else: nwait+=dt; continue
        avail=1.0 if presents>=rframe else (produced if presents==rframe-1 and gstate=='screen' else 0)
        queued=avail-consumed>0.02 or (avail==1.0 and presents>=rframe)
        pend=[x for x in redraws if x>t]
        want=have and t>=due and len(pend)<limit and not final
        if want and not(queued and yield_ and t-lastt<100):
            if resting: redraws.append(send(1)); final=True
            else:
                if consumed>partial: send(G*(consumed-partial)); partial=consumed
                busy=dcpu; redraws.append(send(R))
            shown+=1; lastt=t; due=max(due+16.7,t); continue
        if queued:
            step=min(avail-consumed,0.05); consumed+=step; busy=rcpu*step
            if presents>=rframe and consumed>=0.999:
                done[rframe]=send(G*(1-partial)+1)
                need=done.get(rframe-1,0) if fence else chip_free
                if done.get(rframe-1,0)>t:
                    block=need
                    if rest and need-t>1: resting=back; back=min(back*2,16); calm=0
                    elif resting: resting-=1
                else:
                    block=t; calm+=1
                    if resting: resting-=1
                    if calm>=16: back=1
    return real/secs, shown/secs, waited/max(real,1)
print('%6s %28s %28s %28s %28s'%('G=R','old','fence only','fence+yield','fence+yield+rest'))
for g in (15,25,36,60,90,120,160,200):
    print('%6d'%g,*['   new %4.2f pics %4.1f wait %3.0f'%run(g,g,**k) for k in (dict(),dict(fence=1),dict(fence=1,yield_=1),dict(fence=1,yield_=1,rest=1))])
