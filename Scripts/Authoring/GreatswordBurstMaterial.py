"""Greatsword-only translucent stroke, hot grit, stone and participating smoke."""
from string import Template
from GreatswordRoutes import HEAVE_INTERVAL,HEAVE_LIFETIME,HEAVE_STEPS

FOLDER='/Game/Effects/ProjectJ/Combat/Greatsword'
MATERIALS=FOLDER+'/Materials'
PARTICLES=FOLDER+'/Particles'
MESHES=FOLDER+'/Meshes'
SURFACE_MAPS=(
    ('ForgeTex','/Game/G-spot_Lab/MagicEnergyVFXShaderLitePack/Textures/T_MagicEnergy_Dark_02'),
    ('CoalRibbon','/Game/SlashTrail_SoftTofu/Resource/Texture/T_slash_Ribbon_01'),
    ('FangTex','/Game/Knife_light/Texture/daoguang'),
)

# U selects a material. The 6 faces of each closed smoke proxy carry just
# the local ray entry coordinate. No box face or billboard is itself shaded.
# V is local to a single proxy face. Encode the cut order separately
# from its orientation so mirrored cuts erode in the same blade order.
# Zero is reserved for travelling crests and unphased airborne debris.
SHEAR, BLAST, RECALL = 1, 2, 3


def face_v(motion,progress,corner):
    if not motion:return corner
    step=max(0,min(7,round(7*progress)))
    return 2*(1+8*(motion-1)+step)+corner


# One clock in both shader stages keeps the volume and its moving bounds
# together. The encoded face spans [2n,2n+1], never a neighbouring code.
# A side step reflects the mesh on Y but both variants use the same
# upper-body animation. Invert the paint clock once, including the plume.
MIRROR="""
bool reflected=dot(cross(TransformLocalVectorToWorld(Parameters,float3(1,0,0)),
                         TransformLocalVectorToWorld(Parameters,float3(0,1,0))),
                         TransformLocalVectorToWorld(Parameters,float3(0,0,1)))<0.;
"""
PHASE="""
    float tag=floor(fmod(UV.y,64.)*.5);
    float kind=ceil(tag*.125);
    float order=frac(max(0.,tag-1.)*.125)*(8./7.);
    if(reflected && kind==1.)order=1.-order;
    float k=frac(sector*.713);
    float delay=kind==0. ? k*.135 : kind==2. ? order*.087+.056*k : order*.152+k*.039;
    float age=saturate((t-delay)*(kind==0. ? 1.23 : kind==2. ? 1.225 : 1.19));
"""

