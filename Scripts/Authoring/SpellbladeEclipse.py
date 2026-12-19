"""Bake ribbons around the existing contact band, conserving the hit sockets and one mesh draw."""
import math
import random
import json
import re
import runpy
import sys
from pathlib import Path
import unreal as u

HERE=Path(__file__).parent
sys.path.insert(0,str(HERE))
import ForwardSlashAssets as art
import CombatMotionDetails as details
from BladeArcGuide import cross, unit, rim
from SpellbladeRoutes import MOVES
fx=runpy.run_path(str(HERE/'Bind-SkillEffects.py'))
assets, editor = art.assets, art.editor
get,put,save=art.get,art.put,art.save
folder='/Game/Effects/ProjectJ/Combat/Spellblade/Eclipse'
load=fx['load']

# Extra UV islands share the strike mesh and clock. Only the central blade
# defines the floor sockets. Spark travel is independent of the stationary rim.
FILAMENTS="""
[branch] if (UV.x >= 64.) {
    float lane=floor(UV.x)-64.;
    float s=frac(UV.x)/.875;
    float t=saturate((age-.013*lane)*1.28);
    float head=1.-(1.-t)*(1.-t);
    float w=.11+.29*frac(lane*.618);
    float r=(s-head)/w;
    float razor=abs(UV.y*2.-1.)+abs(r)*.94;
    float cut=1.-smoothstep(.60,.95,razor);
    float hot=1.-smoothstep(.05,.42,abs(r+.12));
    float life=smoothstep(.0,.10,t)*(1.-smoothstep(.39,.99,t));
    float3 facet=lerp(float3(.014,.002,.04),Tint.rgb*1.83,step(4.,lane));
    float3 light=lerp(facet,float3(6.,3.6,8.),hot*(1.-t)*step(1.5,lane));
    return float4(light,opacity*cut*life);
}
[branch] if (UV.x >= 60.) {
    float layer=floor(UV.x)-60.;
    float s=frac(UV.x)/.875;
    float t=age-.19*s-.042*layer;
    float2 tc=float2(s*1.47-t*.46,UV.y*1.08+layer*.37);
    float4 inkTex=Texture2DSampleGrad(PlumeTex,PlumeTexSampler,frac(tc),sparkDx*float2(1.29,1.08),sparkDy*float2(1.29,1.08));
    float n=saturate(max(inkTex.r,max(inkTex.g,inkTex.b))*inkTex.a);
    float cut=UV.y-.14*s+.27*n-.36*t;
    float taper=saturate(s*9.)*saturate((1.-s)*7.);
    float wash=smoothstep(.08,.65,cut)*(1.-smoothstep(.73,.96,UV.y));
    float peel=exp2(-38.*abs(cut-.71))*smoothstep(.18,.64,n);
    float fade=smoothstep(-.06,.062,t)*(1.-smoothstep(.16,.75,t));
    return float4(float3(.008,.001,.022)+Tint.rgb*(.16*n*n+peel*.84),
                  opacity*fade*taper*wash*.86);
}
[branch] if (UV.x >= 51.) {
    float lane=floor(UV.x)-51.;
    float s=frac(UV.x)/.875;
    float t=age-s*.216-lane*.062;
    float core=1.-smoothstep(.16,.50,abs(UV.y-.5));
    float pulse=exp2(-6.*abs(t-.106));
    float taper=saturate(7.*s*(1.-s));
    float life=smoothstep(-.04,.046,t)*(1.-smoothstep(.14,.55,t));
    return float4(Tint.rgb*1.26+float3(3.5,1.9,5.8)*pulse,opacity*life*taper*core);
}
"""
BODY="""
float x=UV.x;
float y=UV.y;
float t=age-x*.132;
float2 uvInk=float2(x*1.62-age*.78,y*1.86);
float4 smoke=Texture2DSampleGrad(HazeTex,HazeTexSampler,frac(uvInk),sparkDx*float2(1.42,1.86),sparkDy*float2(1.42,1.86));
float grain=saturate(max(smoke.r,max(smoke.g,smoke.b))*smoke.a);
float2 brushUV=float2(x*4.6-age*.96,y*9.2+grain*.56);
float4 chips=Texture2DSampleGrad(PlumeTex,PlumeTexSampler,frac(brushUV),sparkDx*float2(4.025,9.2),sparkDy*float2(4.025,9.2));
float breakup=saturate(max(chips.r,max(chips.g,chips.b))*chips.a);
float rim=abs(y-.795);
float aa=clamp(.42*(abs(sparkDx.y)+abs(sparkDy.y)),.004,.055);
float core=1.-smoothstep(.010,.030+aa,rim);
float halo=exp2(-rim*17.);
float pulse=exp2(-abs(x-age*3.16+.18)*4.6);
float taper=smoothstep(.0,.052,y)*(1.-smoothstep(.925,.999,y));
float brush=smoothstep(.03,.44,y+.22*grain-.62*max(0.,t-.14));
float threads=1.-smoothstep(.0,.012+aa,min(abs(y-.914),abs(y-.23-.38*x)));
float flare=1.-smoothstep(.135,.60,t);
float life=smoothstep(-.077,.01,t)*(1.-smoothstep(.235,.874,t));
// Cut short strands out of the interior, leaving the blade silhouette stable.
float fibre=sin(91.*y+13.*x+4.*grain+2.*sin(8.*x-7.*age));
float rake=sin(57.*x-18.*age+21.*y+grain*14.);
float breaks=saturate(.31+.32*fibre+.31*rake+.34*grain+.21*breakup);
float splinters=pow(breaks,6.)*smoothstep(.12,.51,y);
float rakeInk=abs(frac(y*8.4+x*(1.7+1.3*y)+.50*grain+.23*breakup)-.5);
float tooth=1.-smoothstep(.018,.13+aa,rakeInk);
float scratch=tooth*smoothstep(.08,.62,grain+breakup*.51)*smoothstep(.18,.61,y);
brush*=lerp(.09+.84*breaks+.43*scratch,1.,saturate(halo*1.92));
float3 ink=float3(.006,.0006,.015)+Tint.rgb*grain*grain*.092;
float3 violet=Tint.rgb*((.56+breaks)*halo+threads*(.18+.64*grain)+.86*splinters+.52*scratch);
float3 shine=float3(4.2,2.45,6.5)*(core*(.68+pulse*1.86)+splinters*(.21+.48*pulse)+scratch*breaks*.44);
return float4(ink+(violet+shine)*(.09+flare),opacity*life*taper*max(brush,core));
"""

