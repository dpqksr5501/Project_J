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
import SpellbladeBasics as basics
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
HEIGHT="""
// Rise along U in the actual released frame. Screen-space Y would mistake
// a flat forward thrust for a vertical cut on a high camera. Compute the
// gradients before the UV-island branches and keep edge-on faces finite.
float cutZ=GetTranslatedWorldPosition(Parameters).z-GetObjectTranslatedWorldPosition(Parameters).z;
float jac=sparkDx.x*sparkDy.y-sparkDy.x*sparkDx.y;
float duZ=ddx(cutZ)*sparkDy.y-ddy(cutZ)*sparkDx.y;
float rise=clamp(duZ*sign(jac)/max(abs(jac),1.e-9),-850.,850.);
// A single tilted brush is reused by horizontal and falling attacks.
// Leave the low end open even when it is the last part of the sweep.
float incline=smoothstep(200.,430.,abs(rise));
float shoulder=smoothstep(-177.,54.,cutZ);
float crown=smoothstep(35.,172.,cutZ);
float high=max(crown,shoulder*incline);
float below=incline*(1.-smoothstep(-142.,-18.,cutZ));
// In a stack of translucent blades even a faint repeated tip becomes
// opaque. Roll off before the crest and leave only a thin glint there.
"""
FLIGHT="""// Flight cards use 4 groups of 12 phases. Height attenuation for the
// blade would also erase fragments travelling above a sloping edge.
[branch] if (UV.x >= 80.) {
    float tile=floor(UV.x)-80.;
    float kind=floor(tile/12.);
    float phase=tile-kind*12.;
    float randomPhase=frac(tile*.618034+.31);
    float s=frac(UV.x)/.875;
    float y=2.*UV.y-1.;
    float start=.026*phase+.038*randomPhase;
    float duration=min(.98-start,.54+.19*randomPhase+.053*kind);
    float t=saturate((age-start)/duration);
    float life=smoothstep(.0,.10,t)*(1.-smoothstep(.48,1.,t));
    float head=.055+.85*t*(2.-t);
    float h=s-head;
    float3 blue=float3(.21,1.36,3.35);
    float3 violet=Tint.rgb*1.67+float3(.47,.09,.32);
    float3 hue=lerp(blue,violet,step(.42,randomPhase));
    float3 white=float3(4.1,4.3,6.);
    float flash=exp2(-19.*abs(t-.14-.41*randomPhase));
    float alpha=0.;
    float3 light=hue;
    if (kind<.5) {
        // Fast needles, with a fine tail and a white leading point.
        float width=saturate(1.-abs(h)*(h<0.? 5.1 : 29.));
        float core=1.-smoothstep(.015,.21,abs(y)/max(.04,width));
        float tip=exp2(-65.*abs(h)-8.*abs(y));
        alpha=width*(core+.32*exp2(-6.*abs(y)));
        light=hue*(.59+.58*width)+white*(.72*tip+.19*core);
    } else if (kind<1.5) {
        // Asymmetrical tumbling glass. A dark face separates adjacent glints.
        float turn=sin(8.*t+phase*2.4);
        float v=(y-.17*turn)*2.35;
        float cut=h*17.5+v*(randomPhase-.5);
        float dist=abs(cut)+abs(v)*(.92+.6*abs(turn));
        float facet=smoothstep(-.08,.05,cut+.29*v);
        float rim=smoothstep(.5,.78,dist);
        alpha=1.-smoothstep(.67,.96,dist);
        light=lerp(float3(.035,.008,.12),hue*.92,facet)+white*(rim*.18+flash*.61);
    } else if (kind<2.5) {
        // A bright mote and two grains separate as they slow down.
        float2 d=float2(h*5.,y);
        float r=length(d);
        float fleck=min(length(d+float2(.25,.48)),length(d+float2(.56,-.38)));
        float speck=1.-smoothstep(.015,.125,fleck);
        float spark=1.-smoothstep(.035,.19,r);
        alpha=saturate(spark+speck+.27*exp2(-5.*r));
        light=hue+white*(.25+.75*flash)*(spark+.6*speck);
    } else {
        // A few torn wisps break the even contour under the faster streaks.
        float2 f=float2(1.54,1.21);
        float2 tc=float2(s,UV.y)*f+float2(-t*.48,randomPhase);
        float4 tex=Texture2DSampleGrad(HazeTex,HazeTexSampler,frac(tc),sparkDx*f,sparkDy*f);
        float ink=saturate(max(tex.r,max(tex.g,tex.b))*tex.a);
        float wash=saturate(1.-abs(h)*3.7-y*y);
        alpha=wash*wash*(.15+.46*ink);
        light=hue*(.075+.65*ink*ink);
    }
    return float4(light,opacity*life*saturate(alpha)*(.54+.36*randomPhase)*(1.-.65*crown));
}
"""
FILAMENTS=HEIGHT+FLIGHT+"""float pigmentFall=1.-high;
opacity*=.018+.982*pigmentFall*pigmentFall;
// Curved sub-strokes, with separate optical falloffs for the body and needles.
[branch] if (UV.x >= 72.) {
    float lane=floor(UV.x)-72.;
    float u=saturate(frac(UV.x)/.875);
    float v=UV.y*2.-1.;
    float seed=frac(.618*lane+.14);
    // Let a fine, low reflection arrive with the contact. The hot
    // front still travels in signed U order, including descending cuts.
    float local=age-(.27+.105*seed)*u-.068*seed;
    float contact=below*smoothstep(-.025,.09,age)*(1.-smoothstep(.30,.76,age));
    float life=smoothstep(-.06,.028,local)*(1.-smoothstep(.165,.73,local));
    life=max(life,contact*.86);
    float2 scale=float2(1.34,1.65);
    float2 tc=float2(u,UV.y)*scale+float2(-.84*age,seed);
    float3 sampleInk=Texture2DSampleGrad(VeinTex,VeinTexSampler,frac(tc),sparkDx*scale,sparkDy*scale).rgb;
    float fibre=sin(v*27.+u*13.+sampleInk.b*4.-age*6.);
    float ridge=exp2(-11.*abs(v+.19*sin(u*6.+seed*8.)));
    float fine=pow(saturate(.48+.52*fibre),6.);
    float w=saturate(1.-abs(v));
    float dust=saturate(.38+.74*sampleInk.b+.18*fibre-.55*local);
    float focus=exp2(-11.*abs(local-.06));
    float3 ice=float3(.27,.72,1.6);
    float3 iris=Tint.rgb*.74+float3(.18,.04,.26);
    float3 pigment=lerp(ice,iris,fmod(lane,2.))*(.85+.25*dust);
    float3 hot=lerp(float3(3.4,6.,9.),float3(4.2,2.1,7.),fmod(lane,2.));
    float lace=pow(saturate(.48+.38*fibre+.35*sampleInk.r),4.);
    // Leave the contact geometry intact. Break up the broad shoulder
    // more than the thin travelling reflection, especially at crossings.
    float run=sin(18.*u+lane*4.1-6.*age+2.8*sampleInk.r);
    float streak=sin(41.*u+seed*13.-8.*age+4.2*sampleInk.b);
    float gaps=smoothstep(-.69,.81,.60*run+.40*streak+.16*fibre);
    float strand=lane<2. ? 1. : (lane<4. ? .74 : .47);
    float feather=w*w*(.21+.58*dust+.28*lace);
    float hotLine=lane>=4. ? w*w*w : ridge+.22*fine;
    float coverage=feather*(.16+.47*gaps)+hotLine*(.48+.18*focus);
    float3 rgb=pigment*(.18+.57*dust)+hot*hotLine*(.26+.68*focus);
    rgb+=pigment*(.23*lace+.26*below)*w;
    // The secondary thread outruns the body, but never starts a second impact.
    float tipThread=ridge*ridge*ridge;
    opacity+=Timing.b*high*tipThread*(.14+.19*seed)*smoothstep(.09,.28,age);
    rgb=lerp(rgb,ice+hot*.29,high*.53);
    float featherTip=smoothstep(.0,.15+.065*seed,min(u,1.-u));
    float veil=strand*(.68+.28*gaps)*saturate(coverage);
    return float4(rgb,opacity*life*veil*featherTip);
}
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
    float3 facet=lerp(float3(.082,.019,.24),Tint.rgb*1.43,step(4.,lane));
    facet+=float3(.26,.64,1.12)*hot*exp2(-4.2*t);
    float3 light=lerp(facet,float3(6.,3.6,8.),hot*(1.-t)*step(1.5,lane));
    return float4(light,opacity*cut*life*lerp(.65,1.,step(3.,lane)));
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
    float3 glint=float3(4.4,4.61,7.45)*(hot*(.69+light)+.35*fleck*filament);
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
    return float4(Tint.rgb*1.26+float3(2.4,3.55,6.45)*pulse,opacity*life*taper*core);
}
"""
from EclipseBrush import fan_for, fan_stations, BODY, BREADTH, fringe, stroke, style_for, ink_weight
import LunarBursts