MOLTEN="""
// Additional islands live in mode zero, above the original section's V.
// Existing sparks, surface projection, closed core and plume codes stay independent.
[branch] if(mode==0. && v>=2.) {
    float lane=floor(v*.5)-1.;
    bool blast=lane>=8.;
    float y=2.*frac(v*.5);
    float k=frac(lane*.617);
    float age=t-(blast ? .25 : .31)*s-.084*k;
    float2 coord=float2(s*1.45-t*.61+k,y*.92+.24*k);
    float4 grainMap=Texture2DSampleLevel(ForgeTex,ForgeTexSampler,frac(coord),1.3);
    float4 vaporMap=Texture2DSampleLevel(HazeTex,HazeTexSampler,frac(coord*float2(1.47,1.3)),1.);
    float density=saturate(.26+grainMap.r*1.28+vaporMap.r*.47);
    // Chipped gold edge, dark rolled shoulder, and scattered hot seams.
    // Keep the sampled profile stationary in the transverse direction.
    float4 flakes=Texture2DSampleLevel(CoalRibbon,CoalRibbonSampler,
                         float2(frac(s*.97+.18*k-.32*t),saturate(y)),1.35);
    float ore=saturate(dot(flakes.rgb,float3(.55,.36,.29))+.26*flakes.a);
    float chip=sin(31.*s+15.*y+8.*density-t*8.);
    float width=saturate(1.-abs(y*2.-1.));
    float centre=y-.51-.095*sin(8.*s+5.*k)-.06*chip;
    float core=exp2(-29.*abs(centre));
    float front=exp2(-10.*abs(age-.068));
    float stria=pow(saturate(.5+.5*sin(53.*y+4.*s+5.*density-2.*t)),7.);
    float fall=smoothstep(-.052,.018,age)*(1.-smoothstep(.11,.67,age));
    float fade=smoothstep(.0,.065,min(s,1.-s));
    float scatter=smoothstep(.14,.8,ore+.28*density+.26*chip);
    float coverage=saturate(width*(.36+density+.23*chip+.4*scatter)+.62*core);
    coverage*=1.-smoothstep(.26,.65,age)*(.83-.71*scatter);
    float3 copper=lerp(float3(.24,.033,.012),float3(2.6,.34,.045),density);
    float3 hot=float3(8.6,3.56,.91);
    float vein=exp2(-38.*abs(y-.28+.063*chip))*(.31+.69*scatter);
    float gleam=(core+.24*stria+.46*vein)*(.35+1.24*front+.15*ore);
    copper*=lerp(float3(.57,.27,.26),float3(1.,1.23,1.),saturate(ore+.51*width));
    if(blast){
        // Rising shells fracture as they cool, without a second flash.
        gleam*=density*(.82+.72*scatter);
        coverage*=.67+.33*scatter;
        coverage*=smoothstep(.08,.48,density+.24*chip-.44*s);
        fade=1.-smoothstep(.57,1.,s);
    }
    return float4(copper*(.64+front)+hot*gleam,alpha*coverage*fade*fall);
}
"""

