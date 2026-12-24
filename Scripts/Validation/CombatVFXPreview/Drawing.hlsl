// Linear HDR pigment is square-root packed into vertex RGB. UV tiles encode seed and mode.
float2 q = frac(UV);
float mode = floor(UV.y), seed = floor(UV.x) / 31.;
float2 p = q*2.-1.;
float2 uvGrain = q * float2(1.78,.92) + seed * float2(3.14,.86);
float g = Texture2DSample(Grain,GrainSampler,frac(uvGrain)).r;
float h = Texture2DSample(Grain,GrainSampler,frac(uvGrain*3.43+.19*g)).r;
float brush = Texture2DSample(Brush,BrushSampler,float2(q.x,.11+.69*q.y+.17*h)).r;
float smoke = Texture2DSample(Vapor,VaporSampler,frac(uvGrain*.71+.14*g)).r;
float glow = Texture2DSample(BloomMask,BloomMaskSampler,q).r;
float3 col = 16.*VC.rgb*VC.rgb;
float op = VC.a;
float r = saturate(1.-dot(p,p));
float pulse = pow(saturate(1.-abs(p.y)),2.);
if(mode==1.) {
    float ridge = pow(.5+.5*sin(23.*p.y+7.*g+3.*h+12.*q.x),3.);
    float fib = saturate(.33*g+.27*h+.23*brush+.32*ridge);
    col *= .54+fib+.63*ridge+.65*pulse;
    op *= smoothstep(0.,.78,1.-abs(p.y))*(.37+.63*fib);
} else if(mode==2.) {
    col *= .81+1.42*pulse+.33*h;
    op *= smoothstep(0.,.18,1.-abs(p.x))*pow(1.-abs(p.y),1.21)*(.78+.22*g);
} else if(mode==3.) {
    op *= r*r*(.72+.28*glow);
} else if(mode==4.) {
    float density = .46*smoke+.33*g+.21*h;
    op *= smoothstep(.28,.92,r*.61+.75*density)*r;
    col *= .54+density;
}
return float4(col/max(.00001,Exposure),op);