def surface():
    from EclipseBrush import blade_material
    # Share the old atlas sampling for vapor and sparks without editing
    # M_ForwardArc used by the Greatsword.
    split='[branch] if (UV.x > 1.5)'
    assert art.ARC_DETAILS.count(split)==1
    # Keep vapor clear of the bright rim even when the renderer reorders
    # triangles in the same translucent draw.
    details=art.ARC_DETAILS.replace('fade * vapor','fade * vapor * smoothstep(.31,.66,UV.y)')
    shader=details.replace(split,FILAMENTS+split)+BODY
    return blade_material('M_Eclipse',folder,shader)


def primary_surface():
    from EclipseBrush import blade_material
    # Reuse the same textures, low-cost flight cards and time source.
    # Keep a quiet impression of the contact band behind the painted arcs.
    split='[branch] if (UV.x > 1.5)'
    assert art.ARC_DETAILS.count(split)==1
    shader=art.ARC_DETAILS.replace(split,HEIGHT+FLIGHT+basics.PAINT+
        'opacity*=.22*(1.-.94*high);\n'+split)+BODY
    return blade_material('M_EclipsePrimary',folder,shader.replace('Tint.rgb','float3(.62,.085,2.21)'))


def palette():
    mat=surface()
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
    primary=primary_surface()
    result.update(dict.fromkeys(basics.DONOR,primary))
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