INK=Template(MIRROR+"""
float t=saturate((Clock-Timing.r)/max(.04,Timing.g));
float mode=floor(UV.x);$clock
float s=saturate(frac(UV.x)/.875),v=$ordinate;
if(reflected && mode<5.)s=1.-s;
float seed=frac(mode*.6137);
float alpha=Timing.b*${envelope}smoothstep(75.,228.,Parameters.ScreenPosition.w);
float3 black=float3(.002,.00035,.0011);
float3 blood=float3(.52,.003,.005);
float3 edge=float3(4.6,.058,.012);
float2 flow=float2(s*(mode==6.?10.:4.)-t*.74,v*1.83+t*.32);
float2 gradX=ddx(flow),gradY=ddy(flow);
[branch] if(mode>=32.) {
    float group=floor((mode-32.)/6.);
    float sector=fmod(group,32.);
    float face=mode-32.-6.*group;
    bool copperCloud=v>=64.;
    if(copperCloud)v-=64.;
    float distanceFade=1.-smoothstep($depth_range,Parameters.ScreenPosition.w);
    if(distanceFade<=0.)return 0.;
    float side=frac(face*.5)*4.-1.;
    $phase
    if(age<=.001||age>=.999)return 0.;
    float2 uv=2.*float2(frac(UV.x)/.75,v-tag*2.)-1.;
    float3 p=face<2. ? float3(side,uv) : face<4. ? float3(uv.x,side,uv.y) : float3(uv,side);
    float3 view=Parameters.CameraVector;
    float3 ray=normalize(float3(dot(view,TransformLocalVectorToWorld(Parameters,float3(1,0,0))),
        dot(view,TransformLocalVectorToWorld(Parameters,float3(0,1,0))),
        dot(view,TransformLocalVectorToWorld(Parameters,float3(0,0,1)))));
    // Undo the oriented ellipsoid frame used at authoring time.
    float a0=sector*.19634954;
    float2 forward=float2(cos(a0),sin(a0));
    float2 lateral=float2(-forward.y,forward.x);
    float3 stretch=group<32. ? float3(1.37,.72,.77) : float3(1.72,.73,.56);
    ray=normalize(float3(dot(ray.xy,forward),dot(ray.xy,lateral),ray.z)/stretch);
    float entering=side*(face<2. ? ray.x : face<4. ? ray.y : ray.z);
    if(entering<=0.)return 0.;
    bool cut=kind==1.||kind==3.;
    float breakup=kind==3. ? smoothstep(.33,.91,age) : cut ? smoothstep(.245,.865,age) : kind==2. ? smoothstep(.34,.98,age) : 0.;
    float radius=.42+.56*sqrt(saturate((cut ? 3.94 : 2.7)*age))-(cut ? .23 : .087)*breakup;
    float3 mid=p-dot(p,ray)*ray;
    float span=radius*radius-dot(mid,mid);
    if(span<=0.)return 0.;
    float dz=sqrt(span);
    float density=0.,light=0.,veins=0.;
    // Three samples inside the sphere. Density lives in object space, so
    // orbiting the camera reveals parallax instead of an edge-on smoke card.
    [unroll] for(int j=-1;j<=1;j++){
        float3 pos=mid+ray*(dz*.62*j);
        float drift=cut ? age*.48 : .0;
        float loft=cut ? .13 : .68;
        float2 a=pos.xy*float2(cut ? .31 : .42,.42)+float2(pos.z*.21+k-drift,pos.z*.54-age*.54*loft);
        // The narrow, incandescent core is a volume along the local stroke
        // axis. Keep its cross-section on edge-on views and tilt the shear
        // plane with the cut. A stomp pushes the core down into the impact.
        float bevel=pos.z+(kind==2. ? .31 : .23*pos.y-.12*pos.x);
        float2 b=float2(.19*pos.x+.21*pos.y-drift,.46*bevel-.23*age*loft);
        float4 n=Texture2DSampleLevel(HazeTex,HazeTexSampler,frac(a),1.);
        float4 m=Texture2DSampleLevel(ForgeTex,ForgeTexSampler,frac(b+float2(k,k*.78)+.062*n.r),1.5);
        float core=saturate(1.-2.6*bevel*bevel-.96*pos.y*pos.y);
        // Forge is a dark colour texture. Remap its linear red channel for
        // coverage and reserve the unmodified peaks for fine incandescent veins.
        float turbulence=sin(dot(pos,float3(5.,-3.4,4.3))+7.*k+6.*n.r-3.5*age);
        float f=.26+.85*n.r+.63*sqrt(saturate(m.r))+.21*turbulence;
        float d=saturate(.52+2.05*(f-.51)-.43*age-.27*pos.z);
        // Break up the trailing edge along the tangent, reusing both density
        // samples. The leading tip lasts longer than the shoulder of the cut.
        float tear=breakup*(cut ? 1.26 : .85);
        float edgeField=.56+.59*(f-.52)+.24*turbulence+.29*pos.x-.15*pos.z;
        d*=1.-smoothstep(edgeField-.10,edgeField+.15,tear)*saturate(tear*6.);
        density+=d;
        light+=d*saturate(1.86*f-.44-.41*pos.z-1.03*age)*(.84+.37*core);
        veins+=d*core*saturate(3.8*m.g+.79*m.r-.34);
    }
    float fade=smoothstep(.0,.062,age)*(1.-smoothstep(.37,cut ? .78 : .88,age));
    float cover=saturate(density*.63*dz*dz);
    float fire=light/max(.94,density);
    float heat=1.-smoothstep(.17,.62,age);
    float3 c=lerp(black,float3(.079,.022,.008),saturate(mid.z+.27*k+.18));
    c+=heat*(float3(1.55,.145,.021)*fire*fire*fire*(.38+1.1*k)+float3(3.19,.68,.08)*veins*.64);
    if(copperCloud){
        c=float3(.027,.009,.004)+heat*(float3(1.58,.32,.038)*fire*fire+float3(2.35,.62,.091)*veins*.52);
        cover*=cut ? .55 : .77;
    }
    return float4(c,alpha*cover*fade*distanceFade*.87);
}
${rock}
[branch] if(mode==26.) {
    float key=frac(UV.x);
    float phase=saturate((t-.11*frac(key*17.))*(1.04+.32*frac(key*11.)));
    float3 stone=lerp(float3(.005,.003,.003),float3(.133,.089,.057),v*v);
    float3 shine=float3(.72,.08,.015)*v*exp2(-12.*phase);
    float flicker=frac(key*23.)>.82 ? .29 : .0;
    return float4(stone+shine+blood*v*flicker,alpha*smoothstep(.0,.055,phase)*(1.-smoothstep(.67,.99,phase)));
}
// The narrow ballistic strips use analytic light only. Derivatives are taken
// above the branch so the broad ink field can use explicit gradients.
[branch] if(mode>=7. && mode<26.) {
    bool hot=mode>=12.;
    bool fleck=mode>=18.;
    float delay=fleck ? .02+seed*.31 : .045+seed*.24;
    float u=saturate((t-delay)*(fleck ? 1.32 : 1.52));
    float f=1.-(1.-u)*(1.-u);
    float d=abs(v-.5)*2.;
    float tail=((fleck ? .091 : .065)+.089*seed)*(1.-.69*u);
    float streak=saturate(1.-abs(s-f)/(s>f ? .048 : tail))*(1.-d*d);
    float heat=pow(saturate(1.-d),3.);
    float tip=exp2(-36.*abs(s-f))*heat;
    float3 chip=hot ? edge*(.53+1.31*heat)+float3(22.,9.7,2.22)*tip : black+blood*.22*heat;
    float fade=smoothstep(.0,.043,u)*(1.-smoothstep(.59,1.,u));
    return float4(chip,alpha*saturate(streak*1.71)*fade);
}
float4 a=Texture2DSampleGrad(HazeTex,HazeTexSampler,frac(flow+seed),gradX,gradY);
float4 b=Texture2DSampleGrad(PlumeTex,PlumeTexSampler,frac(flow*float2(1.4,2.9)+float2(0,t*.37)),gradX*2.,gradY*2.);
float4 c=Texture2DSampleGrad(SparkTex,SparkTexSampler,frac(flow*float2(3.,.97)),gradX*2.,gradY*2.);
float g=max(a.r,max(a.g,a.b))*a.a;
float p=max(b.r,max(b.g,b.b))*b.a;
float spark=max(c.r,max(c.g,c.b))*c.a;
float noise=saturate(.64*g+.52*p+.12*sin(flow.x*34.+flow.y*5.+g*11.));
float grain=saturate(.2+.72*noise+.16*sin(s*48.+v*5.-t*6.)+.13*cos(s*31.-v*8.+p*4.));
float soft=smoothstep(0.,.065,s)*smoothstep(0.,.085,1.-s);
float age=t;
if(mode==6.){
    float q=v-.06-.84*(1.-pow(1.-saturate(t*1.84),3.))+.31*(grain-.48);
    float scar=saturate(.11+.57*grain+.24*sin(s*48.+p*8.+v*11.));
    float ash=exp2(-5.1*abs(q))*scar+.23*smoothstep(.18,.72,grain);
    float fade=smoothstep(.0,.13,t)*(1.-smoothstep(.39,.96,t));
    float lip=smoothstep(.0,.12,v)*smoothstep(.0,.13,1.-v);
    float ember=.34*exp2(-47.*abs(q))*smoothstep(.31,.68,scar)*(1.-smoothstep(.2,.53,t));
    return float4(float3(.018,.008,.006)+blood*.29*ash+float3(4.6,.75,.066)*ember,
                  alpha*soft*fade*lip*saturate(ash+.57*ember));
}
// The flash moves along the blade. An ember core and two fine wakes can
// follow different paths without drawing a solid face between them.
if(mode==5.){
    age=saturate((t-.84*s)*4.85);
    alpha*=smoothstep(-.07,.01,t-.84*s);
}else{
    alpha*=smoothstep(-.08,.012,t-$onset*s);
    age=saturate((t-$sweep*s)*1.14);
}
float fade=1.-smoothstep(.22,.91,age);
// Two opposing highlights wrap the closed section. A single UV-centred
// highlight disappeared behind the red flank as the camera crossed the arc.
float facet=abs(2.*frac(v*2.+.16*s)-1.);
float ridge=facet*facet*facet;
float front=exp2(-18.*abs(age-.083));
float stripe=saturate(.12+.7*grain+.22*sin(48.*s+6.*g+7.*p-12.*t)+.37*spark);
float2 tipUV=float2(.075+.82*s,.5+.29*(1.-facet)-.046);
float steel=Texture2DSampleLevel(FangTex,FangTexSampler,tipUV,2.).r;
float hot=front*(.18+stripe*.81);
float3 col=black+blood*(.25+.74*stripe)+edge*(1.12*ridge*stripe+.56*hot)
    +float3(10.8,2.54,.37)*steel*ridge*(.19+.94*hot);
float glow=(mode==0.||mode==5.) ? 1. : mode==1. ? .41 : mode==4. ? .39 : .49;
float broken=saturate(.07+stripe*1.31+.34*ridge+.47*front-1.5*age);
float tail=mode==5. ? 1. : $decay;
if(mode!=5.){
    float flicker=saturate(.39+.62*grain+.34*sin(35.*s-6.*t+noise*7.)+.18*sin(74.*s+v*2.+t*11.));
    float exposure=(mode==0. ? .4 : .14)+.85*flicker;
    broken*=saturate(exposure);
}
return float4(col*glow,alpha*fade*soft*broken*tail);
""")


