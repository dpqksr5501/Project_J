"""Physical input rhythms independent of the graph's expected opening times."""
import json
import unreal as u


def interrupt(owner, server, edge, report, out):
    """Stop on the authority before impact. Neither world may finish the spell."""
    worlds=[owner.get_world()]
    if server!=owner:worlds.append(server.get_world())
    actor=owner.get_mesh().get_anim_instance()
    authority=server.get_mesh().get_anim_instance()
    now=lambda:u.GameplayStatics.get_time_seconds(worlds[0])
    report.update(interrupt=[],misses=[])
    for keys,spell in ((['T'],'Finisher'),(['LeftShift','T'],'Nightfall')):
        for key in keys:
            edge(key,True)
            yield
        yield
        for key in reversed(keys):edge(key,False)
        seen={world:[] for world in worlds}
        last={world:None for world in worlds}
        began=now()
        stopped=None
        while now()-began<3.5:
            active=[c for c in u.ObjectIterator(u.NiagaraComponent) if c.is_active() and c.get_asset()
                    and c.get_asset().get_name() in ('NS_EclipseGather','NS_EclipseCrown','NS_EclipseRuin')]
            for world in worlds:
                pieces=sorted(c.get_asset().get_name() for c in active if c.get_world()==world)
                if pieces!=last[world]:
                    seen[world].append((round(now()-began,3),pieces))
                    last[world]=pieces
            m=authority.get_current_active_montage()
            if not stopped and m and m.get_name().endswith('_'+spell) and authority.montage_get_position(m)>=.72:
                stopped=round(now()-began,3)
                authority.montage_stop(.05,m)
            yield
        if not stopped or actor.is_any_montage_playing() or authority.is_any_montage_playing():
            report['misses'].append((spell,'montage'))
        for i,world in enumerate(worlds):
            track=seen[world]
            if ([n for stamp,n in track]!=[[],['NS_EclipseGather'],[]] or
                    not stopped or track[-1][0]>stopped+.42):
                report['misses'].append((spell,i,track))
        # A stale charge state must not block the very next command.
        edge('L',True)
        yield
        yield
        edge('L',False)
        began=now()
        fresh=[False,False]
        while now()-began<2.:
            for i,anim in enumerate((actor,authority)):
                m=anim.get_current_active_montage()
                if m and m.get_name().endswith('_BasicCut01'):fresh[i]=True
            yield
        if not all(fresh):report['misses'].append((spell,'restart',fresh))
        report['interrupt'].append(dict(attack=spell,stop=stopped,tracks=list(seen.values()),restart=fresh))
        out.write_text(json.dumps(report,indent=2))
    report['passed']=not report['misses']


def run(owner, server, edge, report, out):
    # One press, held keys, taps that precede the legal buffer, repeated
    # legal taps and direction changes between reservation and consumption.
    # Times are seconds from the start of the sequence, independent of FPS.
    e='Flurry_'
    light='BasicCut0'
    tests=[
        ('held',[(0.,'E',1.32)],[e+'1'],[]),
        ('early',[(0.,'E'),(.115,'E'),(.255,'E')],[e+'1'],[]),
        ('reserved',[(0.,'E'),(.635,'E')],[e+'1',e+'2'],[.818]),
        ('mash',[(.124*j,'E') for j in range(19)],[e+str(j) for j in range(1,5)],[.818,.680,.458]),
        ('cuts',[(.137*j,'L') for j in range(10)],[light+'1',light+'2',light+'3Ground'],[.594,.604]),
        ('replace',[(0.,'E'),(.559,'E'),(.695,'LeftShift.F')],[e+'1','Eclipse'],[.818]),
        ('turn',[(0.,'LeftShift.W.F'),(.32,'LeftShift.A.F'),(.44,'D',.204)],['Dawn','RailL'],[.52]),
        ('commit',[(0.,'CapsLock.V'),(.133,'R'),(.266,'F'),(.42,'R')],['GroundGush','Hammer'],[.566]),
        ('heavy',[(0.,'T'),(.39,'E'),(.73,'L'),(1.15,'F'),(1.5,'V')],['Finisher'],[]),
    ]
    report.update(tempo=[],misses=[])
    now=lambda:u.GameplayStatics.get_time_seconds(owner.get_world())
    for key,inputs,expected,contacts in tests:
        planned=[]
        for stamp,chord,*duration in inputs:
            parts=chord.split('.')
            for i,k in enumerate(parts):
                planned.append((stamp if i<len(parts)-1 else stamp+.048,True,k))
            for k in reversed(parts):planned.append((stamp+(duration or [.103])[0],False,k))
        planned.sort(key=lambda x:x[0])
        start=now()
        rows=[[],[]]
        live=set()
        actual=[]
        previous=[None,None]
        step=0.
        last=0.
        observed_gap=0.
        last_play=0.
        while now()-start<7.5:
            t=now()-start
            step=t-last
            last=t
            observed_gap=max(step,observed_gap)
            while planned and planned[0][0]<=t:
                _,down,k=planned.pop(0)
                if down:live.add(k)
                else:live.discard(k)
                edge(k,down)
                actual.append((round(t,4),k,down))
            for i,pawn in enumerate((owner,server)):
                anim=pawn.get_mesh().get_anim_instance()
                m=anim.get_current_active_montage()
                if m:
                    name=m.get_name()
                    pos=anim.montage_get_position(m)
                    last_play=t
                    if name!=previous[i] or pos<rows[i][-1][2]-.08:
                        rows[i].append([name,round(t,5),pos])
                    rows[i][-1][2]=round(pos,4)
                    previous[i]=name
                else:previous[i]=None
            if not planned and t>last_play+.44:break
            yield
        for k in live:edge(k,False)
        for label,trace in zip(('local','authority'),rows):
            ok=(len(trace)==len(expected) and all(item[0].endswith('_'+n) for item,n in zip(trace,expected)))
            gaps=[b[1]-a[1] for a,b in zip(trace,trace[1:])]
            if not ok or any(measured+observed_gap+.014<floor for measured,floor in zip(gaps,contacts)):
                report['misses'].append((key,label,trace))
        if planned or live or t>=7.49:report['misses'].append((key,'timeout'))
        report['tempo'].append(dict(case=key,edges=actual,local=rows[0],server=rows[1],max_step=observed_gap))
        out.write_text(json.dumps(report,indent=2))
        u.log('ART_TEMPO '+key+' '+str(rows))
    if report.get('PktLag'):
        from statistics import median
        delay=[r['server'][0][1]-r['local'][0][1] for r in report['tempo'] if r['local'] and r['server']]
        report['median_first_delta_ms']=round(1000*median(delay),1) if delay else 0.
        if report['median_first_delta_ms']<report['PktLag']*.7:
            report['misses'].append(('emulation','No measurable delay'))
    report['passed']=not report['misses'] and len(report['tempo'])==len(tests)
