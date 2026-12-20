"""Rebuild the single client-side ground response material and terrain variants in an isolated editor."""
import sys
from pathlib import Path
import unreal as u

sys.path.insert(0, str(Path(__file__).parent))
import GroundLineMaterials as ground
import ForwardSlashAssets as art

ROOT = "/Game/Effects/ProjectJ/Combat/Shared/Surface"
NAME = "M_CombatSurface"
# UV.x runs down the projected +Z axis. Shape parameters are release time,
# projection mode (sweep, travelling impact, radial impact), and strength.
CODE = """
float age = max(Clock-Shape.x,-1.);
float2 p = UV*2.-1.;
float r = length(p);
float q = saturate(r);
float a = atan2(p.y,p.x+.00001);
// One tiling dirt mask for the entire decal. Independent of camera position
// and time: the mark must stay planted as the pressure front moves past it.
float2 st=float2(p.x*.72-p.y*.31,p.y*.76+p.x*.29);
float textureGrain=Texture2DSample(Grain,GrainSampler,st+.49).r;
float noise=clamp((textureGrain-.47)*1.62,-.73,.73);
// Use continuous, oblique detail. A quantized hash here made the release
// look like a checkerboard when a wide burst was viewed from above.
float2 gritUV=float2(st.x*3.17+2.26*st.y,st.y*3.17-2.26*st.x);
float fleck=Texture2DSample(Grain,GrainSampler,gritUV+.17*textureGrain+.31).r;
float grit=saturate(textureGrain*.57+fleck*.74-.15);
float edgeWarp=.27*noise+.13*(fleck-.5);
float edge = 1.-smoothstep(.70,1.,q+.045*noise);
float glow=0., cover=0., dust=0.;
if (Shape.y > 2.5) {
    float t=saturate(age/max(.05,Timing.x));
    float y=abs(p.y+.03*noise);
    float shell=abs(y-(.10+.32*t+.14*abs(p.x)));
    float rim=exp2(-27.*shell);
    float track=1.-smoothstep(.14,.78,y+.09*noise);
    float peel=saturate(grit*1.67-.38+.4*noise);
    cover=track*(.37+.42*peel);
    dust=track*peel+rim*.45;
    glow=(.21*track+.76*rim*peel)*(1.-t)*(1.-t);
} else if (Shape.y < .5) {
    float life = saturate(age/max(.05,Timing.x));
    float curve = p.y+.38*(p.x*p.x-.42);
    float d = abs(curve+.057*noise);
    float envelope = saturate(1.-p.x*p.x);
    float feather = 1.-smoothstep(.035,.8,d);
    float head = exp2(-4.*abs(p.x-3.2*life+.85));
    float lineGlow = exp2(-13.*d);
    float nearFloor = smoothstep(.23,.83,Shape.z);
    float broken = smoothstep(-.34,.56,noise+.33);
    float flecks = saturate((grit-.86)*8.)*broken;
    glow = (feather*feather*(.72+.4*head)+lineGlow*(.55+head)*broken)*envelope;
    dust = flecks*feather*envelope*nearFloor*(.72+head);
    cover = (feather*(.13+.32*broken)+lineGlow*.29)*envelope*nearFloor;
    // Two low ridges roll away from the blade along the surface.
    float wake=abs(d-(.055+.75*sqrt(life))+.05*noise);
    float roll=exp2(-12.*wake)*envelope*nearFloor*(1.-life);
    cover+=roll*(.51+.48*grit);
    dust+=roll*(.28+grit);
    glow+=roll*broken*exp2(-32.*wake)*.87;
} else {
    float isStrip = step(.5,Shape.y)*step(Shape.y,1.5);
    float travel = lerp(r,UV.x,isStrip);
    age -= travel*Timing.y;
    float front = smoothstep(-.025,.05,age);
    float wide = lerp(q,abs(p.y),isStrip);
    float body = 1.-smoothstep(.15,.96,wide+.09*noise);
    float wave = 1.-smoothstep(.01,.13,abs(age-.055));
    // Irregular fracture spokes, tapering into the floor. No solid AoE boundary.
    float spoke = lerp(a*1.27323954,p.x*3.7,isStrip);
    float sector = floor(spoke);
    float shard = frac(sin(sector*23.2+7.1)*42.7);
    float kink = abs(frac(wide*(2.+shard)+shard)-.5);
    float split = abs(frac(spoke+.18*kink+.044*noise)-(.26+.48*shard));
    float vein = (1.-smoothstep(.002,.021,split*(.38+wide)))*
                 (1.-smoothstep(.28+.24*shard,.44+.35*shard,wide));
    float fragments = saturate((grit-.916)*12.)*body;
    float grain = saturate((grit-.72)*4.);
    float contact = body*(.44+.19*noise+.17*grain)+vein*.62+fragments*.38;
    cover = front*contact;
    glow = front*(wave*(.03+.26*body)+(.20*vein+.062*body)*exp2(-age*4.));
    dust = front*grain*(.12+wave*.55)*body;
    // The ground holds a low broken wake. Gaps and radii follow the
    // surface grain instead of repeating an unbroken luminous ring.
    float radius=.09+.76*saturate((age+travel*Timing.y)*2.65);
    float ring=abs(wide-radius+edgeWarp);
    float crackle=smoothstep(.19,.74,grit);
    float wind=lerp(.28+.51*abs(p.x)+.21*abs(p.y),1.,isStrip);
    float pressure=exp2(-9.*ring)*front*crackle*wind;
    cover+=pressure*.79;
    dust+=pressure*(.41+grit);
    glow+=pressure*exp2(-19.*ring)*.44+vein*wave*crackle*.19*front;
}
float fade = 1.-smoothstep(.12*Timing.x,Timing.x,age);
float strength = saturate(Shape.z)*edge*fade;
return float4(saturate(cover)*strength,glow*strength,dust*strength,
              saturate(cover+glow+dust)*strength);
"""