# The heave packs its station in UV.y. Keep the existing volume face codes
# and time both shaders from the same four intervals as the attack.
HEAVE_CLOCK=f"""
float stageCode=floor(UV.y*.5);
float station=UV.x>=32. ? stageCode-9. : stageCode;
t=(t-station*{HEAVE_INTERVAL/HEAVE_LIFETIME:.8f})*{HEAVE_LIFETIME/(HEAVE_LIFETIME-(HEAVE_STEPS-1)*HEAVE_INTERVAL):.8f};
"""

# Project the fractured crust in world units. Thin hot joints follow the
# grain instead of painting identical horizontal stripes on all the plates.
HEAVE_ROCK="""
[branch] if(mode>=27. && mode<31.) {
    if(t<=0.||t>=.86)return 0.;
    float3 pt=(GetTranslatedWorldPosition(Parameters)-GetObjectTranslatedWorldPosition(Parameters))*.01;
    float2 uv=float2(.57*pt.x+.82*pt.y+.35*pt.z,pt.z-.31*pt.x+.16*pt.y);
    float grit=.43, fleck=.51;
    [branch] if(Parameters.ScreenPosition.w<3150.) {
        grit=Texture2DSampleLevel(HazeTex,HazeTexSampler,frac(uv*.22),1.25).r;
        fleck=Texture2DSampleLevel(HazeTex,HazeTexSampler,frac(uv*.87+grit*.14),1.55).r;
    }
    float crest=smoothstep(.0,.075,t)*(1.-smoothstep(.55,.82,t));
    float k=frac(mode*.677);
    float relief=saturate(grit*.74+fleck*.91-.24);
    float chip=saturate(.73+1.34*(relief-.34)-smoothstep(.33,.77,t));
    float vein=abs(frac(.68*uv.y+grit*.74+.24*fleck+station*.218)-.5);
    float fissure=(1.-smoothstep(.007,.033,vein))*smoothstep(.13,.56,relief);
    float heat=exp2(-6.2*max(0.,t-.13));
    float3 face=float3(.082,.053,.044)*(.11+k*.44+1.48*relief*relief)*(mode==30.?1.55:.69);
    float4 seam=Texture2DSampleLevel(CoalRibbon,CoalRibbonSampler,frac(uv*.21+.23*station),1.8);
    float quartz=saturate(.37*seam.a+seam.r);
    face+=heat*quartz*fissure*float3(3.6,1.45,.24);
    float ember=.8*fissure+.37*exp2(-38.*v)*relief+2.45*pow(relief,8.);
    return float4(face+float3(3.3,.48,.036)*heat*ember,alpha*crest*chip);
}
[branch] if(mode==6.) {
    float2 uv=float2(s,v)*float2(1.2,2.6)+station*.19;
    float d=Texture2DSampleLevel(HazeTex,HazeTexSampler,frac(uv),1.8).r;
    float grain=Texture2DSampleLevel(HazeTex,HazeTexSampler,frac(uv*2.1+d*.13),1.4).r;
    float cut=abs(v-.5+.19*(d-.4)+.098*(grain-.35)+.059*sin(s*8.+station));
    float edgeMask=smoothstep(.01,.21,min(v,1.-v));
    float glow=exp2(-cut*89.)+.44*exp2(-cut*18.)*grain;
    float fade=smoothstep(.0,.087,t)*(1.-smoothstep(.38,.93,t));
    float ash=saturate(.19+.61*d+.52*grain+.55*exp2(-cut*8.)-abs(v-.5));
    return float4(float3(.013,.006,.004)+edge*glow*exp2(-4.1*t),
                  alpha*fade*edgeMask*saturate(ash+glow)*smoothstep(.0,.06,min(s,1.-s)));
}
"""