def palette():
    # Share the old atlas sampling for vapor and sparks without editing
    # M_ForwardArc used by the Greatsword.
    split='[branch] if (UV.x > 1.5)'
    assert art.ARC_DETAILS.count(split)==1
    # Keep vapor clear of the bright rim even when the renderer reorders
    # triangles in the same translucent draw.
    details=art.ARC_DETAILS.replace('fade * vapor','fade * vapor * smoothstep(.31,.66,UV.y)')
    shader=details.replace(split,FILAMENTS+split)+BODY
    mat=art.existing('M_Eclipse',folder)
    if not mat:
        mat=art.tools.create_asset('M_Eclipse',folder,u.Material,u.MaterialFactoryNew())
        art.author_material(mat,shader)
    node,=[n for n in editor.get_material_expressions(mat) if isinstance(n,u.MaterialExpressionCustom)]
    changed=get(node,'code').strip()!=shader.strip()
    if changed:
        mat.modify()
        node.modify()
        put(node,'code',shader)
    errors=list(editor.recompile_material(mat))
    assert not errors,errors
    if changed:save(mat)
    result={}
    for style,color in dict(edge=(.63,.115,2.1),cross=(.86,.065,2.65),
                            orbit=(.54,.12,2.75),rift=(1.08,.055,2.15)).items():
        name='MI_Eclipse_'+style
        mi=art.existing(name,folder)
        if not mi:
            mi=art.tools.create_asset(name,folder,u.MaterialInstanceConstant,u.MaterialInstanceConstantFactoryNew())
            editor.set_material_instance_parent(mi,mat)
        editor.set_material_instance_vector_parameter_value(mi,'Rim',u.LinearColor(*color,1.))
        save(mi)
        result[style]=mi
    return result

