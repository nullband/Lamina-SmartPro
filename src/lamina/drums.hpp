#pragma once
#include <cmath>
#include <algorithm>
#include <cstdint>
namespace lam {
constexpr int N_DRUM_MODEL=24,N_DRUM_STYLE=6;
static const char* kDrumModel[N_DRUM_MODEL]={"SUB KICK","PUNCH KICK","808 BASS","FM KICK","ANALOG SNARE","MODAL SNARE","FM SNARE","CLAP","BRUSH","CLOSED HAT","OPEN HAT","METAL HAT","RIDE","CRASH","LOW TOM","HIGH TOM","RIMSHOT","COWBELL","CLAVE","SHAKER","CONGA","WOOD BLOCK","FM PERC","GLITCH"};
static const char* kDrumStyle[N_DRUM_STYLE]={"AMBIENT","DOWNTEMPO","IDM","DNB","DRILL","BOOM BAP"};
struct DrumPatch {
    float fm=.3f,pitchDrop=.45f,pitchTime=.025f,glide=.08f;
    float sampleMix=0,sampleTune=0,sampleStart=0,sampleLength=1,sampleDecay=1;
    float probability=1,swing=0,humanMs=0,delayMs=0,rollFade=.85f;
    uint8_t pitched=0,choke=0,bits=16,reduce=1,rolls=1,rollDiv=1;
};
static int drumModel(float p){return std::max(0,std::min(N_DRUM_MODEL-1,int(p*N_DRUM_MODEL)));}
static float drumHz(int model,float tune){
    float lo=model<4?24.f:model<7?100.f:model==14?45.f:model==15?110.f:model==20?100.f:180.f;
    float hi=model<4?150.f:model<7?400.f:model==14?240.f:model==15?700.f:model==20?600.f:1800.f;
    return lo*std::pow(hi/lo,std::max(0.f,std::min(1.f,tune)));
}
static float drumDecay(float p){return .025f*std::pow(240.f,std::max(0.f,std::min(1.f,p)));}
static float drumTable[2049];
static void drumInit(){for(int i=0;i<=2048;i++)drumTable[i]=std::sin(6.283185307*i/2048.);}
static float drumSin(double phase){phase-=std::floor(phase);float x=float(phase)*2048;int i=int(x);return drumTable[i]+(drumTable[i+1]-drumTable[i])*(x-i);}
constexpr int N_DRUM_FACTORY=16;
static const int kDrumFactoryModel[N_DRUM_FACTORY]={0,1,2,3,4,5,6,7,8,9,10,11,12,14,16,22};
static const int kDrumModelStyle[N_DRUM_MODEL]={0,3,4,2,3,1,2,5,0,3,1,2,1,0,1,3,4,2,1,5,1,0,2,2};
static const char* kDrumFactoryName[N_DRUM_FACTORY]={"DEEP KICK","PUNCH KICK","SLIDING 808","FM THUMP","ANALOG SNAP","WOOD SNARE","FM CRACK","DRY CLAP","SOFT BRUSH","TIGHT HAT","OPEN HAT","RING HAT","DARK RIDE","LOW TOM","DRY RIM","FM KNOCK"};
struct DrumState {
    double ph[6]={};uint32_t rng=1;float amp=0,ampStart=0,env=1,noiseEnv=1,pitchEnv=1;
    float decayMul=1,noiseMul=1,pitchMul=1,attack=1,attackMul=1,hz=55,targetHz=55,glideMul=0;
    float outputLow=0,low=0,band=0,lastNoise=0,toneK=.3f,held=0,dc=0,last=0,chokeGain=1,quantSteps=32768,layerEnv=1,layerMul=1;int heldN=0;bool choked=false,legato=false;
    float configured[8]={-1,-1,-1,-1,-1,-1,-1,-1},noiseLP=0,noiseHP=0,metalLP=0,metalHP=0,noiseLPK=0,noiseHPK=0,snapEnv=1,snapMul=1;
    float tuneKey=-1,baseHzCache=55,pitchFactorCache=1,sampleTuneKey=999,sampleRatioCache=1;int tuneModel=-1,tuneMode=-1,sampleKey=-2;
    void configure(const float* p,const DrumPatch& d,float sr){int model=drumModel(p[0]);
        float keys[8]={p[2],p[6],d.pitchTime,d.glide,d.sampleDecay,float(d.bits),sr,float(model)};
        bool same=true;for(int i=0;i<8;i++)same&=keys[i]==configured[i];if(same)return;std::copy(keys,keys+8,configured);
        float duration=drumDecay(p[2]);decayMul=std::exp(-6.f/(sr*duration));
        float noiseRatio=model==4?1.1f:model==5?1.4f:model==6?.85f:.65f;
        noiseMul=std::exp(-6.f/(sr*duration*noiseRatio));pitchMul=std::exp(-6.f/(sr*std::max(.001f,d.pitchTime)));
        attackMul=std::exp(-1.f/(sr*(model>=9&&model<=11?.00018f:.0006f)));
        toneK=1-std::exp(-6.2831853f*(300.f+15000.f*p[6]*p[6])/sr);
        quantSteps=std::pow(2.f,std::max(4,int(d.bits))-1);layerMul=std::exp(-1.f/(sr*std::max(.01f,d.sampleDecay)));
        glideMul=d.glide<=.001f?0.f:std::exp(-1.f/(sr*d.glide*.2f));snapMul=std::exp(-1.f/(sr*.003f));
        noiseLPK=1-std::exp(-6.2831853f*(model>=9&&model<=11?14000.f:9000.f)/sr);
        noiseHPK=1-std::exp(-6.2831853f*(model>=9&&model<=11?3500.f:model==5?1000.f:1500.f)/sr);
    }
    float noise(){rng^=rng<<13;rng^=rng>>17;rng^=rng<<5;return (rng>>8)*(2.f/16777215.f)-1.f;}
    float process(const float* p,const DrumPatch& d,float sr){
        int model=drumModel(p[0]);hz=targetHz+(hz-targetHz)*glideMul;env*=decayMul;noiseEnv*=noiseMul;pitchEnv*=pitchMul;attack*=attackMul;
        snapEnv*=snapMul;layerEnv*=layerMul;amp=(1-attack)*env+ampStart*attack;float n=noise();low+=(n-low)*toneK;float bright=n-low;
        float f=std::min(sr*.15f,hz*(1+(legato||model>=9&&model<=11?0.f:d.pitchDrop)*pitchEnv*(model<4?12.f:2.f)));
        static const float ratios[6]={1.f,1.342f,1.893f,2.713f,3.447f,4.119f};
        static const float snareRatios[6]={1,1.833333f,2.135f,2.653f,3.156f,4.06f};
        static const float hatRatios[6]={1,1.4471f,1.617f,2.095f,2.773f,3.529f};
        int count=model==0||model==2?1:model==3||model==6||model>=22?2:model==1||model==4||model==14||model==15||model==20?3:model==16||model==18?4:model==7||model==8||model==19?0:6;
        for(int i=0;i<count;i++){float ratio=model>=4&&model<=6?snareRatios[i]:model>=9&&model<=11?hatRatios[i]:ratios[i];ph[i]+=f*ratio/sr;ph[i]-=std::floor(ph[i]);}

        float body=p[3],snap=p[4],noiseAmt=p[5],x=0;
        float fundamental=count?drumSin(ph[0]):0,fm=0;if(model==3||model==6||model>=22)fm=drumSin(ph[0]+drumSin(ph[1])*d.fm*(1+4*env));
        if(model<4){x=(model==3?fm:fundamental)*(.45f+.55f*body)*amp;float click=bright*(noiseEnv*noiseEnv*noiseEnv)*snap*.35f;if(model==1)click+=drumSin(ph[2])*pitchEnv*snap*.3f;if(model==2)x+=drumSin(ph[0]*2)*amp*body*.12f;x+=click;}
        else if(model<7){
            noiseLP+=(n-noiseLP)*noiseLPK;noiseHP+=(noiseLP-noiseHP)*noiseHPK;float wire=noiseLP-noiseHP;
            float shell=model==4?fundamental*.65f+drumSin(ph[1])*.35f:model==5?fundamental*.55f+drumSin(ph[2])*.25f*env+drumSin(ph[3])*.13f*env*env+drumSin(ph[5])*.07f*env*env:fm;
            if(model==5)wire*=.8f+.2f*drumSin(ph[1]);
            x=shell*body*amp*.85f+wire*noiseEnv*(.1f+.9f*noiseAmt)+wire*snapEnv*snap*.35f;
        }
        else if(model==7){float gate=0;float t=std::max(0.f,-std::log(std::max(pitchEnv,1e-12f))*d.pitchTime/6.f);for(int j=0;j<3;j++){float dt=t-j*(.008f+snap*.012f);if(dt>=0)gate+=std::exp(-dt/(.005f+j*.008f));}x=bright*(gate*.3f+noiseEnv*body*.4f)*(.3f+noiseAmt);}
        else if(model==8){x=low*amp*(.3f+noiseAmt)+bright*noiseEnv*snap*.2f;}
        else if(model<=13){
            if(model<=11){
                float metal=0;if(model==11)metal=drumSin(ph[0])*drumSin(ph[2])*.65f+drumSin(ph[1])*drumSin(ph[4])*.35f;
                else for(int i=0;i<6;i++)metal+=(ph[i]<.5?1.f:-1.f)/6;
                metalLP+=(metal-metalLP)*noiseLPK;metalHP+=(metalLP-metalHP)*noiseHPK;
                noiseLP+=(n-noiseLP)*noiseLPK;noiseHP+=(noiseLP-noiseHP)*noiseHPK;float air=noiseLP-noiseHP;
                x=((metalLP-metalHP)*(.35f+.65f*body)+air*noiseAmt*.25f)*amp+air*snapEnv*snap*.04f;
            }else{float metal=0;for(int i=0;i<6;i++)metal+=(ph[i]<.5?1.f:-1.f)/6;band+=(metal-band)*.15f;float ring=(metal-band)*(.3f+body)+bright*(.1f+noiseAmt*.6f);ring+=(drumSin(ph[1])+drumSin(ph[3]))*.15f*body;x=ring*amp;}
        }
        else if(model==14||model==15||model==20){x=(fundamental+.3f*drumSin(ph[1])+.12f*drumSin(ph[2]))*amp*(.5f+body*.5f)+bright*noiseEnv*noiseAmt*.1f;}
        else if(model==16){x=(drumSin(ph[1])+drumSin(ph[3])*.5f)*amp*.65f+bright*noiseEnv*snap*.4f;}
        else if(model==17){float a=ph[0]<.5?1.f:-1.f,b=ph[2]<.5?1.f:-1.f;x=(a+b)*amp*(.2f+.2f*body)+bright*noiseEnv*snap*.05f;}
        else if(model==18||model==21){x=(model==18?fundamental+drumSin(ph[3])*.12f:fundamental*.55f+drumSin(ph[2])*.45f+drumSin(ph[5])*.18f)*amp*(.5f+body*.3f);}
        else if(model==19){x=(bright*(.3f+noiseAmt)+low*body*.2f)*amp;}
        else if(model==22){x=fm*amp*(.4f+body*.4f)+bright*noiseEnv*noiseAmt*.15f;}
        else{x=(fm*.5f+bright*noiseAmt*.4f)*(pitchEnv>.15f?1.f:noiseEnv)*amp;}
        outputLow+=(x-outputLow)*toneK;x=outputLow;
        x=std::tanh(x*(1+8*p[7]))/(1+2*p[7]);
        if(++heldN>=std::max(1,int(d.reduce))){heldN=0;held=std::round(x*quantSteps)/quantSteps;}x=held;
        float y=x-last+.995f*dc;last=x;dc=y;return y;
    }
};
struct DrumPreset {float p[8];DrumPatch drum;};
static DrumPreset drumPreset(int style,int model){
    DrumPreset v{{(model+.5f)/N_DRUM_MODEL,.45f,.36f,.75f,.45f,.5f,.7f,.08f},{}};
    if(model<4){v.p[5]=.1f;v.p[2]=model==2?.87f:.52f;v.p[1]=.4f;}
    if(model==7)v.p[2]=.35f;if(model==8)v.p[2]=.6f;
    if(model==9||model==11||model==19)v.p[2]=.16f;
    if(model==10)v.p[2]=.48f;if(model==12){v.p[2]=.68f;v.p[3]=.9f;v.p[5]=.25f;}if(model==13){v.p[2]=.85f;v.p[3]=.5f;v.p[5]=.85f;}
    if(model>=16&&model<=21)v.p[2]=.24f;
    if(model>=9&&model<=11)v.drum.choke=1;
    if(style==0){v.p[4]=.15f;v.p[6]=.45f;v.p[2]=std::min(1.f,v.p[2]+.15f);v.drum.fm=.15f;}
    if(style==1){v.p[6]=.58f;v.p[7]=.18f;v.drum.swing=.12f;v.drum.humanMs=4;}
    if(style==2){v.p[7]=.2f;v.drum.fm=.8f;v.drum.bits=12;v.drum.reduce=2;}
    if(style==3){v.p[2]*=.72f;v.p[4]=.85f;v.p[6]=.85f;v.p[7]=.18f;}
    if(style==4){v.p[1]=.35f;v.p[4]=.7f;v.p[6]=.9f;if(model==2){v.drum.pitched=1;v.drum.choke=2;v.drum.glide=.12f;v.p[1]=.5f;v.p[2]=.9f;}}
    if(style==5){v.p[6]=.52f;v.p[7]=.3f;v.drum.bits=12;v.drum.reduce=2;v.drum.swing=.22f;v.drum.humanMs=6;}
    if(model>=4&&model<=6){
        static const float tune[6]={.25f,.45f,.8f,.6f,.7f,.35f},decay[6]={.45f,.5f,.28f,.4f,.27f,.43f},body[6]={.45f,.8f,.35f,.85f,.35f,.9f},snap[6]={.12f,.38f,.85f,.95f,.9f,.55f},noise[6]={.35f,.45f,.9f,.75f,.9f,.65f};
        v.p[1]=tune[style];v.p[2]=decay[style];v.p[3]=body[style];v.p[4]=snap[style];v.p[5]=noise[style];v.drum.pitchDrop=model==6?.12f:.035f;v.drum.pitchTime=.009f;
        if(model==5){v.p[1]=.42f;v.p[2]=.43f;v.p[3]=.85f;v.p[5]=.8f;}if(model==6)v.drum.fm=.75f;
    }
    if(model>=9&&model<=11){
        static const float tune[6]={.56f,.674f,.824f,.7f,.786f,.59f},decay[6]={.20f,.16f,.10f,.12f,.08f,.17f};
        v.p[1]=tune[style];v.p[2]=model==10?.48f:decay[style];v.p[3]=model==11?.95f:.7f;v.p[5]=model==11?.1f:.25f;v.drum.pitchDrop=0;
    }
    return v;
}
static DrumPreset drumFactoryModel(int model){auto v=drumPreset(kDrumModelStyle[model],model);v.drum.swing=v.drum.humanMs=v.drum.delayMs=0;v.drum.probability=1;v.drum.rolls=1;return v;}
}
