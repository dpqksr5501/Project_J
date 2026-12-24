float x=UV.x, y=frac(UV.y), lane=floor(UV.y), age=VC.g, seed=VC.r;
float2 p=float2(x*1.64+seed*4.9-age*.17,y*.95+seed*.35);
float a=Texture2DSample(Grain,GrainSampler,frac(p)).r;
float b=Texture2DSample(Grain,GrainSampler,frac(p*2.8+float2(.21*a,-age*.27))).r;
float brush=Texture2DSample(Brush,BrushSampler,frac(float2(.035+.93*x, .13+.68*y+.12*b))).r;
float stratum=.5+.5*cos(6.283*(y-.16+.105*a+.047*sin(x*11.+seed*2.)));
float ridges=.5+.5*sin(y*47.+a*8.+b*4.+x*17.);
float grain=.52*a+.32*b+.16*brush;
float vein=pow(stratum,6.5)*(.4+.6*ridges);
float light=exp2(-5.*abs(x-(.20+1.7*age)));
float gap=.50+.50*sin(16.*x+3.2*a+.87*sin(x*12.+seed*5.));
float fade=smoothstep(.13+age*.61,.49+age*.58,grain+.17*brush+.23*gap);
float3 dark=float3(.033,.017,.037);
float3 copper=float3(1.47,.225,.046);
float3 col=lerp(dark,float3(.19,.042,.046),grain)+copper*vein*(.35+light)+float3(4.1,2.50,1.35)*pow(vein,2.5)*light;
float op=fade*(.65+.27*vein)*smoothstep(.10+age*.30,.42+age*.34,gap+.31*grain);
if(lane==1.) {col=lerp(float3(.014,.013,.023),float3(.48,.065,.032),grain*brush)+float3(1.6,.42,.17)*pow(ridges,9.)*light;op*=.94;}
if(lane==2.){col=lerp(float3(.17,.049,.046),float3(2.1,1.12,.65),smoothstep(.34,.74,grain));op=fade*.84;}
if(lane==4.){op=1.;col=lerp(float3(.30,.081,.044),float3(5.8,3.2,1.1),pow(saturate(1.-age),1.8));}

if(lane<2.){
float banks=.52*a+.32*b+.16*ridges+.19*sin(x*23.+a*7.+seed*12.);
float edgeBreak=smoothstep(.13+.42*age,.43+.40*age,banks+.26*vein);
op*=edgeBreak;
col+=float3(.16,.13,.25)*stratum*(1.-light)*grain;
col+=float3(2.5,1.15,.54)*pow(vein,1.8)*exp2(-9.*abs(x-.64-age*.3));
}
if(lane==5. || lane==6.){
float2 st=float2(x,y)*2.-1.;
float2 z=st*float2(2.2,2.7)+seed*float2(43.,61.)+age*float2(-.42,.37);
float fog=0.,amp=.57;
[unroll]for(int i=0;i<3;i++){float2 q=floor(z),r=frac(z);r=r*r*(3.-2.*r);float4 h=frac(sin(dot(q,float2(127.1,311.7))+float4(0.,127.1,311.7,438.8))*43758.55);fog+=amp*lerp(lerp(h.x,h.y,r.x),lerp(h.z,h.w,r.x),r.y);z=float2(1.7*z.x-1.24*z.y,1.24*z.x+1.7*z.y);amp*=.49;}
float rad=dot(st,st),fall=pow(saturate(1.-rad),1.75);
if(lane==5.){float veins=smoothstep(.49,.76,fog+.10*a);op=fall*(.32+.63*veins);col=lerp(float3(.045,.028,.047),float3(.60,.19,.098),veins*(1.-age));col+=float3(1.7,.74,.28)*smoothstep(.69,.85,fog)*fall;}
else{float core=exp2(-12.*rad);op=fall*(.40+.6*core)*(.54+.46*fog);col=float3(1.65,.40,.09)*fall+float3(10.,6.1,2.9)*core*pow(1.-age,1.35);}
}
if(lane==7.){float body=saturate(1.-abs(2.*y-1.));op=pow(body,.5)*(.42+.58*smoothstep(.17,.67,grain));col=lerp(float3(.36,.041,.018),float3(3.35,1.31,.30),saturate(x*.66+(1.-age)*.62))+float3(2.4,2.1,.9)*pow(x,6.);}
if(lane==8.){op=.90;col=lerp(float3(.14,.032,.015),float3(3.75,1.54,.42),saturate((1.-age)*(.24+.80*stratum)+.39*seed));}


