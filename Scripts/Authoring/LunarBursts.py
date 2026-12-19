"""One budgeted, animated mesh per release. Units are centimetres."""
import math
import unreal as u
import ForwardSlashAssets as art
from LunarGeometry import RINGS
FOLDER='/Game/Effects/ProjectJ/Combat/Spellblade/Lunar'
SHADER="""
float t=Timing.g>0?saturate((Clock-Timing.r)/Timing.g):.35;
float lane=floor(UV.x);
float x=frac(UV.x)/.875;
float y=UV.y;
float2 p=float2(x*6.8-t*.55,y*1.72+lane*.195);
float4 haze=Texture2DSample(HazeTex,HazeTexSampler,frac(p));
float4 grit=Texture2DSample(PlumeTex,PlumeTexSampler,frac(p*float2(3.4,5.1)+haze.r*.3));
float a=dot(haze.rgb,float3(.3,.5,.2));
float b=grit.r;
float teeth=frac(sin(floor(x*113.+lane)*15.21)*8914.);
float brush=.5+.25*sin(147.*x+3.*a)+.25*sin(x*68.-t*4.+b);
float age=saturate((t-.034*fmod(lane,3.))*1.35);
float taper=saturate(min(x,1.-x)*11.);
float d=lane<3.?y-age:lane<6.?y-.5:y-.55;
float tail=lane<3.?.29:.48;
float thin=lane>=6.?.44:.95;
float life=smoothstep(.0,.09,t)*(1.-smoothstep(.49,1.,t));
float mask=saturate(1.-abs(d)/tail);
float cut=abs(d+.103*(b-.5)+.085*(brush-.5)+.035*teeth);
float edge=exp2(-89.*cut)*thin*smoothstep(.24,.88,brush+.24*a);
float flame=saturate(mask*(.49+1.6*a+.92*b+.38*brush));
float3 ink=float3(.008,.001,.027);
float3 violet=float3(.69,.035,2.5);
float3 hot=float3(7.,4.6,9.);
float3 color=ink+violet*(.12*flame+.62*pow(mask,5.)*(brush+b)+.26*b)+hot*edge;
float alpha=saturate(flame*.92+edge);
if(lane<.5){
   // A torn shadow across the entire floor band, including behind the advancing front.
   float pool=smoothstep(.0,.24,y)*(1.-smoothstep(.66,1.,y))*smoothstep(.0,.24,min(x,1.-x));
   alpha=pool*saturate(.23+.8*brush+1.7*a+1.1*b)*smoothstep(-.22,.12,age-y);
   color=ink+violet*(.14*b+.065*brush)+hot*edge*.25;
}else if(lane>=24.){
   float seed=frac(lane*.618);
   float h=saturate(t*3.5-.5*seed);
   float axis=2.*x-1.+(seed-.5)*(y-.45);
   float spine=abs(axis)+y*.63+.055*b;
   float shade=step(.0,axis-.32*(y-.4));
   float rim=exp2(-59.*abs(spine-.62));
   color=ink+violet*(.015+.18*shade+.23*a+.36*b)+hot*rim*(.12+seed*.27);
   alpha=(1.-smoothstep(.61,.74,spine))*(1.-smoothstep(h-.19,h,y))*smoothstep(.01,.20,y);
}else if(lane>=6.){
   float shard=saturate(1.-abs(y-.48)*2.-abs(x-age)*3.7);
   color=lerp(ink,hot,step(.56,shard))+.44*violet;
   alpha=shard*2.;
}
return float4(color,saturate(alpha)*life*taper*(Timing.g>0?Timing.b:1.));
"""

def material():
    name='M_LunarFront'
    mat=art.existing(name,FOLDER)
    if not mat:
        mat=art.tools.create_asset(name,FOLDER,u.Material,u.MaterialFactoryNew())
        return art.author_material(mat,SHADER)
    node,=[x for x in art.editor.get_material_expressions(mat) if isinstance(x,u.MaterialExpressionCustom)]
    if art.get(node,'code').strip()!=SHADER.strip():
        mat.modify()
        art.put(node,'code',SHADER)
        art.editor.recompile_material(mat)
        art.save(mat)
    return mat

