"""Bake ribbons around the existing contact band, conserving the hit sockets and one mesh draw."""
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
from SpellbladeRoutes import LUNAR_NAMES, MOVES
from SpellbladeMobility import MOTION
from SpellbladeLunar import fit_trail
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
// Two torn plumes from the blade, never a separate continuous ring.
// Only interior striations advect. The cutting edge stays geometrically fixed.
[branch] if (UV.x >= 54.) {
    float layer=floor(UV.x)-54.;
    float s=frac(UV.x)/.875;
    float t=age-.148*s-.042*layer;
    float2 scale=float2(2.74,3.16);
    float2 tc=float2(s,UV.y)*scale+float2(-.72*age,.48*layer);
    float4 grainTex=Texture2DSampleGrad(HazeTex,HazeTexSampler,frac(tc),sparkDx*scale,sparkDy*scale);
    float grain=saturate(max(grainTex.r,max(grainTex.g,grainTex.b))*grainTex.a);
    float edge=abs(UV.y-.73);
    float aa=clamp(.39*(abs(sparkDx.y)+abs(sparkDy.y)),.004,.067);
    float hot=1.-smoothstep(.007,.025+aa,edge);
    float aura=exp2(-edge*9.);
    float rake=sin(UV.y*80.+8.*s+grain*4.6)*.26+sin(36.*s-17.*age+19.*UV.y)*.27;
    float fleck=smoothstep(.29,.84,rake+grain*.52+.30);
    float filament=smoothstep(.87,.99,cos((UV.y+.061*grain)*48.-12.*s+layer*2.));
    float light=exp2(-6.8*abs(s-3.9*age+.34));
    float face=smoothstep(.0,.42,UV.y+.22*grain)*(1.-smoothstep(.78,.98,UV.y));
    float shred=saturate(.12+fleck*.64+filament*grain+.37*aura+hot);
    float taper=saturate(8.*s*(1.-s));
    float fade=smoothstep(-.073,.022,t)*(1.-smoothstep(.19,.73,t));
    float3 glint=float3(5.4,2.96,7.2)*(hot*(.69+light)+.35*fleck*filament);
    float3 body=Tint.rgb*(.24+1.13*aura+.83*fleck+.67*filament*grain);
    return float4((body+glint)*(.98-.50*smoothstep(.10,.57,t)),
                  opacity*fade*taper*face*shred*(.94-.19*layer));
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
from EclipseBrush import BODY, BREADTH, fringe, stroke, style_for, ink_weight
import LunarBursts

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
        desired=u.LinearColor(*color,1.)
        if editor.get_material_instance_vector_parameter_value(mi,'Rim')!=desired:
            editor.set_material_instance_vector_parameter_value(mi,'Rim',desired)
            save(mi)
        result[style]=mi
    return result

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

def enhance(accents_only=False, strikes_only=False):
    from LunarStroke import LANCES, CONTACT_SIZE
    partial = accents_only or strikes_only
    mats={} if strikes_only else palette()
    for move in MOVES:
        if move.name in LUNAR_NAMES and (MOTION[move.name].shape in CONTACT_SIZE
                                        or accents_only and move.name in LANCES):
            LunarBursts.build(move)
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
        if not strikes_only:
            src,motif=style_for(name,mv)
        row=mapping[get(attack,'attack_tag').export_text()]
        profile=get(row,'profile')
        cues=[c.copy() for c in get(profile,'cues')]
        changed=False
        if not strikes_only or MOTION[name].shape in LunarBursts.BODY_LIFE:
            changed=LunarBursts.impact(name,attack,cues,fx)
        if name in LUNAR_NAMES:
            changed=fit_trail(mv,get(attack,'montage'),cues,fx) or changed
        elif mv:
            fx['fit_arrival'](mv,attack,cues)
        if not partial and name in ('Focus','Mend','Haste'):
            marker=fx['tag']('PresentationCue.Combat.Discharge').export_text()
            cues=[c for c in cues if get(c,'cue_tag').export_text()!=marker]
            cues.append(cast_effect(attack,name))
            changed=True
            assert u.Project_JAssetMigrationLibrary.validate_combat_asset(attack),name
        for i,c in enumerate(() if strikes_only else cues):
            text=c.export_text()
            old=get(c,'world_burst_mesh')
            if old and get(c,'sampled_blade_length_cm')>0:
                sub=int(get(c,'cue_tag').export_text()==fx['tag']('PresentationCue.Combat.FollowThrough').export_text())
                weight=ink_weight(src,motif,sub)
                if accents_only and not weight:
                    continue
                guide=guides[src][sub]
                shape=fx['stroke_style'](src,sub)
                bands=fx['band_counts'].get(src,1)
                mesh_name,duration=stroke(src,motif,sub)
                if mesh_name not in made:
                    mesh=art.geometry(mesh_name,shape,guide,'',bands,True,
                        breadth=BREADTH[motif],
                        ornament=lambda *args:fringe(*args,motif,weight),material_override=mats[motif],destination=folder)
                    made[mesh_name]=mesh
                mesh=made[mesh_name]
                if accents_only:
                    assert old==mesh, (name, old, mesh)
                    continue
                text=text.replace(old.get_path_name(),mesh.get_path_name())
                # Slightly longer trail on finishing moves without extending the active hit.
                text=re.sub(r'BurstSeconds=[\d.]+',f'BurstSeconds={duration}',text)
                c.import_text(text)
                assert get(c,'world_burst_mesh')==mesh
                changed=True
            if accents_only:
                continue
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
        if (not partial and details.bind(name,cues)) or changed:
            path='/Game/DataAssetSets/Presentation/Spellblade/Arts/DA_AP_SB_'+name
            if partial:
                assert profile==load(path), name
            profile=fx['profile'](path,cues)
            assert u.Project_JAssetMigrationLibrary.validate_combat_asset(profile),name
        table.append(fx['entry'](attack,profile))
    assert len(table)==len(mapping),(len(table),len(mapping))
    for obj in fx['dirty'].values():save(obj)
    if not partial:
        fx['array'](cps,'attack_presentations',table)
    assert u.Project_JAssetMigrationLibrary.validate_combat_asset(cps)
    if not partial:
        save(cps)
    from CombatEffectPolicy import run
    run(True)
    u.log(f'ART_RESULT {len(table)} mapped, {len(made)} distinct meshes')

if __name__=='__main__':
    if '-RefreshMotionDetails' in u.SystemLibrary.get_command_line().split():
        import CombatSeam
        details.build()
        CombatSeam.build()
    if '-RefreshSurface' in u.SystemLibrary.get_command_line().split():
        import CombatSurfaceResponse
        CombatSurfaceResponse.build()
    args = u.SystemLibrary.get_command_line().split()
    enhance('-RefreshAccents' in args, '-RefreshStrikeCues' in args)
