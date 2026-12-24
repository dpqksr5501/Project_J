# 대검 QA 2차 · 원본 재질과 생성식

> 대검 개발 이력이다. 현재 제작은 [스킬 VFX 기본 템플릿](../CombatVFXTemplate.md)과 [최종 선택 과정](../SkillVFXDecisions.md)에서 시작한다. 아래의 후보명과 결정 상태는 해당 비교 당시의 기록이다.

[제작 기록으로 돌아가기](README.md)

언리얼에서 최종 영상을 만든 `Capture.py`에서 사용한 셰이더와 아래 함수의 본문을 그대로 발췌했다. `point`에는 당시 검증 대상으로 남은 임시 방향도 포함된다. 영상의 모양을 대조하는 기준본이다.

## 재질 · HLSL

머티리얼 Custom 노드의 코드다. 입력 연결과 Emissive Color·Opacity 출력은 아래 `material` 함수에서 확인할 수 있다.

```hlsl
float x=UV.x, y=frac(UV.y), lane=floor(UV.y), age=VC.g, seed=VC.r;
float2 p=float2(x*1.64+seed*4.9-age*.17,y*.95+seed*.35);
float a=Texture2DSample(Grain,GrainSampler,frac(p)).r;
float b=Texture2DSample(Grain,GrainSampler,frac(p*2.8+float2(.21*a,-age*.27))).r;
float brush=Texture2DSample(Brush,BrushSampler,frac(float2(.035+.93*x, .13+.68*y+.12*b))).r;
float stratum=.5+.5*cos(6.283*(y-.16+.105*a+.047*sin(x*11.+seed*2.)));
float ridges=.5+.5*sin(y*47.+a*8.+b*4.+x*17.);
float grain=.52*a+.32*b+.16*brush;
float vein=pow(stratum,6.5)*(.4+.6*ridges);
float light=exp2(-5.*abs(x-(.20+1.7*age)));
float gap=.50+.50*sin(16.*x+3.2*a+.87*sin(x*12.+seed*5.));
float fade=smoothstep(.13+age*.61,.49+age*.58,grain+.17*brush+.23*gap);
float3 dark=float3(.033,.017,.037);
float3 copper=float3(1.47,.225,.046);
float3 col=lerp(dark,float3(.19,.042,.046),grain)+copper*vein*(.35+light)+float3(4.1,2.50,1.35)*pow(vein,2.5)*light;
float op=fade*(.65+.27*vein)*smoothstep(.10+age*.30,.42+age*.34,gap+.31*grain);
if(lane==1.) {col=lerp(float3(.014,.013,.023),float3(.48,.065,.032),grain*brush)+float3(1.6,.42,.17)*pow(ridges,9.)*light;op*=.94;}
if(lane==2.){col=lerp(float3(.17,.049,.046),float3(2.1,1.12,.65),smoothstep(.34,.74,grain));op=fade*.84;}
if(lane==3.){
float2 st=float2(x,y)*2.-1.,z=st*2.45+seed*float2(57.,79.)+age*float2(-.37,.56);float clouds=0.,amp=.57;
[unroll] for(int i=0;i<3;i++){float2 q=floor(z),r=frac(z);r=r*r*(3.-2.*r);float4 h=frac(sin(dot(q,float2(127.1,311.7))+float4(0.,127.1,311.7,438.8))*43758.55);clouds+=amp*lerp(lerp(h.x,h.y,r.x),lerp(h.z,h.w,r.x),r.y);z=float2(1.7*z.x-1.24*z.y,1.24*z.x+1.7*z.y);amp*=.49;}
float fall=pow(saturate(1.-dot(st,st)),1.65);op=fall*smoothstep(.22,.70,clouds+.12*fall);col=lerp(float3(.024,.019,.025),float3(.24,.144,.093),clouds*clouds);}
if(lane==4.){op=1.;col=lerp(float3(.30,.081,.044),float3(5.8,3.2,1.1),pow(saturate(1.-age),1.8));}

if(lane<2.){
float banks=.52*a+.32*b+.16*ridges+.19*sin(x*23.+a*7.+seed*12.);
float edgeBreak=smoothstep(.13+.42*age,.43+.40*age,banks+.26*vein);
op*=edgeBreak;
col+=float3(.16,.13,.25)*stratum*(1.-light)*grain;
col+=float3(2.5,1.15,.54)*pow(vein,1.8)*exp2(-9.*abs(x-.64-age*.3));
}
if(lane==5. || lane==6.){
float2 st=float2(x,y)*2.-1.;
float2 z=st*float2(2.2,2.7)+seed*float2(43.,61.)+age*float2(-.42,.37);
float fog=0.,amp=.57;
[unroll]for(int i=0;i<3;i++){float2 q=floor(z),r=frac(z);r=r*r*(3.-2.*r);float4 h=frac(sin(dot(q,float2(127.1,311.7))+float4(0.,127.1,311.7,438.8))*43758.55);fog+=amp*lerp(lerp(h.x,h.y,r.x),lerp(h.z,h.w,r.x),r.y);z=float2(1.7*z.x-1.24*z.y,1.24*z.x+1.7*z.y);amp*=.49;}
float rad=dot(st,st),fall=pow(saturate(1.-rad),1.75);
if(lane==5.){float veins=smoothstep(.49,.76,fog+.10*a);op=fall*(.32+.63*veins);col=lerp(float3(.045,.028,.047),float3(.60,.19,.098),veins*(1.-age));col+=float3(1.7,.74,.28)*smoothstep(.69,.85,fog)*fall;}
else{float core=exp2(-12.*rad);op=fall*(.40+.6*core)*(.54+.46*fog);col=float3(1.65,.40,.09)*fall+float3(10.,6.1,2.9)*core*pow(1.-age,1.35);}
}
return float4(col/max(.00001,Exposure),op*VC.a);
```