def ink_source(travelling,heave=False):
    # A moving crest keeps a rolling core through the whole translation.
    # Its sparks still use the independent ballistic clock.
    if travelling:
        return INK.substitute(phase=PHASE,rock=MOLTEN,ordinate="UV.y",
            clock=("\n    float flight=t;\n"
                   "    if(mode<6. || mode>=32.)t=.145+.135*flight+.045*sin(18.*flight);\n    "),
            envelope="smoothstep(0.,.055,flight)*(1.-smoothstep(.89,1.,flight))*",
            depth_range="2250.,4120.",onset=".025",sweep=".025",decay="1.")
    return INK.substitute(phase=PHASE,rock=HEAVE_ROCK if heave else MOLTEN,clock=HEAVE_CLOCK if heave else "",
                          ordinate="UV.x>=32. ? UV.y : UV.y-2.*stageCode" if heave else "UV.y",
                          envelope="step(0.,t)*" if heave else "",depth_range="1620.,3000.",
                          onset=".225",sweep=".18",decay="1.-smoothstep(.095,.51,age)")


ADVANCE="""
float t=saturate((Clock-Timing.r)/max(.05,Timing.g));
return TransformLocalVectorToWorld(Parameters,float3(3200.*(t-.5),0.,0.));
"""

SCATTER_SOURCE=Template(MIRROR+"""

float t=saturate((Clock-Timing.r)/max(.05,Timing.g));
${clock}if(UV.x>=32.){
    float sector=fmod(floor((UV.x-32.)/6.),32.);
    float theta=sector*.19634954;
""" + PHASE + """
    float kick=1.-(1.-age)*(1.-age);
    float arc=4.*age*(1.-age);
    float seed=frac(sector*.533);
    float spread=kick*(51.+105.*seed);
    float h=age*(47.+103.*k);
    if(kind==1.||kind==3.) {
        spread=kick*(83.+121.*seed);
        h=(4.+15.*k)*arc-9.*age*age;
        if(kind==3.)spread-=smoothstep(.194,.714,age)*(135.+143.*seed);
    }else if(kind==2.){
        spread=kick*(107.+119.*seed);
        h=(21.+58.*k)*arc;
    }
    return TransformLocalVectorToWorld(Parameters,float3(cos(theta)*spread,sin(theta)*spread,h));
}
if(UV.x<26. || UV.x>=27.)return float3(0.,0.,0.);
float key=frac(UV.x);
float phase=saturate((t-.11*frac(key*17.))*(1.04+.32*frac(key*11.)));
float angle=key*6.2831853;
float distance=(73.+203.*frac(key*13.))*phase;
float z=4.*phase*(1.-phase)*($height);
return TransformLocalVectorToWorld(Parameters,float3(cos(angle)*distance,sin(angle)*distance,z));
""")
SCATTER=SCATTER_SOURCE.substitute(clock="",height="39.+156.*frac(key*7.)")
HEAVE_SCATTER=SCATTER_SOURCE.substitute(clock=HEAVE_CLOCK+"""
if(UV.x>=27. && UV.x<31.) {
    float h=900.*(UV.y-2.*stageCode);
    float kick=saturate(t/.218);
    float lifted=(1.-pow(1.-kick,3.))*(1.-smoothstep(.29,.76,t));
    return TransformLocalVectorToWorld(Parameters,float3(.19*h*(lifted-1.),0.,h*(lifted-1.)));
}
""",
    height="72.+(355.+station*119.)*pow(frac(key*7.),1.63)")