def build(name=NAME, code=CODE, grain=None):
    e=art.editor
    put=art.put
    path=ROOT+"/"+name
    m=art.assets.load_asset(path) if art.assets.does_asset_exist(path) else art.tools.create_asset(name,ROOT,u.Material,u.MaterialFactoryNew())
    assert m
    m.modify()
    e.delete_all_material_expressions(m)
    put(m,'material_domain',u.MaterialDomain.MD_DEFERRED_DECAL)
    put(m,'blend_mode',u.BlendMode.BLEND_TRANSLUCENT)
    def node(cls,x,y):
        return e.create_material_expression(m,cls,x,y)
    def link(src,dst,pin):
        assert e.connect_material_expressions(src,"",dst,pin),pin
    def param(key,y,rgb):
        v=node(u.MaterialExpressionVectorParameter,-1100,y)
        put(v,'parameter_name',key)
        put(v,'default_value',u.LinearColor(*rgb,1.))
        return v
    shader=node(u.MaterialExpressionCustom,-770,0)
    put(shader,'output_type',u.CustomMaterialOutputType.CMOT_FLOAT4)
    put(shader,'code',code)
    pins={'UV':node(u.MaterialExpressionTextureCoordinate,-1100,-300),
          'Clock':node(u.MaterialExpressionTime,-1100,-130),
          'Shape':param('Shape',60,(0.,2.,1.)), 'Timing':param('Timing',240,(1.,.32,0.))}
    if name==NAME and grain is None:
        grain=u.load_asset('/Game/Effects/ProjectJ/Combat/Shared/Textures/T_SpellbladeDodgeWakeBreakup')
        assert grain
    if grain:
        texture=node(u.MaterialExpressionTextureObject,-1100,570)
        put(texture,'texture',grain)
        put(texture,'sampler_type',u.MaterialSamplerType.SAMPLERTYPE_MASKS)
        pins['Grain']=texture
    args=[]
    for k in pins:
        i=u.CustomInput()
        put(i,'input_name',k)
        args.append(i)
    put(shader,'inputs',args)
    for key,v in pins.items():link(v,shader,key)
    def mask(ch,y):
        v=node(u.MaterialExpressionComponentMask,-480,y)
        for k in 'rgba':put(v,k,k==ch)
        link(shader,v,'')
        return v
    def mul(a,b,y):
        o=node(u.MaterialExpressionMultiply,-220,y)
        link(a,o,'A')
        link(b,o,'B')
        return o
    pigment=param("Pigment",470,(.21,.15,.1))
    amount=node(u.MaterialExpressionAdd,-410,440)
    link(mask('b',335),amount,'A')
    put(amount,'const_b',.10)
    emit=mul(mask('g',-160),param("Radiance",-510,(.51,.07,1.)), -200)
    inv=node(u.MaterialExpressionEyeAdaptationInverse,0,-190)
    link(emit,inv,e.get_material_expression_input_names(inv)[0])
    for expr,p in [(mul(amount,pigment,340),u.MaterialProperty.MP_BASE_COLOR),
                   (inv,u.MaterialProperty.MP_EMISSIVE_COLOR),(mask('a',50),u.MaterialProperty.MP_OPACITY)]:
        assert e.connect_material_property(expr,"",p)
    errors=list(e.recompile_material(m))
    assert not errors,errors
    art.save(m)

if __name__=="__main__":
    build()
    ground.detail.detail_material()
    ground.install()