def fringe(vertices,indices,sections,bands,height,style):
    # Two tapered accent edges and two ink strokes. Use a fixed transform
    # around the donor path so the silhouette cannot ripple during the flash.
    extent={'edge':1.09,'cross':1.42,'orbit':1.84,'rift':1.43}[style]
    def frame(layer,t):
        p,d,o=rim(vertices,(layer%bands)*3*(sections+1),sections,t)
        n=unit(cross(d,o))
        return p,d,o,([-x for x in n] if n[2]<0 else n)

    def quad(j):
        indices.extend((k,) for k in (j,j+1,j+2,j+2,j+1,j+3))

    # Four original blades already provide the secondary contour.
    for layer in range(2 if bands>=4 else 0,4):
        ink=layer>=2
        tile=(60 if ink else 51)+layer%2
        side=-1. if layer%2 else 1.
        start=len(vertices)
        for i in range(sections+1):
            t=i/sections
            p,d,o,n=frame(layer,t)
            a=t*2.-1.
            w=max(.001,1.-a*a)**.76
            reach=(13.+side*10.-(68. if ink else 0.)-a*a*39.)*extent
            lift=side*(17.+w*13.)*extent
            if style=='cross':
                lift+=side*a*78.
            if style=='orbit':
                reach-=132.*a*a
            if style=='rift':
                lift+=side*32.*w
            for v in (0.,1.):
                width=(v-.5)*w*((67. if ink else 5.4)*extent)
                pos=[x+y*(a*48.+side*24.)*extent+r*(reach+width)+z*(lift+width*.88)
                     for x,y,r,z in zip(p,d,o,n)]
                pos[2]=max(pos[2],4.-height)
                vertices.append((tile+.875*t,v,pos))
            if i<sections:
                quad(start+2*i)

    # Scatter glints along the blade tangent, leaving its centre unobscured.
    # The cards stay in mesh space, including when the camera changes sides.
    rng=random.Random(229811+bands)
    count={'edge':53,'cross':78,'orbit':88,'rift':84}[style]
    for k in range(min(count,(1024-len(indices)//3)//2)):
        t=rng.uniform(.045,.958)
        p,d,o,n=frame(k,t)
        sideways=rng.uniform(-.84,1.21)
        upward=rng.uniform(-.61,1.37)
        along=1. if k%6 else -.56
        direction=unit([x*along+y*sideways+z*upward for x,y,z in zip(d,o,n)])
        across=unit(cross(direction,(.18,-.78,.60)))
        length=rng.uniform(53.,193.)*extent
        width=rng.uniform(1.9,5.5)*(1.66 if k%8<3 else 1.)
        offset=rng.uniform(-36.,16.)
        origin=[a+b*offset for a,b in zip(p,o)]
        j=len(vertices)
        for s in (0.,1.):
            for v in (0.,1.):
                pos=[a+b*s*length+c*(v-.5)*width for a,b,c in zip(origin,direction,across)]
                pos[2]=max(pos[2],4.-height)
                vertices.append((64.+k%8+.875*s,v,pos))
        quad(j)
    assert len(indices)//3<=1024

def cast_effect(attack,name):
    # This brief hand spark belongs to casting. The completed effect still
    # owns the persistent aura and gameplay duration through its GameplayCue.
    hand,color={'Focus':('hand_r',(1.2,.32,3.6,1.)),
                'Mend':('hand_l',(.22,2.8,2.1,1.)),
                'Haste':('hand_r',(2.7,.19,1.1,1.))}[name]
    tag='PresentationCue.Combat.Discharge'
    montage=get(attack,'montage')
    fx['notify'](montage,u.Project_JAnimNotifyState_CombatPresentationCue,.12,
                 min(.52,montage.get_play_length()*.44),tag)
    return fx['cue'](tag,fx['skill_art'].system_path('Hit1'),'CHARACTER_MESH',socket=hand,
        scale=.31,looping=True,colors={'User.Color_Flash':color,'User.Color_Sparks1':color,
                                     'User.Color_Spiral1':color,'User.Color_Smoke':(.02,.005,.043,.22)})

def enhance():
    mats=palette()
    guides=json.loads((HERE/'BladeArcGuides.json').read_text())
    style=load('/Game/DataAssetSets/CombatStyle/Spellblade/DA_CombatStyle_Spellblade_Longblade')
    cps=get(style,'combat_presentation_set')
    mapping={get(row,'attack_tag').export_text():row for row in get(cps,'attack_presentations')}
    table=[]
    made={}
    variants={v.name:v for v in MOVES}
    for n in get(get(style,'combo_definition'),'nodes'):
        attack=get(n,'attack_definition')
        name=attack.get_name().removeprefix('DA_Attack_Spellblade_Longblade_').removeprefix('DA_Attack_SB_')
        mv=variants.get(name)
        src=mv.source if mv else name
        motif=mv.motif if mv else {'Light02':'cross','Light03':'orbit','ChargeRelease':'rift','RightAttack':'rift',
                   'Flurry_4':'orbit','Twin1':'cross','SprintAttack':'cross','Bash4':'rift'}.get(src,'edge')
        row=mapping[get(attack,'attack_tag').export_text()]
        profile=get(row,'profile')
        cues=[c.copy() for c in get(profile,'cues')]
        changed=False
        if name in ('Focus','Mend','Haste'):
            marker=fx['tag']('PresentationCue.Combat.Discharge').export_text()
            cues=[c for c in cues if get(c,'cue_tag').export_text()!=marker]
            cues.append(cast_effect(attack,name))
            changed=True
            assert u.Project_JAssetMigrationLibrary.validate_combat_asset(attack),name
        for i,c in enumerate(cues):
            text=c.export_text()
            old=get(c,'world_burst_mesh')
            if old and get(c,'sampled_blade_length_cm')>0:
                sub=int(get(c,'cue_tag').export_text()==fx['tag']('PresentationCue.Combat.FollowThrough').export_text())
                guide=guides[src][sub]
                shape=fx['stroke_style'](src,sub)
                bands=fx['band_counts'].get(src,1)
                mesh_name=f'SM_Eclipse_{src}_{sub}_{motif}'
                if mesh_name not in made:
                    mesh=art.geometry(mesh_name,shape,guide,'',bands,True,
                        breadth={'edge':1.49,'cross':1.56,'orbit':1.62,'rift':1.58}[motif],
                        ornament=lambda *args:fringe(*args,motif),material_override=mats[motif],destination=folder)
                    made[mesh_name]=mesh
                mesh=made[mesh_name]
                text=text.replace(old.get_path_name(),mesh.get_path_name())
                # Slightly longer trail on finishing moves without extending the active hit.
                duration={'edge':.39,'cross':.44,'orbit':.56,'rift':.51}[motif]
                text=re.sub(r'BurstSeconds=[\d.]+',f'BurstSeconds={duration}',text)
                c.import_text(text)
                assert get(c,'world_burst_mesh')==mesh
                changed=True
            system=get(c,'niagara_system')
            if not system: continue
            # Keep warning, trajectory and radius intact. Colour only the
            # secondary magic. Surface pigments still come from the hit.
            if system.get_name()=='NS_CombatTrail':
                cues[i]=fx['cue'](str(u.GameplayTagLibrary.get_tag_name(get(c,'cue_tag'))),fx['trail'],'WEAPON',
                    'WeaponGroundProbe_Tip',looping=True,finish_trail=True,
                    floats={'User.Lifetime_Trail':.125 if src not in ('Flurry_1','Flurry_2') else .089},
                    colors={'User.Color_':(.57,.095,1.38,.83)})
                changed=True
            elif system.get_name().startswith('NS_Free_Magic_') and name not in ('Focus','Mend','Haste'):
                colors=dict(get(c,'color_overrides'))
                for channel in colors:
                    tok=str(channel).split('_')[-1]
                    if tok.startswith(('Ray','Flash','Sparks')):
                        colors[channel]=u.LinearColor(1.75,.65,3.65,1.)
                    elif tok.startswith(('Trace','Wave','Spiral')):
                        colors[channel]=u.LinearColor(.85,.12,2.05,.95)
                    elif tok=='Smoke':
                        colors[channel]=u.LinearColor(.022,.008,.044,.58)
                new=','.join(f'("{k}",{v.export_text()})' for k,v in colors.items())
                if new:
                    replace, count=re.subn(r'ColorOverrides=\(.*?\)(?=,\w+=|\)$)',lambda _:f'ColorOverrides=({new})',text)
                    if count:
                        c.import_text(replace)
                        assert len(get(c,'color_overrides'))==len(colors)
                        changed=True
        if details.bind(name,cues) or changed:
            path='/Game/DataAssetSets/Presentation/Spellblade/Arts/DA_AP_SB_'+name
            profile=fx['profile'](path,cues)
            assert u.Project_JAssetMigrationLibrary.validate_combat_asset(profile),name
        table.append(fx['entry'](attack,profile))
    assert len(table)==len(mapping),(len(table),len(mapping))
    for obj in fx['dirty'].values():save(obj)
    fx['array'](cps,'attack_presentations',table)
    assert u.Project_JAssetMigrationLibrary.validate_combat_asset(cps)
    save(cps)
    u.log(f'ART_RESULT {len(table)} mapped, {len(made)} distinct meshes')

if __name__=='__main__':
    if '-RefreshMotionDetails' in u.SystemLibrary.get_command_line().split():
        import CombatSeam
        details.build()
        CombatSeam.build()
    if '-RefreshSurface' in u.SystemLibrary.get_command_line().split():
        import CombatSurfaceResponse
        CombatSurfaceResponse.build()
    enhance()
