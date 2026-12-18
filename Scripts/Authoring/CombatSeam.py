"""Bake grounded spell residue. Gameplay segments never determine a floating mesh."""
import sys
from pathlib import Path
import unreal as u

sys.path.insert(0,str(Path(__file__).parent))
import CombatSurfaceResponse as surface

# Decal UV.x follows the projected cut. Each supported station has a stable
# offset and a different handedness. Keep all detail away from the box edges.
SHADER="""
float age=max(0.,Clock-Shape.x);
float t=saturate(age/max(.04,Timing.x));
float burst=step(4.5,Shape.y);
float seed=Timing.z;
float2 p=UV*2.-1.;
p.y*=seed<.5?-1.:1.;
float2 o=float2(seed*1.91,seed*3.77);
float2 uv=p*float2(.84,.39)+o;
float n=Texture2DSample(Grain,GrainSampler,frac(uv)).r;
float fine=Texture2DSample(Grain,GrainSampler,frac(uv*float2(2.76,3.23)+.29)).r;
float fleck=Texture2DSample(Grain,GrainSampler,frac(uv*float2(8.,7.2)+.54)).r;
float2 q=p;
q.y-=.15*sin(5.7*p.x+seed*18.)+.08*sin(13.4*p.x+seed*5.);
float edge=(1.-smoothstep(.51,.98,abs(p.x)))*(1.-smoothstep(.62,.98,abs(p.y)));
float r=length(q*float2(.81,1.34));
float cloud=1.-smoothstep(.09,.97,r+.57*(n-.48)+.32*(fine-.5));
float smoke=saturate(.21+.89*fine+.46*(fleck-.5));
float coverage=cloud*smoke;
float chips=frac(52.982*frac(dot(floor(UV*float2(195.,87.)),float2(.06711056,.00583715))));
float scatter=saturate(13.*(chips-.918))*smoothstep(.25,.75,fine);
float veins=0.;
float shine=0.;
// Off-axis, broken, tapering forks. No continuous strip along the segment.
[unroll] for (int branch=0;branch<3;++branch) {
    float s=frac(seed+.38197*branch);
    float y=q.y+(p.x+.5-s)*(.93*s-.52)+.42*(branch-1.);
    float zig=abs(frac(p.x*3.24+s*19.)-.5)-.25;
    float d=abs(y+.24*zig+.15*(fine-.5)+.27*(n-.5));
    float dash=smoothstep(.21,.67,n+.53*(fleck-.45)+.24*sin(p.x*10.+17.*s));
    float taper=1.-smoothstep(.04,.68,abs(p.x-.82+1.56*s));
    float broken=taper*dash;
    veins+=broken*exp2(-112.*d);
    shine+=broken*exp2(-19.*d);
}
float flash=1.-smoothstep(.01,.36,t);
float pulse=1.-smoothstep(.02,.31,age);
float roll=abs(r-(.075+.77*sqrt(t))+.16*(n-.5)+.13*(fine-.5));
float wash=burst*exp2(-16.*roll)*smoke*(1.-t);
float weight=edge*Shape.z*(1.-smoothstep(lerp(.49,.21,burst),1.,t));
float heat=lerp(.55+.74*pulse,1.24+2.85*flash,burst);
float aura=coverage*(.13+.24*fine)+shine*.76+veins*1.86+cloud*scatter*.63;
float light=heat*aura+wash*(.37+1.12*flash);
float dust=smoke*(.15+.56*wash)+scatter*.7;
float opacity=saturate(coverage*.83+shine+veins+wash*.84+scatter*cloud);
return float4(coverage,light*weight,dust,opacity*weight);
"""

def build():
    import SpellbladeParticles as particles
    mask=u.load_asset(particles.wake['WAKE_MASK'])
    assert mask
    surface.build('M_CombatSeam',SHADER,mask)
    u.log('ART_RESULT ground seam decal')

if __name__=='__main__':
    build()