if(lane==9.){float rib=smoothstep(.07,.75,1.-abs(2.*y-1.));float breakup=smoothstep(.10+.45*age,.50+.41*age,grain+.19*ridges+.12*brush);
 float spine=exp2(-12.*abs(y-.5-.10*(b-.5)));float hot=smoothstep(.59,.94,seed);op=breakup*(.35+.65*rib);col=lerp(float3(.17,.033,.047),float3(1.88,.47,.18),.57*grain+.25*x)+float3(4.3,2.75,1.70)*spine*(.26+.74*hot)*(1.-age);}
if(lane==11.){
 float edge=1.-abs(2.*y-1.);
 float tear=smoothstep(.22+.32*age,.72+.17*age,grain+.21*sin(9.*x+4.*a+seed));
 float strand=pow(saturate(edge+.11*(a-.5)),2.)*(.28+.72*stratum);
 op=tear*strand*(.85-.35*age);
 col=lerp(float3(.19,.041,.067),float3(2.85,1.24,.61),saturate(.59*brush+.48*stratum));
}

float vapor=Texture2DSample(Vapor,VaporSampler,frac(float2(x*.86+seed*.83-age*.24,y*.73+age*.12+seed))).r;
if(lane<=1.){
    float burn=pow(saturate(1.-abs(y-.57+.051*a)*3.5),3.);
    float braid=pow(saturate(.5+.5*sin(y*31.-3.2*sin(x*10.)+5.*a+2.3*b)),5.);
    float split=smoothstep(.10+age*.43,.56+age*.51,vapor*.42+grain*.52+.35*gap);
    float warm=saturate(light*.7+.31*braid);
    col=lerp(col*float3(1.11,.80,.77),float3(.074,.008,.021),.27*(1.-warm));
    col+=float3(3.6,1.47,.45)*(burn+.12*braid)*warm*split;
    op*=.5+.59*split;
}
if(lane==12.){
    float q=y+.105*(a-.45)+.078*(vapor-.40)+.046*sin(x*13.+seed*6.);
    float rim=pow(saturate(1.-abs(q-.67)*5.2),2.1);
    float strand=pow(saturate(.5+.5*cos(q*46.+4.7*b+9.*x)),4.);
    float gaps=smoothstep(.12+age*.49,.50+age*.47,.48*grain+.37*vapor+.36*gap);
    float hot=rim*(.32+.68*ridges)+.16*strand;
    float3 bed=lerp(float3(.016,.006,.019),float3(.49,.046,.021),saturate(1.5*grain*grain));
    col=bed+float3(4.96,1.86,.69)*hot*(1.-age)+float3(2.2,1.55,.96)*rim*light;
    op=pow(saturate(4.*y*(1.-y)),.64)*gaps*(.76+.20*rim);
}
if(lane==14.){
    float2 q=(float2(x,y)-.5)*2.;
    float rr=dot(q,q);
    float mask=Texture2DSample(BloomMask,BloomMaskSampler,float2(x,y)).r;
    float fall=pow(saturate(1.-rr),2.4);
    col=float3(2.4,.54,.11)*fall+float3(9.7,6.4,3.92)*(mask*.70+exp2(-28.*rr));
    op=fall*(.27+.70*mask+.48*exp2(-18.*rr));
}
if(lane==16.){
    float rim=saturate(1.-abs(y*2.-1.));
    float cut=pow(rim,1.7)*smoothstep(.20,.49,grain+.21*brush);
    float hot=pow(rim,5.)*pow(1.-age,1.7);
    op=cut*(.80+.20*brush);
    col=lerp(float3(.95,.17,.038),float3(4.1,2.45,1.77),grain)+hot*float3(5.2,3.8,2.6);
}