def shader(label,code):
    import unreal as u
    import ForwardSlashAssets as arc
    name='M_GS_'+label
    obj=arc.existing(name,MATERIALS)
    if obj:
        n,=[x for x in arc.editor.get_material_expressions(obj) if isinstance(x,u.MaterialExpressionCustom) and arc.get(x,'output_type')==u.CustomMaterialOutputType.CMOT_FLOAT4]
        graph_changed=arc.connect_surface_maps(obj,n,SURFACE_MAPS)
        if graph_changed or arc.get(n,'code')!=code:
            obj.modify()
            n.modify()
            arc.put(n,'code',code)
            assert not list(arc.editor.recompile_material(obj)),name
            arc.save(obj)
        return obj
    return arc.author_material(arc.tools.create_asset(name,MATERIALS,u.Material,u.MaterialFactoryNew()),
                               code,surface_maps=SURFACE_MAPS)

def materials(*,rim_only=False):
    import unreal as u
    import ForwardSlashAssets as arc
    rim=shader('Rim',ink_source(False))
    wheel=None if rim_only else shader('Wheel',ink_source(True))
    heave=None if rim_only else shader('Heave',ink_source(False,heave=True))
    for obj,code,bound in [(wheel,ADVANCE,1850.),(rim,SCATTER,292.),(heave,HEAVE_SCATTER,964.)]:
        if obj is None:continue
        nodes=arc.editor.get_material_expressions(obj)
        offset=next((n for n in nodes if isinstance(n,u.MaterialExpressionCustom)
                     and arc.get(n,'output_type')==u.CustomMaterialOutputType.CMOT_FLOAT3),None)
        if offset and arc.get(offset,'code')==code:continue
        obj.modify()
        if not offset:
            offset=arc.editor.create_material_expression(obj,u.MaterialExpressionCustom,-675,1010)
            arc.put(offset,'output_type',u.CustomMaterialOutputType.CMOT_FLOAT3)
            sources=[(u.MaterialExpressionTime,'Clock'),(u.MaterialExpressionVectorParameter,'Timing')]
            if obj!=wheel:sources.append((u.MaterialExpressionTextureCoordinate,'UV'))
            pins=[]
            for _,label in sources:
                pin=u.CustomInput()
                arc.put(pin,'input_name',label)
                pins.append(pin)
            arc.put(offset,'inputs',pins)
            for cls,label in sources:
                node=next(v for v in nodes if isinstance(v,cls) and (label!='Timing' or str(arc.get(v,'parameter_name'))=='BurstTiming'))
                assert arc.editor.connect_material_expressions(node,'',offset,label)
            assert arc.editor.connect_material_property(offset,'',u.MaterialProperty.MP_WORLD_POSITION_OFFSET)
        offset.modify()
        arc.put(offset,'code',code)
        arc.put(obj,'max_world_position_offset_displacement',bound)
        assert not list(arc.editor.recompile_material(obj))
        arc.save(obj)
    return rim,wheel,heave