## 생성 · 언리얼 Python

`update`는 매 틱 현재 몽타주와 재생 위치를 받는다. `world`, `pawn`, 텍스처 목록, 전역 `kit`과 에디터 API는 원본 촬영 하네스가 준비한다. 원본 하네스로 다시 촬영하는 절차와 의존성은 제작 기록 마지막 절에 있다.

```python
def put(o,k,v):o.set_editor_property(k,v)

def note(msg):
    with (tmp/'capture-status.txt').open('a',encoding='utf8') as f:f.write(str(msg)+'\n')

def material():
    rec=json.loads((tmp/'selected.json').read_text())
    u.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous(['/Game/__SwordLookdevPreview_20261224'],force_rescan=True)
    tex=[u.load_asset(r['asset']) for r in rec]
    assert all(tex),rec
    note('Texture sources '+str([(r['source'],t.get_name()) for r,t in zip(rec,tex)]))
    mat=u.AssetToolsHelpers.get_asset_tools().create_asset('M_PreviewBladeSilk','/Game/__SwordLookdevPreview',u.Material,u.MaterialFactoryNew())
    assert mat
    put(mat,'blend_mode',u.BlendMode.BLEND_TRANSLUCENT);put(mat,'two_sided',True);put(mat,'shading_model',u.MaterialShadingModel.MSM_UNLIT)
    node=ed.create_material_expression(mat,u.MaterialExpressionCustom,-220,0)
    put(node,'output_type',u.CustomMaterialOutputType.CMOT_FLOAT4);put(node,'code',SHADER)
    sources=[]
    for name,cls in [('Exposure',u.MaterialExpressionEyeAdaptation),('UV',u.MaterialExpressionTextureCoordinate),('VC',u.MaterialExpressionVertexColor),('Clock',u.MaterialExpressionTime),('Brush',u.MaterialExpressionTextureObject),('Grain',u.MaterialExpressionTextureObject)]:
        n=ed.create_material_expression(mat,cls,-600,len(sources)*150);p=u.CustomInput();put(p,'input_name',name)
        if name in ('Brush','Grain'):put(n,'texture',tex[0 if name=='Brush' else 1])
        sources.append((name,n,p))
    put(node,'inputs',[s[2] for s in sources])
    # A vertex colour's default output is RGB; append its alpha explicitly.
    for name,n,p in sources:
        if name=='VC':
            app=ed.create_material_expression(mat,u.MaterialExpressionAppendVector,-420,110)
            assert ed.connect_material_expressions(n,'',app,'A') and ed.connect_material_expressions(n,'A',app,'B')
            n=app
        assert ed.connect_material_expressions(n,'',node,name),name
    for emissive,prop in [(True,u.MaterialProperty.MP_EMISSIVE_COLOR),(False,u.MaterialProperty.MP_OPACITY)]:
        m=ed.create_material_expression(mat,u.MaterialExpressionComponentMask,90,0 if emissive else 170)
        for k in 'rgb':put(m,k,emissive)
        put(m,'a',not emissive);assert ed.connect_material_expressions(node,'',m,'Input');assert ed.connect_material_property(m,'',prop)
    errs=ed.recompile_material(mat);assert not errs,errs
    kit['material']=mat;kit['textures']=tex
    note('Material compiled')

def new_actor(world,cls,at):
    game=u.get_default_object(u.GameplayStatics);tm=u.Transform(location=at)
    obj=game.call_method('BeginDeferredActorSpawnFromClass',(world,cls,tm,u.SpawnActorCollisionHandlingMethod.ALWAYS_SPAWN))
    return game.call_method('FinishSpawningActor',(obj,tm))

def setup(world,pawn,blade,verts):
    origin=pawn.get_actor_location();actor=new_actor(world,u.Actor.static_class(),origin)
    comp=actor.call_method('AddComponentByClass',(u.ProceduralMeshComponent.static_class(),False,u.Transform(),False))
    assert comp
    comp.set_collision_enabled(u.CollisionEnabled.NO_COLLISION);comp.set_cast_shadow(False);comp.set_material(0,kit['material'])
    actor.set_actor_location(origin,False,True)
    glow=new_actor(world,u.PointLight.static_class(),origin);lc=glow.get_component_by_class(u.PointLightComponent)
    lc.set_mobility(u.ComponentMobility.MOVABLE);lc.set_editor_property('cast_shadows',False);lc.set_attenuation_radius(220);lc.set_intensity(0.)
    lc.set_light_color(u.LinearColor(1.,.19,.047,1.))
    kit.update(comp=comp,actor=actor,origin=origin,light=glow,lc=lc,tip=u.Vector(*min(verts,key=lambda a:a[1])),hist=[],streaks=[],tick=0,last_tag='',last_mont='',stats={},amp=0.)
    note('Live mesh '+str(comp.create_mesh_section_linear_color.__doc__).split('\n')[0])

def sat(x):return min(1.,max(0.,x))

def update(tag,j,world,pawn,m,at):
    now=u.GameplayStatics.get_time_seconds(world)
    name=m.get_name() if m else ''
    if j==0:kit.update(events=[],flecks=[],contacts=[],last_hit=0,done=set(),rng=random.Random(97))
    rng=kit['rng'];events=kit['events'];sparks=kit['flecks'];origin=kit['origin']
    if m and name not in kit['done']:
        contacts=[u.AnimationLibrary.get_anim_notify_event_trigger_time(e) for e in u.AnimationLibrary.get_animation_notify_events(m) if isinstance(e.get_editor_property('notify'),u.Project_JAnimNotify_EffectContact)]
        if not contacts:
            contacts=[u.AnimationLibrary.get_anim_notify_event_trigger_time(e) for e in u.AnimationLibrary.get_animation_notify_events(m) if isinstance(e.get_editor_property('notify_state_class'),u.Project_JAnimNotifyState_MeleeHit)]
        if contacts and at>=min(contacts):
            kit['done'].add(name)
            typ=0 if name.endswith('01') else 1 if name.endswith('25') else 2 if name.endswith('26') else 3
            f=pawn.get_actor_forward_vector();right=pawn.get_actor_right_vector()
            loc=pawn.get_actor_location()-origin+f*(74 if typ==3 else 48)
            if typ!=3:events.append((now,loc,f,right,typ))
            kit['stats'][name]=kit['stats'].get(name,0)+1
            note('release %s frame %d notify %.3f'%(name,j,min(contacts)))

    if tag=='rush':
        position=pawn.get_actor_location()-origin
        if j==0:
            kit.update(start=position,prev=position,step=position,peak=0.,stable=0,arrived=False)
        step=(position-kit['prev']).length()
        kit['peak']=max(step,kit['peak'])
        kit['prev']=position
        forward=pawn.get_actor_forward_vector()
        side=pawn.get_actor_right_vector()
        if not kit['arrived'] and (position-kit['step']).length()>215:
            kit['step']=position
            events.append((now,position,forward,side,3))
        if not kit['arrived'] and (position-kit['start']).length()>320 and kit['peak']>8:
            kit['stable']=kit['stable']+1 if step<max(3.,kit['peak']*.14) else 0
            if kit['stable']>=2:
                kit['arrived']=True
                events.append((now,position,forward,side,4))
                note('Arrival at frame %d; travelled %.0f cm; peak step %.1f; end step %.1f'%(j,(position-kit['start']).length(),kit['peak'],step))
    hits=kit['target'].get_editor_property('strike_stats').get_editor_property('hit_count')
    if hits>kit['last_hit']:
        pt=kit['target'].get_actor_location()-origin+u.Vector(0,0,24)
        kit['contacts'].append((now,pt))
        for i in range(61):
            vel=u.Vector(rng.uniform(-185,260),rng.uniform(-335,335),rng.uniform(-95,260))
            sparks.append((now,pt+u.Vector(rng.uniform(-9,9),rng.uniform(-9,9),rng.uniform(-12,12)),vel,rng.uniform(.12,.45),rng.uniform(.55,1.7)))
    kit['last_hit']=hits
    events[:]=[e for e in events if now-e[0]<.65];sparks[:]=[e for e in sparks if now-e[0]<e[3]]
    vs=[];uv=[];cs=[];ix=[];up=u.Vector(0,0,1);pi=math.pi;cos=math.cos;sin=math.sin
    def vert(pos,t,v,lane,seed,age,alpha):
        vs.append(pos);uv.append(u.Vector2D(t,lane+.003+.994*v));cs.append(u.LinearColor(seed,age,0,sat(alpha)))
    def join(start,k,n):
        for h in range(n):
            i=start+k*(n+1)+h
            ix.extend((i-n-1,i,i+1,i-n-1,i+1,i-n))
    intensity=0.
    for born,loc,f,right,typ in events:

        t=now-born
        # Transverse opening, rising reverse hook, fan through depth, path wake, brake.
        duration=(.44,.33,.62,.21,.52)[typ]
        if t>=duration:continue
        prog=t/duration
        spread=(.115,.07,.19,.065,.115)[typ]
        head=sat((t+.014)/spread)
        power=(1.04,.88,1.31,.61,1.17)[typ]
        sgn=-1 if typ==1 else 1
        span=1.1
        def point(s,branch=0):
            s=sat(s)
            if typ==0:
                a=(s-.49)*2.83
                dep=54+238*cos(a); lat=482*sin(a); z=-15+68*sin(a)+20*sin(2*a)
            elif typ==1:
                a=(s-.47)*3.36
                dep=47+258*cos(a)+90*s;lat=290*cos(2.72*s+.18);z=-77+228*s**1.55+45*sin(2.5*s)
            elif typ==2:
                dep=40+605*s+109*sin(pi*s)+branch*(155*s-42);lat=-473+1060*s+66*sin(5*s)+branch*(140*sin(pi*s)-83)
                z=-51+231*sin(pi*s*.89)-121*s+branch*(50*s-31)
            elif typ==3:
                dep=-220+310*s;lat=(1 if branch==0 else -1)*(55+118*(1-s)**1.4);z=-50+34*s+27*sin(pi*s)
            else:
                a=(s-.46)*2.72
                dep=-104+259*s+75*cos(a);lat=(1 if branch==0 else -1)*(63+315*s)
                z=-88+24*s+39*sin(pi*s)+10*branch
            return loc+f*dep+right*lat+up*z
        branches=(0,1) if typ>=2 else (0,)
        for branch in branches:
            if branch and typ in (2,4):
                head=sat((t-.052)/spread)
            if head<=0:continue
            for lane in range(4):
                group=(0,1,1,2)[lane]
                start=len(vs);steps=34;n=9
                delay=(0,.10,.22,.33)[lane];end=(1,.92,.77,.90)[lane]
                if head<delay:continue
                hi=min(head,end)
                for k in range(steps+1):
                    s=delay+(hi-delay)*k/steps
                    axis=point(s+.001,branch)-point(s-.001,branch)
                    tangent=axis/max(.001,axis.length())
                    normal=u.Vector(-tangent.y,tangent.x,0);normal=normal/max(.001,normal.length())
                    # Density follows a different point of maximum effort on each beat.
                    peak=(.40,.72,.50,.74,.58)[typ]
                    bulge=.37+1.18*math.exp(-9.6*(s-peak)**2)
                    envelope=max(0,sin(pi*(s-delay)/(end-delay)))**.65
                    jag=(.84+.16*sin(13*s+lane*.8))
                    width=(1.23,.75,.37,.075)[lane]*power*bulge*envelope*jag
                    if branch and typ in (2,4):width*=.68
                    mid=point(s,branch)+normal*(lane*(11+13*sin(6*s+lane))+10*sin(s*8))+up*(lane*(5+10*sin(s*9+lane)))
                    fade=sat((duration-t)/(.23 if typ!=3 else .12))*sat((t+.02)/.056)
                    localage=sat((t-s*spread)/duration)
                    for h in range(n+1):
                        v=h/n;ang=2*pi*v
                        disp=normal*cos(ang)*(52 if typ!=1 else 36)+up*(sin(ang)*(43 if typ in (0,2,4) else 31)+8*cos(ang))
                        vert(mid+disp*width,s,v,group,lane*.13+branch*.23,localage,fade*envelope**.32)
                    if k:join(start,k,n)
        kit['light'].set_actor_location(origin+point(head),False,True)
        intensity=max(intensity,8000*sat((.23-t)/.22))
        # Disconnected filaments accelerate off selected portions of the front.
        for k in range((30,26,46,10,42)[typ]):
            rnd=random.Random(9123+k+typ*83);s0=rnd.choice((.24,.47,.71,.90))+rnd.uniform(-.065,.065)
            birth=.13*s0+rnd.uniform(.005,.085);dt=t-birth;life=rnd.uniform(.12,.36)
            if not 0<dt<life:continue
            st=dt/life;start=len(vs);steps=7
            drift=rnd.uniform(48,185);lift=rnd.uniform(-95,170);extent=rnd.uniform(.012,.078)
            for h in range(steps+1):
                z=h/steps;s=s0+extent*(z-.44)+.08*st;pt=point(s,k%2)+right*(sgn*st*drift)+up*(st*lift+11*sin(z*pi)) + f*(dt*78)
                w=sin(pi*z)**.62*rnd.uniform(1.0,4.5)*(1.-st)
                for side in (-1,1):vert(pt+up*(side*w),z,.3 if side<0 else .65,2,.5,st,sin(pi*st)**.55)
                if h:
                    n=len(vs)-2;ix.extend((n-2,n-1,n,n,n-1,n+1))
        for k in range((48,26,70,18,64)[typ]):
            rnd=random.Random(667+k+typ*313);s0=rnd.uniform(.08,.95);dt=t-.102*s0-rnd.uniform(-.016,.062)
            if not 0<dt<.41:continue
            st=dt/.41;pt=point(s0,k%2)+right*(rnd.uniform(-45,45)+st*rnd.uniform(-83,83))+up*(rnd.uniform(-32,34)+st*rnd.uniform(-65,145))+f*(rnd.uniform(-37,27)+st*41)
            radius=(25+st*55)*rnd.uniform(.58,1.61);start=len(vs);opacity=.76*sin(pi*st)**.85
            for du,dv in ((-1,-1),(1,-1),(1,1),(-1,1)):vert(pt+right*(du*radius+dv*radius*.39*sin(k*2.4))+up*(dv*radius*.67+du*radius*.36*sin(k*1.61)),(du+1)/2,(dv+1)/2,3,(k%28)/28,st,opacity)
            ix.extend((start,start+1,start+2,start,start+2,start+3))
        basept=kit.get('surface_pt')
        if basept is not None and typ<3 and hits and (point(.5)-basept).length()<420:
            for k in range(20):
                rnd=random.Random(k+typ*37);dt=t-rnd.uniform(.03,.13)
                if not 0.<dt<.44:continue
                st=dt/.44;sg=rnd.choice((-1,1));pt=basept+right*sg*(rnd.uniform(4,33)+st*rnd.uniform(60,168))+f*rnd.uniform(-34,34)+up*(16+st*rnd.uniform(14,60))
                rad=(16+st*43)*rnd.uniform(.7,1.35);start=len(vs)
                for dx,dy in ((-1,-1),(1,-1),(1,1),(-1,1)):vert(pt+right*(dx*rad)+up*(dy*rad*.52),(dx+1)/2,(dy+1)/2,3,k/20,st,.67*sin(pi*st)**.74)
                ix.extend((start,start+1,start+2,start,start+2,start+3))

        # Swirling detached packets drift past the target at different depths.
        for k in range((48,37,74,9,53)[typ]):
            r=random.Random(15371+k+typ*977)
            branch=k%2
            anchor=r.choice((.22,.52,.75,.88))+r.uniform(-.07,.07)
            dt=t-(.01+anchor*spread+r.uniform(-.022,.048))
            life=r.uniform(.12,.32)
            if not 0<dt<life:continue
            age=dt/life
            base=point(anchor,branch)
            delta=point(min(.999,anchor+.014),branch)-point(max(.001,anchor-.014),branch)
            along=delta/max(delta.length(),.001)
            away=right*r.uniform(-.60,.60)+f*r.uniform(-.43,.52)+up*r.uniform(-.66,.78)
            drift=along*r.uniform(65,170)+away*r.uniform(118,230)
            mid=base+right*r.uniform(-55,55)+f*r.uniform(-62,61)+up*r.uniform(-44,48)+drift*age
            side=up+right*r.uniform(-.84,.84)
            major=(18+r.uniform(12,49))*(.62+.77*age)
            minor=r.uniform(9,31)*(1.+.7*age)
            start=len(vs)
            for dx,dy in ((-1,-1),(1,-1),(1,1),(-1,1)):
                vert(mid+along*major*dx+side*minor*dy,(dx+1)*.5,(dy+1)*.5,5,(k%17)/17,age,min(1.,(1.-age)*2.)*sin(pi*age)**.52)
            ix.extend((start,start+1,start+2,start,start+2,start+3))
        # Torn, hooked curls emerge only when the passing crest releases each bank.
        for k in range((12,9,17,3,14)[typ]):
            r=random.Random(8631+k+391*typ)
            branch=k%2
            anchor=r.choice((.36,.52,.83))+r.uniform(-.1,.10)
            dt=t-spread*anchor-r.uniform(.005,.052)
            life=r.uniform(.15,.34)
            if not 0<dt<life:continue
            age=dt/life; steps=9;start=len(vs)
            drift=r.uniform(-48,100);lift=r.uniform(-73,132);arc=r.uniform(-44,48);depth=r.uniform(-40,105)
            length=r.uniform(.033,.132);width=r.uniform(1.5,5.3);jitter=r.uniform(-12,15)
            for i in range(steps+1):
                z=i/steps
                s=sat(anchor+length*(z-.4)+age*.12)
                off=sin(pi*z)
                mid=point(s,branch)+right*((drift*age+jitter)*z)+f*((depth*age+arc*off)*z)+up*(lift*age*z+off*(arc+14*sin(z*8+k))+jitter)
                w=width*(off**.78)*(1.-age)
                for sign in (-1,1):
                    vert(mid+up*w*sign+right*(sign*w*.33),z,.21 if sign<0 else .79,2,k/40,age,.68*(1.-age)*min(1.,age*9))
                if i:
                    n=len(vs)-2;ix.extend((n-2,n-1,n,n,n-1,n+1))

        # Fast spray from two pockets of shear. Broad fans of fine debris lag the thick body.
        for k in range((136,106,169,18,120)[typ]):
            r=random.Random(73017+k+2131*typ)
            anchor=r.choice((.39,.73,.80))+r.uniform(-.058,.058)
            dt=t-spread*anchor-r.uniform(-.014,.081)
            life=r.uniform(.105,.39)
            if not 0.<dt<life:continue
            age=dt/life;branch=k%2
            base=point(anchor,branch)
            tangent=point(anchor+.015,branch)-point(anchor-.015,branch)
            tangent=tangent/max(.001,tangent.length())
            vel=tangent*r.uniform(295,930)+right*r.uniform(-150,180)+up*r.uniform(-275,380)+f*r.uniform(-235,235)
            pos=base+right*r.uniform(-20,20)+up*r.uniform(-28,28)+f*r.uniform(-12,12)+vel*(dt/(1.+1.35*dt))-up*(240*dt*dt)
            side=up+right*r.uniform(-.71,.71)
            size=r.uniform(.65,2.1)*(1.-.60*age)
            delta=vel*r.uniform(.012,.037)*(1.-age)
            idx=len(vs)
            for pt,u0,v0 in ((pos+delta,1.,.49),(pos+side*size,.66,.01),(pos-delta*.48,0.,.50),(pos-side*size,.66,.99)):
                vert(pt,u0,v0,4,(k%31)/31,age,min(1.,(1.-age)*1.60))
            ix.extend((idx,idx+1,idx+2,idx,idx+2,idx+3))
        # Chips launch in locally divergent fans. Only a few catch the light at a time.
        for k in range((107,84,160,30,126)[typ]):
            rnd=random.Random(82137+k+typ*431);s0=rnd.choice((.20,.43,.52,.78)) + rnd.uniform(-.075,.075)
            dt=t-.12*s0-rnd.uniform(-.008,.105); life=rnd.uniform(.12,.38)
            if not 0.<dt<life:continue
            age=dt/life
            lateral=rnd.uniform(-320,420);height=rnd.uniform(-220,350);depth=rnd.uniform(-250,240)
            v=right*lateral+up*height+f*depth
            chip=point(s0,k%2)+right*rnd.uniform(-15,15)+up*rnd.uniform(-20,22)+v*dt-up*(223*dt*dt)
            axis=(right*lateral+up*(height-446*dt));axis=axis/max(axis.length(),1.)
            side=right*(-axis.z)+up*(axis.x*right.x+axis.y*right.y+axis.z*right.z)
            w=rnd.uniform(.64,2.4)*(1.-.52*age);length=w*rnd.uniform(2.2,7.5);idx=len(vs)
            for pos,z,y in ((chip+axis*length,1.,.50),(chip+side*w,.64,.04),(chip-axis*length,0.,.50),(chip-side*w,.65,.96)):vert(pos,z,y,4,.5,age,(1.-age)**.52)
            ix.extend((idx,idx+1,idx+2,idx,idx+2,idx+3))

    for birth,spot in kit['contacts']:
        age=(now-birth)/.26
        if not 0<=age<1:continue
        for k in range(3):
            w=(61+54*age)*(1 if k==0 else .45)
            mid=spot+u.Vector(0,(k-1)*9,(k-1)*6)
            start=len(vs)
            for dx,dy in ((-1,-1),(1,-1),(1,1),(-1,1)):
                vert(mid+u.Vector(0,dx*w+dy*w*.27,dy*w*.70+dx*w*.22),(dx+1)*.5,(dy+1)*.5,6,k*.26,age,(1.-age)**1.4)
            ix.extend((start,start+1,start+2,start,start+2,start+3))
    for birth,pt,vel,life,size in sparks:
        dt=now-birth;age=dt/life;head=pt+vel*((1.-math.exp(-3*dt))/3)+up*(-245*dt*dt)
        tangent=vel/max(1.,vel.length());w=u.Vector(0,-tangent.z,tangent.y)*size*1.35;idx=len(vs)
        for pos,s,v in [(head+tangent*size,1,.5),(head+w,.75,.03),(head-tangent*(4+vel.length()*.035)*(1-age),0,.5),(head-w,.75,.97)]:vert(pos,s,v,4,.5,age,(1-age)**.6)
        ix.extend((idx,idx+1,idx+2,idx,idx+2,idx+3))
    kit['lc'].set_intensity(intensity);comp=kit['comp']
    if not vs:comp.clear_all_mesh_sections();return
    comp.create_mesh_section_linear_color(0,vs,ix,[],uv,[],[],[],cs,[],False)

def place_target(world,pawn,tag):
    old=kit.get('target')
    if old:old.destroy_actor()
    cls=u.load_asset('/Game/ThirdPerson/Training/BP_TrainingDummy').generated_class()
    loc=pawn.get_actor_location()+u.Vector(380 if tag=='basic' else 1300,20 if tag=='basic' else 70,-5)
    a=new_actor(world,cls,loc);a.set_actor_rotation(u.Rotator(yaw=180),False);kit['target']=a
    groundhit=u.SystemLibrary.line_trace_single_for_objects(world,loc+u.Vector(0,0,160),loc-u.Vector(0,0,360),[u.ObjectTypeQuery.OBJECT_TYPE_QUERY1],False,[pawn,a],u.DrawDebugTrace.NONE,True)
    kit['surface_pt']=groundhit.to_tuple()[4]-kit['origin'] if groundhit and groundhit.to_tuple()[0] else None

def record_done(tag):
    if tag=='rush':assert kit.get('arrived'), 'Rush arrival missing'
    obj=kit['target'];stat=obj.get_editor_property('strike_stats');note('Hit count '+tag+' '+str(stat.get_editor_property('hit_count'))+'; releases '+str(kit['stats']))
```