if(lane<=1. || lane==12.){
    float fire=smoothstep(.46,.85,grain*.7+vapor*.4+.17*stratum);
    col+=float3(1.82,.45,.073)*fire*(.2+.8*ridges)*(1.-age);
}
if(lane==17.){
    float curl=.065*sin(14.*x+seed*8.-age*2.2)+.13*(vapor-.5)+.087*(b-.5);
    float h=y+curl;
    float rim=pow(saturate(1.-abs(h-.64)*3.7),2.);
    float bank=pow(saturate(4.*y*(1.-y)),1.45)*exp2(-8.*(h-.5)*(h-.5));
    float v=saturate(.44*a+.23*b+.5*vapor+.14*brush);
    float filament=pow(.5+.5*cos(32.*h+6.*a-3.*age),3.);
    float erosion=smoothstep(.10+.40*age,.65+.27*age,v+.12*filament);
    float hot=(.25+rim+.43*filament)*pow(1.-age,1.45);
    col=lerp(float3(.025,.009,.024),float3(.31,.065,.047),v*v);
    col+=float3(2.13,.51,.095)*hot*(.32+.68*v);
    op=bank*erosion*(.71+.29*filament);
}

if(lane>=18. && lane<21.){
 float u=x-.25*age;
 float2 z=float2(u*1.6+.37*seed,y*.63+seed*.82+.08*age);
 float v=Texture2DSample(Vapor,VaporSampler,frac(z)).r;
 float h=y+.104*(a-.42)+.061*(v-.43)+.035*sin(14.*u+seed*11.);
 float edge=pow(saturate(4.*y*(1.-y)),.85);
 float fog=saturate(a*.35+b*.24+v*.52+.12*brush);
 float wisps=pow(.5+.5*cos(h*42.+a*7.+v*4.+x*9.),4.);
 float pulse=exp2(-12.*abs(h-.64+.09*sin(6.*u+seed*8.)));
 float cut=smoothstep(.09+age*.41,.54+age*.39,fog+.23*wisps+.17*gap);
 float heat=pow(1.-age,1.4);
 col=lerp(float3(.013,.004,.016),float3(.39,.037,.023),fog*fog);
 op=edge*cut;
 if(lane==18.){
  col+=heat*(float3(4.9,1.12,.27)*(pulse+.32*wisps)+float3(9.3,6.,3.8)*pow(pulse,3.));
  op*=.83+.17*wisps;
 }
 if(lane==19.){
  op*=edge*(.47+.52*fog);
  col*=.68;
  col+=float3(1.12,.19,.058)*heat*(.16+wisps*.36)*fog;
 }
 if(lane==20.){
  col=float3(.57,.06,.024)+float3(7.6,3.54,1.44)*heat*(.36+.75*wisps)+float3(6.8,5.,3.7)*pulse*heat;
  op=edge*smoothstep(.10+.38*age,.46+.4*age,fog+.3*gap);
 }
}

if(lane==21.){
 float2 q=float2(x,y)*2.-1.;
 float r2=dot(q,q);
 float n=Texture2DSample(Vapor,VaporSampler,frac(float2(x*.51+seed*2.7-age*.112,y*.49+seed*.72-age*.106))).r;
 float mist=saturate(.45*n+.34*a+.28*b+.11*vapor);
 float halo=pow(saturate(1.-r2),1.8);
 op=halo*(.075+.925*smoothstep(.12+.25*age,.76+.24*age,mist+.19*halo));
 col=lerp(float3(.049,.027,.018),float3(.39,.262,.146),mist);
 col+=float3(.48,.13,.016)*pow(1.-age,2.)*mist;
}
if(lane==22.){
 float2 q=float2(x,y)*2.-1.;
 float rib=saturate(1.-abs(q.y));
 float tipHot=exp2(-6.*(q.x-.48)*(q.x-.48));
 op=pow(rib,1.18)*(.37+.63*tipHot)*smoothstep(0.,.25,x);
 col=lerp(float3(.42,.034,.008),float3(5.4,1.89,.36),saturate(x+.37-age));
 col+=float3(9.,6.,2.95)*tipHot*pow(rib,3.)*(1.-age);
}
if(lane==23.){
 op=.98;
 col=lerp(float3(.015,.009,.006),float3(.32,.19,.061),seed*seed)*(.46+grain);
 col+=float3(.64,.25,.037)*pow(1.-age,4.)*pow(x,4.);
}
if(lane==24.){
 float2 q=float2(x,y)*2.-1.;
 float r=dot(q,q);
 op=pow(saturate(1.-r),2.);
 col=float3(1.14,.21,.027)+float3(13.,8.,3.)*exp2(-10.*r);
}
return float4(col/max(.00001,Exposure),op*VC.a);