def build(name):
    v,idx=[],[]
    def strip(lane,segments,frame):
        for i in range(segments+1):
            t=i/segments
            j=len(v)
            for side in (0,1):
                v.append((lane+.875*t,side,frame(t,side)))
            if i:idx.extend([(j-2,j-1,j),(j,j-1,j+1)])
    ring=name in RINGS
    pair=name in ('Gate','Converge')
    wave=name in ('Crescent','Recall','Refract','WakeWave')
    if ring:
        lo,hi=RINGS[name]
        for j in range(2):
            def sector(t,s):
                a=math.tau*t+j*.68
                r=lo+(hi-lo)*(1-s if name=='Collapse' else s)
                if j:r*=.94+.055*math.cos(7*a+j)
                z=-86+5*math.sin(a*6)+j*(23+22*s)*(1+.65*math.cos(a*5))
                return r*math.cos(a),r*math.sin(a),z
            strip(j,37,sector)
    elif pair:
        for j in range(2):
            sign=1-2*j
            for k in range(2):
                def edge(t,s):
                    y=sign*(250 if name=='Gate' else 250-500*t)
                    return 1210*t,y+(s-.5)*(222-95*k),-87+s*(124+92*k)+25*math.sin(t*7+j)
                strip(3+j,18,edge)
    elif wave:
        length,width={'Crescent':(1600,535),'Refract':(1220,431),'WakeWave':(940,390),'Recall':(1000,370)}[name]
        for j in range(3):
            def front(t,s):
                w=t*2.-1.
                # The trailing sheet stays above the floor on both wings. Banking
                # it with the blade cuts one side off at the depth intersection.
                z=-58+11*w*w if j==0 else -17+72*w*w+(j-1)*(111*w+35)+17*math.sin(6*t+3*j)
                return s*length-w*w*205-40*j,width*w,z
            strip(j,24,front)
    else:
        rear=name=='RearArc'
        for j in range(3):
            def edge(t,s):
                a=(t-.5)*(3.45 if rear else 2.7)+math.pi*rear
                r=(265 if rear else 180)+(s-.5)*242+35*j
                return r*math.cos(a),r*math.sin(a),-64+s*142+(j-1)*math.sin(a)*148
            strip(3+j,19,edge)
    if ring or pair:
        for j in range(18):
            a=math.tau*(j+.39*math.sin(23*j))/18
            h=87+189*math.sin(51*j)**4
            def tooth(t,s):
                w=(t-.5)*(95+106*math.sin(j*12)**2)+s*126*math.cos(17*j)
                if ring:
                    r=lo+(hi-lo)*(.49+.19*math.cos(j*48))+s*97
                    return r*math.cos(a)-w*math.sin(a),r*math.sin(a)+w*math.cos(a),-102+h*s
                x=95+j*57+s*155
                y=250 if name=='Gate' else 250-500*x/1240
                return x,y*(1-2*(j%2))+w,-102+h*s
            strip(24+j,2,tooth)
    # Tangential splinters have different heights and never span the whole footprint.
    for j in range(18):
        a=j*2.39996
        r=(sum(RINGS[name])*.5 if ring else 232)+60*math.cos(j*5)
        x,y=r*math.cos(a),r*math.sin(a)
        if pair or wave:
            x=1060*(j+.5)/18.
            y=(250 if pair else 360)*(1-2*(j%2))
        if name=='RearArc':x=-abs(x)
        def fleck(t,s):
            return x+193*t*math.cos(a),y+170*t*math.sin(a)+14*s,-89+(120+141*math.sin(j*7)**2)*t+10*s
        strip(6+j,2,fleck)
    assert len(idx)<300
    return art.save_mesh('SM_Lunar_'+name,v,[(i,) for tri in idx for i in tri],material(),FOLDER)
