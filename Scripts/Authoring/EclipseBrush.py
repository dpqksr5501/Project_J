"""Common moving blade. UV and the rim palette are supplied by each mesh family."""
# The sampled weapon follows the donor clip. The silhouette, ink palette
# and tail belong to the resulting skill, even on a later full rebuild.
def stroke(source, motif, second):
    return (f'SM_Eclipse_{source}_{int(second)}_{motif}',
            {'edge':.39, 'cross':.44, 'orbit':.56, 'rift':.51}[motif])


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
