"""Open cuts and pressure fronts. One UV-animated section, no spawned trail actors."""
import re
import unreal as u
import ForwardSlashAssets as art
from LunarStroke import CONTACT_SIZE, geometry, impact_geometry
from SpellbladeMobility import MOTION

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
float3 iris=lerp(float3(.21,.85,3.82),float3(1.33,.31,3.54),smoothstep(.17,.72,seed));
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
    float3 edgeLight=lerp(float3(1.32,4.68,7.51),white,seed);
    float claw=exp2(-32.*abs(y-.36+.085*density))*(.26+.74*tooth);
    col=edgeLight*(core*(.57+.93*flare)+claw*.46)+iris*halo*.64+violet*tail*.57;
    float torn=smoothstep(.15,.72,density+.22*sin(22.*s+lane*2.+6.*density)+.2);
    a=saturate(.55*halo+core+.83*tail+claw)*(.31+.69*breakage)*(.36+.64*torn)*smoothstep(-.01,.15,4.7*t+.23-s);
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
    // Only the small flying fragments. Preserve the main arc, pressure
    // front, and the opening of the contact. A cooler fleck trails the tip.
    float size=.55+.45*seed;
    float tip=1.-smoothstep(.008,.023+aaY+.22*l*size,f);
    float light=exp2(-27.*abs(s-center));
    float offset=s-center+.055+.092*head;
    float chip=exp2(-59.*abs(offset)-14.*abs(y-.26-.46*seed));
    float twinkle=exp2(-18.*abs(t-.11-.29*seed));
    float tail=chip*(.27+.55*twinkle)*smoothstep(.05,.31,t);
    col=lerp(iris,white,light*(.55+.36*twinkle))*(.54+.57*seed);
    col+=float3(.16,.51,1.14)*tail;
    a=saturate(tip*l+tail)*smoothstep(.0,.05,t)*(1.-smoothstep(.52,.99,head));
}
return float4(col,start*a*(1.-smoothstep(.34,.95,t))*gate);
"""

def material():
    from EclipseBrush import blade_material
    return blade_material('M_LunarFront',FOLDER,SHADER)


def _bake(name, surface, *, verify=False):
    from CombatEffectLOD import bake, screens
    mat = art.existing('M_LunarFront', FOLDER) if verify else material()
    mesh = art.save_mesh('SM_Lunar_'+name, *surface(0), mat, FOLDER, verify=verify)
    bake(mesh, [surface(i) for i in (1,2)], screens(mesh.get_bounds().sphere_radius), verify=verify)
    return mesh


def build(m, *, verify=False):
    return _bake(m.name, lambda lod: geometry(m, lod), verify=verify)


# Companion to the existing Niagara contact. Derived from an accent or
# the first pulse, never a second combat event or a sampled weapon arc.
BODY_LIFE = {'발차기': .30, '어깨': .34}


def impact(name, attack, cues, fx, *, verify=False):
    form = MOTION[name].shape
    if form in BODY_LIFE:
        life = BODY_LIFE[form]
    elif name == 'Twin2':
        form, life = 'whorl', .49
    else:
        return False
    get = art.get
    montage = get(attack, 'montage')
    follow = 'PresentationCue.Combat.FollowThrough'
    tag = fx['tag'](follow).export_text()
    accent = fx['tag'](fx['accent']).export_text()
    def key(c):
        return get(c, 'cue_tag').export_text()
    events = fx['events'](montage, u.Project_JAnimNotifyState_CombatPresentationCue)
    contact, = [c for c in cues if key(c)==accent]
    system = get(contact, 'niagara_system')
    assert system, name
    changed = False
    if form in BODY_LIFE:
        kind = system.get_name().removeprefix('NS_Free_Magic_')
        params = {str(k): v for k,v in get(contact, 'float_overrides').items()}
        desired = {'User.'+k: v for k,v in fx['CONTACT_SHAPING'][kind].items()}
        if not desired.items() <= params.items():
            assert not verify, (name, 'Stale body impact', params)
            # EditDefaultsOnly. Round-trip this field on the profile copy
            # without resetting the artist's tint, placement or lifetime.
            expected = {**params, **desired}
            values = ','.join(f'("{k}",{v})' for k,v in expected.items())
            payload = 'FloatOverrides=(' + values + ')'
            raw = contact.export_text()
            updated, count = re.subn(r'FloatOverrides=\(.*?\)(?=,\w+=|\)$)', payload, raw)
            if not count:
                assert 'FloatOverrides=' not in raw and raw.endswith(')'), name
                updated = raw[:-1] + ',' + payload + ')'
            contact.import_text(updated)
            assert {str(k):v for k,v in get(contact,'float_overrides').items()} == expected, name
            changed = True
    start, = [t for t,d,n in events if key(n)==accent]
    origin = get(contact, 'relative_transform').translation
    if form=='whorl':
        start = fx['twin_beats'][0]
        radius = get(attack, 'pulse_radius_cm')
        assert abs(origin.x-get(attack,'pulse_forward_offset_cm'))<.01, name
    else:
        radius = CONTACT_SIZE[form]
        if form == '발차기':
            # Project the leading foot onto the actor's forward/right axes.
            path = get(attack, 'melee_trajectory')
            toe = get(get(path,'keys')[0], 'mesh_position')
            origin = u.Vector(toe.y, -toe.x, 0.)
    previous = [c for c in cues if key(c)==tag]
    if previous:
        prior, = previous
        assert not get(prior,'sampled_blade_length_cm') and get(prior,'world_burst_mesh'), name
    if verify:
        cue, = previous
        t, = [t for t,d,n in events if key(n)==tag]
        mesh = get(cue,'world_burst_mesh')
        assert mesh == _bake(name, lambda lod: impact_geometry(form, radius, lod), verify=True), name
        assert abs(t-start)<.002 and abs(get(cue,'burst_seconds')-life)<.001, name
        assert get(cue,'use_remote_spawn_budget') and not get(cue,'looping'), name
        assert (get(cue,'relative_transform').translation-origin).length()<.02, name
        return False
    mesh = _bake(name, lambda lod: impact_geometry(form, radius, lod))
    fx['sweep_window'](montage, start, follow)
    transform = u.Transform(location=origin)
    cue = u.Project_JCombatVFXCueDefinition()
    cue.import_text(f'(CueTag={tag},WorldBurstMesh="{mesh.get_path_name()}",'
                    f'BurstSeconds={life},AttachmentTarget=World,RelativeTransform={transform.export_text()})')
    assert get(cue,'world_burst_mesh')==mesh, name
    if previous and previous[0].export_text()==cue.export_text():
        return changed
    cues[:] = [c for c in cues if key(c)!=tag]+[cue]
    return True
