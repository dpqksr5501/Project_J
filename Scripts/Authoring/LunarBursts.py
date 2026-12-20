"""Open cuts and pressure fronts. One UV-animated section, no spawned trail actors."""
import unreal as u
import ForwardSlashAssets as art
from LunarStroke import geometry

FOLDER='/Game/Effects/ProjectJ/Combat/Spellblade/Lunar'
# One moving ink wash, two crossing edges and a few independently moving
# glints. The detached attacks use the same stable edge as the sword strokes.
from EclipseBrush import BODY

SHADER=art.GLINT_DERIVATIVES+"""
float age=Timing.g>0?saturate((Clock-Timing.r)/max(Timing.g,.01)):.24;
float lane=floor(UV.x);
float s=saturate(frac(UV.x)/.875);
float seed=frac(lane*.618034+.13);
float start=smoothstep(.0,.115,s)*(1.-smoothstep(.79,1.,s));
float gate=Timing.g>0?Timing.b:1.;
float3 violet=float3(.49,.048,1.92);
float3 iris=float3(1.33,.31,3.54);
float3 white=float3(5.9,3.48,8.4);
float aaY=clamp(fwidth(UV.y),.005,.083);
[branch] if(lane<1.5){
    float opacity=gate*start*(lane<.5?1.:.73)*smoothstep(-.03,.13,age*5.4+.2-s-.14*lane);
""" + BODY.replace('float x=UV.x;', 'float x=s;').replace('Tint.rgb','float3(.57,.056,2.35)') + """
}
float y=UV.y;
float t=saturate(age-.03*seed);
float head=saturate(1.-pow(1.-saturate(t*(1.12+seed*.5)),2.));
float2 uv=float2(s*3.-t*.62+seed,y*.95+.75*seed);
float4 ink=Texture2DSampleGrad(HazeTex,HazeTexSampler,frac(uv),sparkDx*float2(3.,.95),sparkDy*float2(3.,.95));
float density=saturate(max(ink.r,max(ink.g,ink.b))*ink.a);
float f=abs(y-.5);
float3 col=0.;
float a=0.;
[branch] if(lane<7.5){
    float d=abs(y-.65);
    float core=1.-smoothstep(.015,.051+aaY,d);
    float halo=exp2(-9.*d);
    float tooth=smoothstep(.2,.94,.48+.22*sin(y*57.+s*12.+density*6.)+.63*density);
    float breakage=smoothstep(.08,.58,density+.24*sin(12.*s+lane*4.+3.*density)+.14);
    float curl=smoothstep(.025,.59,y)*(1.-smoothstep(.48,.85,y));
    float tail=tooth*curl;
    float flare=exp2(-10.*abs(s-2.8*t-.14*seed));
    col=white*core*(.23+.76*flare)+iris*halo*.42+violet*tail*.57;
    float torn=smoothstep(.15,.72,density+.22*sin(22.*s+lane*2.+6.*density)+.2);
    a=saturate(.55*halo+core+.83*tail)*breakage*torn*smoothstep(-.01,.15,4.7*t+.23-s);
}
else if(lane<31.5){
    float peel=smoothstep(.09,.65,y+density*.23)*(1.-smoothstep(.41,.98,y));
    float broken=smoothstep(.13,.8,density+.38*sin(s*22.+y*13.+density*8.));
    col=float3(.009,.001,.029)+violet*(.05+.61*broken)*density;
    a=peel*broken*(1.-smoothstep(.19,.86,t-.2*s))*.86;
}
else{
    float center=.16+head*.88;
    float l=saturate(1.-abs(s-center)*(3.+seed*3.7));
    float tip=1.-smoothstep(.008,.028+aaY+.31*l,f);
    float light=exp2(-19.*abs(s-center));
    col=lerp(iris,white,light)*(.5+seed*.61);
    a=tip*l*smoothstep(.0,.05,t)*(1.-smoothstep(.58,.99,head));
}
return float4(col,start*a*(1.-smoothstep(.34,.95,t))*gate);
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
        node.modify()
        art.put(node,'code',SHADER)
        assert not list(art.editor.recompile_material(mat))
        art.save(mat)
    return mat

def build(m):
    from CombatEffectLOD import bake,screens
    mesh=art.save_mesh('SM_Lunar_'+m.name,*geometry(m,0),material(),FOLDER)
    bake(mesh,[geometry(m,i) for i in (1,2)],screens(mesh.get_bounds().sphere_radius))
    return mesh