def bake_cut(source,motif,sub,guides,material):
    name,_=stroke(source,motif,sub)
    weight=ink_weight(source,basics.DONOR.get(motif,motif),sub)
    fan=fan_for(source,sub)
    offsets=fan_stations(source,sub,motif)
    return art.geometry(name,fx['stroke_style'](source,sub),guides[source][sub],'',
                        fx['band_counts'].get(source,1),True,breadth=BREADTH[motif],
                        ornament=lambda *args:fringe(*args,motif,weight,fan=fan,offsets=offsets,
                                                        painting=basics.painting(source,motif)),
                        material_override=material,destination=folder)


def install_primary(branches=False):
    """Migrate only the selected visual meshes. Validate before saving."""
    guides=json.loads((HERE/'BladeArcGuides.json').read_text(encoding='utf8'))
    mat=primary_surface()
    style=load('/Game/DataAssetSets/CombatStyle/Spellblade/DA_CombatStyle_Spellblade_Longblade')
    cps=get(style,'combat_presentation_set')
    live={get(row,'profile').get_name():get(row,'profile') for row in get(cps,'attack_presentations')}
    if branches:
        for source,motif in basics.SHARED:
            mesh=bake_cut(source,motif,0,guides,mat)
            assert mesh.get_material(0)==mat and mesh.get_num_lods()==3
        changes={mv.name:style_for(mv.name,mv) for mv in MOVES if mv.name in basics.OVERRIDES}
        assert changes.keys()==basics.OVERRIDES.keys()
    else:
        changes={name:(name,style) for name,style in basics.PRIMARY.items()}
    for name,(source,motif) in changes.items():
        profile=live['DA_AP_SB_'+name]
        cues=[c.copy() for c in get(profile,'cues')]
        cue,=[c for c in cues if get(c,'world_burst_mesh') and get(c,'sampled_blade_length_cm')>0]
        old=get(cue,'world_burst_mesh')
        expected,seconds=stroke(source,motif,0)
        assert old.get_name() in (expected,stroke(source,basics.DONOR[motif],0)[0]),source
        assert abs(get(cue,'burst_seconds')-seconds)<.001,source
        mesh=bake_cut(source,motif,0,guides,mat)
        assert mesh.get_num_lods()==3 and mesh.get_num_sections(0)==1,expected
        before=cue.export_text()
        updated=before.replace(old.get_path_name(),mesh.get_path_name())
        cue.import_text(updated)
        assert cue.export_text()==updated,source
        fx['array'](profile,'cues',cues)
        assert u.Project_JAssetMigrationLibrary.validate_combat_asset(profile),source
    for obj in fx['dirty'].values():save(obj)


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
                weight=ink_weight(src,basics.DONOR.get(motif,motif),sub)
                if accents_only and not weight:
                    continue
                mesh_name,duration=stroke(src,motif,sub)
                if mesh_name not in made:
                    mesh=bake_cut(src,motif,sub,guides,mats['lead'] if basics.painting(src,motif) in basics.ARCS else mats[motif])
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
