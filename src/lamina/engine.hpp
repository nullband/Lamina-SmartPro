// Lamina (handheld) engine: floors of paths, pulses that travel them, notes/operators on tiles, and an instrument bank with several sound engines.
// No SDL in here, so it can be tested offline and rendered to a file.
#pragma once
#include <dirent.h>
#include <sys/stat.h>
#include <unordered_map>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <functional>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#if defined(__SSE__)
#include <xmmintrin.h>
#endif

#include "drums.hpp"
#include <cstddef>

namespace lam {

constexpr int GW = 16, GH = 10;      // a floor is a small plan: 16 x 10 tiles, shown big (a floor in a building, not a mini world)
constexpr int DEG_OFF = 30;          // a building's chosen note is stored as step + 30, so steps below the key's root (down to -29) can be chosen; 0 = not chosen
constexpr int PITCH_BASE = 5;        // the bottom row of a floor sits this many scale steps above the key's root
constexpr int MAX_FLOORS = 8;
constexpr int N_TMPL = 16;           // the sound library: templates a new building is copied from
constexpr int N_BANK = 144;          // templates, then 128 building instances: every building on a floor has its own copy of its sound, so its chord, filter and the rest can differ

enum EngType { E_MACRO, E_FM, E_HYPER, E_SAMPLER, E_DRONE, E_DRUM, N_ENGINE };
static const char* kEngName[N_ENGINE] = {"MACRO", "FM4", "HYPER", "SAMPLER", "DRONE", "DRUM"};
// what the eight engine parameters mean in each engine (shown on the instrument page)
static const char* kEngParam[N_ENGINE][8] = {
    {"MODEL", "TIMBRE", "COLOUR", "DETUNE", "SUB", "DRIVE", "NOISE", "OCTAVE"},
    {"ALGO", "RATIO 2", "RATIO 3", "RATIO 4", "INDEX 2", "INDEX 3", "INDEX 4", "FEEDBACK"},
    {"CHORD", "DETUNE", "SPREAD", "VOICES", "SHAPE", "PWM", "SUB", "NOISE"},
    {"SAMPLE", "START", "LENGTH", "TUNE", "LOOP", "SLICES", "REVERSE", "DRIVE"},
    {"SAMPLE", "POSITION", "STRETCH", "BLUR", "TONE", "HARMONICS", "SPREAD", "WANDER"},
    {"MODEL","TUNE","DECAY","BODY","SNAP","NOISE","TONE","DRIVE"}};
static const char* kModelName[16] = {"SAW", "PULSE", "FOLD", "SELF FM", "FORMANT", "PLUCK", "BELL", "MORPH", "TRI", "ORGAN", "SYNC", "RING", "WIND", "CRUSH", "PWM", "SAW3"};
constexpr int N_HCH = 28;      // HYPER chord types (up to six notes)
static const char* kChordName[N_HCH] = {"SINGLE", "FIFTH", "SUS2", "MINOR", "MAJOR", "MIN7", "MAJ7", "ADD9", "SUS4", "DIM", "AUG", "MIN6", "MAJ6", "5TH+8VE", "OCTAVES", "FOURTHS", "MIN9", "MAJ9", "DOM7", "DOM9", "MIN11", "6/9", "STACKED 5THS", "SPREAD MAJOR", "SPREAD MINOR", "PENTATONIC", "WHOLE TONE", "QUARTAL"};
static const char* kModSrc[7] = {"OFF", "LFO 1", "LFO 2", "ENV", "HEIGHT", "PATH", "RANDOM"};
static const char* kModDst[7] = {"CUTOFF", "PITCH", "PARAM 1", "PARAM 2", "LEVEL", "PAN", "RESO"};
static const char* kFilterName[3] = {"LOW", "HIGH", "BAND"};

// note lengths used everywhere a time can lock to the tempo: 1/32 .. 1/2 (with triplets T and dotted D), then 1 .. 32 bars; in beats (a quarter note is one beat)
constexpr int N_DIV = 21;
static const float kDivBeats[N_DIV] = {0.08333f, 0.125f, 0.16667f, 0.1875f, 0.25f, 0.33333f, 0.375f, 0.5f, 0.66667f, 0.75f, 1.f, 1.33333f, 1.5f, 2.f, 3.f, 4.f, 8.f, 16.f, 32.f, 64.f, 128.f};
static const char* kDivName[N_DIV] = {"1/32T", "1/32", "1/16T", "1/32D", "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4", "1/2T", "1/4D", "1/2", "1/2D", "1 BAR", "2 BARS", "4 BARS", "8 BARS", "16 BARS", "32 BARS"};
constexpr int N_MOD = 2;
struct Mod { uint8_t src = 0, dst = 0; float amt = 0.f, mix = 1.f; };      // amt: sweep depth; mix: how much modulation is applied
constexpr int N_LFO_SHAPES=7;
static const char* kLfoShape[N_LFO_SHAPES]={"SINE","TRIANGLE","RAMP UP","RAMP DOWN","SQUARE","HOLD RANDOM","SMOOTH RANDOM"};
static float lfoRandom(uint64_t cycle,uint32_t seed){uint32_t x=(uint32_t)cycle^(uint32_t)(cycle>>32)^(seed*747796405u+2891336453u);x^=x>>16;x*=2246822519u;x^=x>>13;x*=3266489917u;x^=x>>16;return (x>>8)*(2.f/16777215.f)-1.f;}
static float lfoWave(int shape,float phase,uint64_t cycle=0,uint32_t seed=0){float wraps=std::floor(phase);float p=phase-wraps;if(wraps>0)cycle+=(uint64_t)wraps;switch(shape){case 1:return p<.25f?4*p:p<.75f?2-4*p:4*p-4;case 2:return 2*p-1;case 3:return 1-2*p;case 4:return p<.5f?1.f:-1.f;case 5:return lfoRandom(cycle,seed);case 6:{float t=p*p*(3-2*p);return lfoRandom(cycle,seed)*(1-t)+lfoRandom(cycle+1,seed)*t;}default:return std::sin(6.283185307f*p);}}
struct DelaySettings {
    uint8_t mode=2, tape=0, rightFree=0, rightDiv=9;
    uint16_t rightMs=375;
    float width=1.f, lowCut=0.f, highCut=1.f, modulation=0.f, modRate=.3f, duck=0.f;
};
static const char* kDelayMode[3]={"MONO","STEREO","PING PONG"};
struct FmOperator {
    float ratio = 1.f, fine = 0.f, hz = 440.f, level = 1.f;
    float attack = 0.005f, decay = 0.4f, sustain = 0.65f, release = 0.5f;
    float feedback = 0.f; uint8_t fixed = 0; uint8_t shape = 0;      // shape: the operator's wave (see kFmShape)
};
constexpr int N_FMSHAPE = 12;
static const char* kFmShape[N_FMSHAPE] = {"SIN", "SW2", "SW3", "SW4", "SW5", "SW6", "SAW", "SQU", "PUL", "IMPTRI", "NOISE", "TRI"};
struct FmPatch {
    FmOperator op[4];
    float route[4][4] = {}; // destination, source; signed phase modulation in radians
    float output[4] = {1.f, 0.f, 0.f, 0.f};
    uint8_t custom = 0;
};
struct Instrument {
    uint8_t engine = E_MACRO;
    char name[12] = "NEW";
    float p[8] = {0, .5f, .5f, 0, 0, 0, 0, .5f};
    float cutoff = 1.f, res = 0.1f; uint8_t ftype = 0;           // filter: 0 lowpass 1 highpass 2 bandpass
    float atk = 0.01f, dec = 0.3f, sus = 0.7f, rel = 0.25f;     // 0..1 each, mapped to seconds
    float level = 0.8f, pan = 0.f, revSend = 0.f, dlySend = 0.f, choSend = 0.f;      // revSend and dlySend are how much of this sound goes to its reverb and its delay (the mix)
    uint8_t revType = 1, dlyTime = 3; float revSize = 0.5f, revDecay = 0.5f, dlyFb = 0.4f;      // its reverb (room, hall, plate, space; size; decay) and its delay (time in steps; feedback)
    float lfo1 = 0.3f, lfo2 = 0.5f;                             // rates 0..1
    Mod mod[N_MOD];
    float revLowCut=0.f,revHighCut=1.f,filterEnv=0.f;
    uint8_t lfoShape[2]={0,0};
    FmPatch fm;
    DelaySettings delay;
    uint8_t chord = 0;                                         // extra voices stacked on every note, in the key (see Engine::kChordOff)
    uint8_t preset = 0;                                        // which preset of its engine this sound was set from (0 = none or changed by hand)
    uint8_t tmpl = 0, num = 0, ownF = 255, ownX = 0, ownY = 0;      // for a building's own copy: which sound it was made from, its number, and where it stands
    int8_t hyNote[6] = {0, 99, 99, 99, 99, 99}; uint8_t hyScale = 0, hyKey = 0;      // HYPER (Orca handheld): the six chord notes in semitones (99 = unused), and the scale / key they bend into (0 = chord as written)
    uint8_t used = 0;                                     // 0 = a spare slot (hidden), 1 = a sound that has been added to the project
    char sample[96] = "";                                      // SAMPLER / DRONE: the chosen file, as a path inside the samples folder (without .wav)
    uint8_t arp = 0, arpRate = 4, arpOct = 0, arpGate = 2;     // arpeggiator: pattern (0 = off), note length (an index into kDivBeats), extra octaves, gate (0..3 short..tied)
    uint8_t lfoSync = 3, lfoDiv1 = 10, lfoDiv2 = 13, dlyFree = 0, dlyDiv = 9, velo = 7; uint16_t dlyMs = 250;      // velo: how hard this building plays, 0..7 (30% to 100%)
    DrumPatch drum;
    //      // LFO bit 0/1: locked to the tempo (length in lfoDiv); delay: dlyFree = 0 locks to the tempo (dlyDiv), 1 uses dlyMs
};

static void drumSelectModel(Instrument& in,int model){
    auto v=drumFactoryModel(model);auto keep=in.drum;std::copy(v.p,v.p+8,in.p);in.drum=v.drum;
    in.drum.sampleMix=keep.sampleMix;in.drum.sampleTune=keep.sampleTune;in.drum.sampleStart=keep.sampleStart;in.drum.sampleLength=keep.sampleLength;in.drum.sampleDecay=keep.sampleDecay;
    in.drum.probability=keep.probability;in.drum.swing=keep.swing;in.drum.humanMs=keep.humanMs;in.drum.delayMs=keep.delayMs;in.drum.rolls=keep.rolls;in.drum.rollDiv=keep.rollDiv;in.drum.rollFade=keep.rollFade;in.preset=0;
}

// Every graph edge uses the preceding sample, including feedback: deterministic for any routing cycle.
static void fmRouting(const Instrument& in, float route[4][4], float output[4]) {
    if (in.fm.custom) { std::memcpy(route, in.fm.route, sizeof in.fm.route); std::memcpy(output, in.fm.output, sizeof in.fm.output); return; }
    std::memset(route, 0, sizeof(float) * 16); std::fill(output, output + 4, 0.f);
    float a=in.p[4]*8.f,b=in.p[5]*8.f,c=in.p[6]*8.f; output[0]=1.f;
    switch(std::min(7,int(in.p[0]*8.f))) {
      case 0: route[0][1]=a;route[1][2]=b;route[2][3]=c;break;
      case 1: route[0][1]=a;route[2][3]=c;output[0]=.7f;output[2]=.45f;break;
      case 4: route[0][1]=a;route[1][2]=b;output[0]=.7f;output[3]=.45f;break;
      case 2: route[0][1]=a;route[0][2]=b;route[0][3]=c;break;
      case 3: output[0]=.6f;output[1]=.4f;output[2]=.4f;route[2][3]=c;break;
      case 5: route[1][3]=b;route[2][3]=c;route[0][1]=a;route[0][2]=b*.7f;break;
      case 6: route[1][3]=b;route[0][1]=a;route[0][2]=c;break;
      default: route[0][1]=a;route[1][2]=b;route[2][3]=c;route[0][3]=c*.5f;break;
    }
    route[3][3]=in.p[7]*1.5f;
}
static void fmMakeCustom(Instrument& in) {
    if(in.fm.custom)return;
    fmRouting(in,in.fm.route,in.fm.output);in.fm.custom=1;
}
// turn a preset-style FM sound (ratios and indexes held in the eight knobs) into an operator-by-operator one that sounds the same, so every operator can be edited
static void fmToOperators(Instrument& in) {
    if(in.fm.custom)return; static const float ratios[9]={.5f,1.f,2.f,3.f,4.f,5.f,6.f,7.f,8.f};
    for(int q=0;q<4;q++){float coarse=q==0?1.f:ratios[std::max(0,std::min(8,int(in.p[q]*8.99f)))];in.fm.op[q].ratio*=coarse;}
    fmRouting(in,in.fm.route,in.fm.output);in.fm.custom=1;for(int q=1;q<4;q++)in.p[q]=(1+0.45f)/8.99f;
    in.fm.route[3][3]=0.f; in.fm.op[3].feedback=in.p[7]*1.5f;      // (the feedback knob moves to the operator that carries it)
}
struct Sample {      // a file in the samples folder; its audio is read from the card only when something uses it (so thousands of files cost nothing until chosen)
    std::string name, path; std::vector<float> d; float sr = 44100.f; long bytes = 0; uint64_t stamp = 0; size_t resv = 0, total = 0; std::atomic<bool> loaded{false}, loading{false};      // stamp: when it was last wanted (the oldest unused file is released first); resv: memory set aside while it loads; total: its real length in frames
    Sample() = default;
    Sample(Sample&& o) noexcept : name(std::move(o.name)), path(std::move(o.path)), d(std::move(o.d)), sr(o.sr), bytes(o.bytes), stamp(o.stamp), resv(o.resv), total(o.total) { loaded.store(o.loaded.load()); loading.store(o.loading.load()); }
    Sample(const Sample& o) : name(o.name), path(o.path), d(o.d), sr(o.sr), bytes(o.bytes), stamp(o.stamp), resv(o.resv), total(o.total) { loaded.store(o.loaded.load()); loading.store(o.loading.load()); }
};

struct Pulse { int x, y, dx, dy, trans; bool warped = false; int dist = 0; int8_t hx[3] = {-1, -1, -1}, hy[3] = {-1, -1, -1}; uint8_t hn = 0; float acc = 1.f; };      // acc: the velocity the walker has picked up from the road (painted squares set it)      // hx/hy: the buildings this walker has just sounded, so one it passes on a bend of the road sounds once, not once for each side
struct SongRow { uint8_t mask; uint8_t bars; };
enum Gate { G_NONE, G_BLOCK, G_BOUNCE, G_CHANCE, G_UP, G_DOWN, N_GATE };
static const char* kGateName[N_GATE] = {"-", "BLOCK", "BOUNCE", "CHANCE", "UP", "DOWN"};
enum LinkKind { L_PIPE, L_LADDER, L_LIFT, L_STAIRS, L_TUNNEL, N_LINK };
static const char* kLinkName[N_LINK] = {"PIPE", "LADDER", "LIFT", "STAIRS", "TUNNEL"};
struct Link { int f0, x0, y0, f1, x1, y1, kind; };
struct Source { int x, y, period, phase; };

struct Floor {
    uint8_t h[GW][GH], v[GW][GH];
    uint8_t note[GW][GH];   // 0 = none, else bank instrument+1: every note can be any instrument, like the instrument column in an M8 phrase
    uint8_t gate[GW][GH], turn[GW][GH];
    uint8_t len2[GW][GH];    // how many steps this building's note lasts (0 = the floor's length)
    uint8_t pvel[GW][GH];    // a road square's painted velocity: 0 none (the walker keeps what it has), 1 soft, 2 medium, 3 high
    uint8_t look[GW][GH];    // which of a building's looks it has (its wall colour and roof style): 0 by default, so buildings of a kind are alike until you change one
    uint8_t face[GW][GH];    // which way a building's front door faces: 0 east, 1 south, 2 west, 3 north; the building sounds when a walker steps onto the square in front of its door
    uint8_t deg[GW][GH];     // the scale step each building plays, chosen when it is placed (0 = not chosen: use the old rule, its row)
    std::vector<Source> src; std::vector<Pulse> pulses;
    int instr = 0 /* instrument new notes get */, colour = 0, octave = 0, len = 2, rate = 1; uint8_t div = 4;      // div: how often the floor's walkers move one square, an index into the shared clock list (4 = 1/16); rate is the older whole-steps way, kept so old songs load
    uint8_t reach = 1;       // 1: a building hears a walker pass beside it (any of the eight squares around it); 0: only when the walker stands on its square (how old songs behave)
    bool mute = false, solo = false; float level = 0.8f, pan = 0.f;      // the mixer (solo is for the session only: it is not saved)
    Pulse pv[48]; int pvn = 0; uint32_t pvSeq = 0;           // a copy of the pulses for the screen to draw; the audio side updates it, the screen reads it without waiting
    Floor() { clear(); }
    void clear() { std::memset(h, 0, sizeof h); std::memset(v, 0, sizeof v); std::memset(note, 0, sizeof note); std::memset(gate, 0, sizeof gate); std::memset(turn, 0, sizeof turn); std::memset(deg, 0, sizeof deg); std::memset(face, 1, sizeof face); std::memset(pvel, 0, sizeof pvel); std::memset(look, 0, sizeof look); std::memset(len2, 0, sizeof len2); src.clear(); pulses.clear(); pvn = 0; }
    bool edge(int x, int y, int dx, int dy) const {
        if (dx == 1) return x < GW - 1 && h[x][y];
        if (dx == -1) return x > 0 && h[x - 1][y];
        if (dy == 1) return y < GH - 1 && v[x][y];
        if (dy == -1) return y > 0 && v[x][y - 1];
        return false;
    }
    void setEdge(int x, int y, int dx, int dy, uint8_t on) {
        if (dx == 1 && x < GW - 1) h[x][y] = on; else if (dx == -1 && x > 0) h[x - 1][y] = on;
        else if (dy == 1 && y < GH - 1) v[x][y] = on; else if (dy == -1 && y > 0) v[x][y - 1] = on;
    }
    Source* srcAt(int x, int y) { for (auto& s : src) if (s.x == x && s.y == y) return &s; return nullptr; }
    void removeSrc(int x, int y) { src.erase(std::remove_if(src.begin(), src.end(), [&](const Source& s) { return s.x == x && s.y == y; }), src.end()); }
    bool hasPipe(int x, int y) const { return edge(x, y, 1, 0) || edge(x, y, -1, 0) || edge(x, y, 0, 1) || edge(x, y, 0, -1); }
};

struct StereoCuts {
    float rate=0,low=0,high=1,lowK=0,highK=1,lo[2]={},hi[2]={};
    void configure(float l,float h,float sr){if(l==low&&h==high&&rate==sr)return;rate=sr;low=l;high=h;lowK=l<=0?0:1.f-std::exp(-6.2831853f*std::min(sr*.45f,20.f*std::pow(100.f,l))/sr);highK=h>=1?1:1.f-std::exp(-6.2831853f*std::min(sr*.45f,500.f*std::pow(40.f,h))/sr);}
    void clear(){lo[0]=lo[1]=hi[0]=hi[1]=0;}
    void process(float& l,float& r){float* channels[2]={&l,&r};for(int c=0;c<2;c++){float x=*channels[c];if(highK<1){hi[c]+=(x-hi[c])*highK;x=hi[c];}if(lowK>0){lo[c]+=(x-lo[c])*lowK;x-=lo[c];}*channels[c]=x;}}
};
struct Reverb {      // four comb filters and two all-pass filters on each side; its type, size and decay can be changed (that clears it)
    static constexpr int NC = 4, NA = 2, MAXL = 4096;
    std::vector<float> c[2][NC], a[2][NA]; int ci[2][NC] = {}, ai[2][NA] = {}, cn[2][NC] = {}, an[2][NA] = {}; float damp[2][NC] = {}, g = 0.86f, dk = 0.35f;
    void init(float sr) { (void)sr; for (int s = 0; s < 2; s++) { for (int i = 0; i < NC; i++) c[s][i].assign(MAXL, 0.f); for (int i = 0; i < NA; i++) a[s][i].assign(1024, 0.f); } configure(1, 4, 4, sr); }
    void configure(int type, int size, int decay, float sr) {      // type: 0 room, 1 hall, 2 plate, 3 space; size and decay 0..7
        static const int cl[2][NC] = {{1557, 1617, 1491, 1422}, {1580, 1640, 1514, 1445}}, al[2][NA] = {{225, 556}, {248, 579}};
        static const float tm[4] = {0.55f, 1.f, 0.75f, 1.5f}, dkk[4] = {0.45f, 0.3f, 0.12f, 0.22f}; type = std::max(0, std::min(3, type)); float mul = tm[type] * (0.5f + std::max(0, std::min(7, size)) / 7.f);
        for (int s = 0; s < 2; s++) { for (int i = 0; i < NC; i++) cn[s][i] = std::max(64, std::min(MAXL - 1, (int)(cl[s][i] * sr / 44100.f * mul))); for (int i = 0; i < NA; i++) an[s][i] = std::max(32, std::min(1000, (int)(al[s][i] * sr / 44100.f * std::max(0.6f, std::min(1.4f, mul))))); }
        g = 0.72f + 0.26f * std::max(0, std::min(7, decay)) / 7.f; dk = dkk[type]; clear();
    }
    void clear() { for (int s = 0; s < 2; s++) { for (int i = 0; i < NC; i++) { std::fill(c[s][i].begin(), c[s][i].end(), 0.f); damp[s][i] = 0; ci[s][i] = 0; } for (int i = 0; i < NA; i++) { std::fill(a[s][i].begin(), a[s][i].end(), 0.f); ai[s][i] = 0; } } }
    float run(int s, float in) {
        float out = 0;
        for (int i = 0; i < NC; i++) { auto& b = c[s][i]; int& k = ci[s][i]; float y = b[k]; damp[s][i] += (y - damp[s][i]) * dk; b[k] = in * 0.3f + damp[s][i] * g; if (++k >= cn[s][i]) k = 0; out += y; }
        for (int i = 0; i < NA; i++) { auto& b = a[s][i]; int& k = ai[s][i]; float y = b[k]; b[k] = out + y * 0.5f; out = y - out; if (++k >= an[s][i]) k = 0; }
        return out * 0.5f;
    }
};
struct Chorus {      // a slow, wide chorus: two delayed copies per side, each wobbling a little, so sounds thicken and drift apart
    std::vector<float> b[2]; int w = 0, n = 0; float ph[2] = {0.f, 0.37f}, sr = 44100.f;
    void init(float rate) { sr = rate; n = (int)(rate * 0.06f); b[0].assign(n, 0.f); b[1].assign(n, 0.f); w = 0; }
    void clear() { std::fill(b[0].begin(), b[0].end(), 0.f); std::fill(b[1].begin(), b[1].end(), 0.f); }
    void run(float inL, float inR, float& oL, float& oR) {
        b[0][w] = inL; b[1][w] = inR; ph[0] += 0.42f / sr; if (ph[0] >= 1.f) ph[0] -= 1.f; ph[1] += 0.57f / sr; if (ph[1] >= 1.f) ph[1] -= 1.f;
        auto tap = [&](int ch, float ms, float depth, float phase) { float d = (ms + depth * drumSin(phase)) * 0.001f * sr; float rp = (float)w - d; while (rp < 0) rp += n; int i0 = (int)rp; float fr = rp - i0; int i1 = i0 + 1 == n ? 0 : i0 + 1; return b[ch][i0] * (1.f - fr) + b[ch][i1] * fr; };
        float l1 = tap(0, 14.f, 3.5f, ph[0]), l2 = tap(0, 22.f, 3.f, ph[1] + 0.5f), r1 = tap(1, 17.f, 3.5f, ph[0] + 0.25f), r2 = tap(1, 26.f, 3.f, ph[1] + 0.8f);
        oL = (l1 + r2 * 0.4f) * 0.8f; oR = (r1 + l2 * 0.4f) * 0.8f; if(++w>=n)w=0;
    }
};
struct Delay;
struct Delay {
    std::vector<float> b[2]; int w=0,n=0;float fb=.45f,lp[2]={},hp[2]={};
    float sr=44100,lowK=0,highK=1,width=1,modDepth=0,modInc=0,phase=0,duck=0,duckEnv=0,duckAttack=.02f,duckRelease=.0002f,tapeSlew=.001f;
    float configuredKeys[9]={};bool configured=false;float fadeInc=1.f/(44100.f*.025f);
    float timeL=0,timeR=0,targetL=0,targetR=0,oldL=0,oldR=0,fade=1;uint8_t mode=2,tape=0;bool external=false;
    void init(float rate){sr=rate;n=(int)(sr*4.f);b[0].assign(n,0.f);b[1].assign(n,0.f);clear();}
    void clear(){for(auto& x:b)std::fill(x.begin(),x.end(),0.f);w=0;lp[0]=lp[1]=hp[0]=hp[1]=0;duckEnv=0;timeL=timeR=targetL=targetR=oldL=oldR=0;fade=1;phase=0;external=false;configured=false;}
    void configure(const DelaySettings& cfg,float left,float right,bool explicitlyConfigured=true){
        external=explicitlyConfigured;float keys[9]={cfg.width,cfg.duck,cfg.lowCut,cfg.highCut,cfg.modulation,cfg.modRate,float(cfg.mode),float(cfg.tape),sr};bool same=configured;
        for(int i=0;i<9;i++)same&=keys[i]==configuredKeys[i];
        if(!same){std::copy(keys,keys+9,configuredKeys);configured=true;fadeInc=1.f/(sr*.025f);
        duckAttack=1.f-std::exp(-1.f/(sr*.005f));duckRelease=1.f-std::exp(-1.f/(sr*.15f));tapeSlew=1.f-std::exp(-1.f/(sr*.025f));
        mode=std::min<int>(2,cfg.mode);tape=cfg.tape!=0;width=std::max(0.f,std::min(1.f,cfg.width));duck=std::max(0.f,std::min(1.f,cfg.duck));
        float lc=cfg.lowCut<=0?0:20.f*std::pow(100.f,cfg.lowCut);
        float hc=cfg.highCut>=1?sr*.49f:500.f*std::pow(40.f,cfg.highCut);if(tape)hc=std::min(hc,8000.f);
        lowK=lc>0?1.f-std::exp(-6.2831853f*lc/sr):0;
        highK=cfg.highCut>=1&&!tape?1.f:1.f-std::exp(-6.2831853f*std::min(sr*.45f,hc)/sr);
        modDepth=std::max(0.f,std::min(1.f,cfg.modulation))*.008f*sr;modInc=(.05f+std::max(0.f,std::min(1.f,cfg.modRate))*4.95f)/sr;
        }
        left=std::max(2.f,std::min((float)n-2,left));right=mode==1?std::max(2.f,std::min((float)n-2,right)):left;
        if(timeL==0){timeL=targetL=oldL=left;timeR=targetR=oldR=right;}
        else if(std::fabs(left-targetL)>.5f || std::fabs(right-targetR)>.5f){oldL=timeL;oldR=timeR;targetL=left;targetR=right;fade=0;}
    }
    float tap(int ch,float delay)const{
        float pos=(float)w-std::max(1.f,std::min((float)n-2,delay));if(pos<0)pos+=n;
        int i=(int)pos,j=i+1==n?0:i+1;float f=pos-i;return b[ch][i]*(1-f)+b[ch][j]*f;
    }
    void run(float inL,float inR,int d,float& oL,float& oR){
        float requested=std::max(2.f,std::min((float)n-2,(float)d));
        if(timeL==0||(!external&&std::fabs(requested-targetL)>.5f)){DelaySettings c;configure(c,requested,requested,false);}
        float wobble=0;if(modDepth>0){phase+=modInc;if(phase>=1)phase-=1;wobble=std::sin(6.2831853f*phase)*modDepth;}
        float l,rr;
        if(tape){timeL+=(targetL-timeL)*tapeSlew;timeR+=(targetR-timeR)*tapeSlew;l=tap(0,timeL+wobble);rr=tap(1,timeR-wobble);}
        else {fade=std::min(1.f,fade+fadeInc);if(fade==1){timeL=oldL=targetL;timeR=oldR=targetR;l=tap(0,targetL+wobble);rr=tap(1,targetR-wobble);}else{l=tap(0,oldL+wobble)*(1-fade)+tap(0,targetL+wobble)*fade;rr=tap(1,oldR-wobble)*(1-fade)+tap(1,targetR-wobble)*fade;}}
        float wet[2]={l,rr};for(int c=0;c<2;c++){lp[c]+=(wet[c]-lp[c])*highK;wet[c]=lp[c];if(lowK>0){hp[c]+=(wet[c]-hp[c])*lowK;wet[c]-=hp[c];}if(tape)wet[c]=std::tanh(wet[c]*1.8f)/1.8f;}
        float feedback=std::max(0.f,std::min(.95f,fb));
        if(mode==0){float x=(inL+inR)*.5f+wet[0]*feedback;b[0][w]=b[1][w]=x;wet[1]=wet[0];}
        else if(mode==1){b[0][w]=inL+wet[0]*feedback;b[1][w]=inR+wet[1]*feedback;}
        else {b[0][w]=(inL+inR)*.5f+wet[1]*feedback;b[1][w]=wet[0]*feedback;}
        float peak=std::max(std::fabs(inL),std::fabs(inR));duckEnv+=(peak-duckEnv)*(peak>duckEnv?duckAttack:duckRelease);
        float gain=1.f/(1.f+duck*duckEnv*12.f),mid=(wet[0]+wet[1])*.5f,side=(wet[0]-wet[1])*.5f*width;
        oL=(mid+side)*gain;oR=(mid-side)*gain;if(++w>=n)w=0;
    }
};

// ---- drone/stretch engine: a Paulstretch-style spectral stretch of one of your samples ----
struct DroneState {
    static constexpr int N = 32768, H = N / 2, PREFETCH = H / 8;
    bool used = false; std::atomic<int> state{0};                // state: 0 idle, 1 a block is requested / being computed, 2 a block is ready
    double pos = 0; float gain = 1.f, wander = 0.f, lastPosition = 0.f; bool spectrumReady = false; int outPos = H, cur = 0; uint32_t seed = 1;
    float re[N], im[N], re2[N], im2[N], olaL[N], olaR[N], spectrum[N/2+1]; float bufL[2][H], bufR[2][H];
    Instrument jin; int jsample = -1; float jrate = 1.f;          // the job the worker reads (set by the audio thread before state becomes 1)
    DroneState() { std::memset(olaL, 0, sizeof olaL); std::memset(olaR, 0, sizeof olaR); std::memset(bufL, 0, sizeof bufL); std::memset(bufR, 0, sizeof bufR); }
};
static float gCos[DroneState::N / 2], gSin[DroneState::N / 2], gWin[DroneState::N]; static int gRev[DroneState::N]; static bool gFftReady = false;
static void fftInit() {
    if (gFftReady) return; const int N = DroneState::N;
    for (int i = 0; i < N / 2; i++) { gCos[i] = (float)std::cos(6.283185307 * i / N); gSin[i] = (float)std::sin(6.283185307 * i / N); }
    for (int i = 0; i < N; i++) gWin[i] = (float)std::sin(3.14159265358979 * (i + 0.5) / N);
    int bits = 0; while ((1 << bits) < N) bits++;
    for (int i = 0; i < N; i++) { int r = 0; for (int b = 0; b < bits; b++) if (i & (1 << b)) r |= 1 << (bits - 1 - b); gRev[i] = r; }
    gFftReady = true;
}
static void fft(float* re, float* im, bool inverse) {
    const int N = DroneState::N;
    for (int i = 0; i < N; i++) { int j = gRev[i]; if (j > i) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); } }
    for (int len = 2; len <= N; len <<= 1) {
        int half = len >> 1, step = N / len;
        for (int i = 0; i < N; i += len) for (int k = 0; k < half; k++) {
            float wr = gCos[k * step], wi = inverse ? gSin[k * step] : -gSin[k * step];
            int a = i + k, b = a + half; float tr = re[b] * wr - im[b] * wi, ti = re[b] * wi + im[b] * wr;
            re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
        }
    }
}
static inline float drnd(uint32_t& s) { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return (s & 0xFFFFFF) / 16777216.f; }

struct VisSnap {                      // what the floors looked like at one tick, and which audio frame that tick happened on
    uint64_t at = 0; uint8_t n[MAX_FLOORS] = {}; uint8_t trig[MAX_FLOORS] = {}; Pulse p[MAX_FLOORS][48]; uint8_t tn[MAX_FLOORS] = {}; uint8_t tx[MAX_FLOORS][6] = {}, ty[MAX_FLOORS][6] = {};      // tn/tx/ty: the tiles whose notes sounded on this tick
};

constexpr int N_MACRO = 50;      // macro shapes: 0-15 the originals, 16-49 the newer (M8 / Braids-style) ones
static const char* kMacroName[N_MACRO] = {"SAW", "PULSE", "FOLD", "SELF FM", "FORMANT", "PLUCK", "BELL", "MORPH", "SINE TRIANGLE", "ORGAN", "SAW SYNC", "RING", "WIND", "CRUSH", "PWM", "SUPERSAW",
    "CSAW", "SAW SQUARE", "BUZZ", "SQUARE SUB", "SAW SUB", "SQUARE SYNC", "TRIPLE SAW", "TRIPLE SQUARE", "TRIPLE TRIANGLE", "TRIPLE SINE", "TRIPLE RING", "SAW SWARM", "SAW COMB", "TOY",
    "DIGITAL LP", "DIGITAL PK", "DIGITAL BP", "DIGITAL HP", "VOSIM", "VOWEL", "VOWEL FOF", "HARMONICS", "FM", "FEEDBACK FM", "CHAOTIC FM", "PLUCKED", "BOWED", "BLOWN", "FLUTED",
    "FILTERED NOISE", "TWIN PEAKS", "CLOCKED NOISE", "PARTICLE NOISE", "GRANULAR CLOUD"};
static const int kHCh[N_HCH][6] = {{0, 0, 0, 0, 0, 0}, {0, 7, 12, 0, 0, 0}, {0, 2, 7, 12, 0, 0}, {0, 3, 7, 12, 0, 0}, {0, 4, 7, 12, 0, 0}, {0, 3, 7, 10, 0, 0}, {0, 4, 7, 11, 0, 0}, {0, 4, 7, 14, 0, 0}, {0, 5, 7, 12, 0, 0}, {0, 3, 6, 9, 0, 0}, {0, 4, 8, 12, 0, 0}, {0, 3, 7, 9, 0, 0}, {0, 4, 7, 9, 0, 0}, {0, 7, 12, 19, 0, 0}, {0, 12, 24, 0, 0, 0}, {0, 5, 10, 15, 0, 0},
    {0, 3, 7, 10, 14, 0}, {0, 4, 7, 11, 14, 0}, {0, 4, 7, 10, 0, 0}, {0, 4, 7, 10, 14, 0}, {0, 3, 7, 10, 14, 17}, {0, 4, 7, 9, 14, 0}, {0, 7, 14, 21, 28, 0}, {0, 7, 12, 16, 19, 24}, {0, 7, 12, 15, 19, 24}, {0, 2, 4, 7, 9, 0}, {0, 2, 4, 6, 8, 10}, {0, 5, 10, 15, 20, 25}};
static const int kHChN[N_HCH] = {1, 3, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 4, 3, 4, 5, 5, 4, 5, 6, 5, 5, 6, 6, 5, 6, 6};
// HYPER scales: semitones above the key (a scale of any length); chord intervals in semitones are bent onto the scale's degrees
constexpr int N_HSCALE = 14;
static const char* kHScaleName[N_HSCALE] = {"OFF (AS WRITTEN)", "MAJOR", "MINOR", "DORIAN", "PHRYGIAN", "LYDIAN", "MIXOLYDIAN", "LOCRIAN", "HARMONIC MINOR", "MELODIC MINOR", "MAJOR PENTATONIC", "MINOR PENTATONIC", "WHOLE TONE", "BLUES"};
static const int kHScale[N_HSCALE][8] = {{0}, {0, 2, 4, 5, 7, 9, 11, -1}, {0, 2, 3, 5, 7, 8, 10, -1}, {0, 2, 3, 5, 7, 9, 10, -1}, {0, 1, 3, 5, 7, 8, 10, -1}, {0, 2, 4, 6, 7, 9, 11, -1}, {0, 2, 4, 5, 7, 9, 10, -1}, {0, 1, 3, 5, 6, 8, 10, -1},
    {0, 2, 3, 5, 7, 8, 11, -1}, {0, 2, 3, 5, 7, 9, 11, -1}, {0, 2, 4, 7, 9, -1, -1, -1}, {0, 3, 5, 7, 10, -1, -1, -1}, {0, 2, 4, 6, 8, 10, -1, -1}, {0, 3, 5, 6, 7, 10, -1, -1}};
static int hyScaleLen(int s) { if (s <= 0) return 12; int n = 0; while (n < 8 && kHScale[s][n] >= 0) n++; return n; }
static int hyScalePitch(int s, int k) { int n = hyScaleLen(s); int o = (k >= 0 ? k / n : -((-k + n - 1) / n)); int r = k - o * n; return 12 * o + kHScale[s][r]; }
// the chord of a note that is played: semitone offsets from the note, bent into the scale if there is one
static int hyperChord(const Instrument& in, float midiNote, float* off) {
    int cnt = 0; int s = std::min<int>(N_HSCALE - 1, in.hyScale); int m = (int)std::lround(midiNote);
    if (s == 0) { for (int k = 0; k < 6; k++) if (in.hyNote[k] != 99) off[cnt++] = (float)in.hyNote[k]; return std::max(1, cnt); }
    int n = hyScaleLen(s), rel = m - in.hyKey; int oct = (int)std::floor(rel / 12.0), pc = rel - 12 * oct, j = 0; for (int i = 0; i < n; i++) if (kHScale[s][i] <= pc) j = i;      // the note's place in the scale (snapped down if it is not in it)
    int base = oct * n + j, rootP = rel;      // every chord note lands on a pitch of the scale (a played note outside the scale is moved down onto it)
    for (int k = 0; k < 6; k++) if (in.hyNote[k] != 99) { int x = in.hyNote[k]; int d = (int)std::lround(x * (double)n / 12.0); off[cnt++] = (float)(hyScalePitch(s, base + d) - rootP); }
    return std::max(1, cnt);
}
struct Voice {
    bool on = false, rel = false; int flr = 0, slot = -1, rvu = -1, dlu = -1;      // rvu / dlu: which shared reverb and which delay line carry this note's sends
    Instrument in; float f = 440, vel = 1, fpan = 0, dist = 0, row = 0;
    float t = 0, relT = 0, lenT = 0.2f, envLevel = 0, relStart = 0;
    double ph[16] = {};
    uint64_t lfoCycle[2]={};
    double hyperPhase[18] = {}; float hyMul[6] = {1, 1, 1, 1, 1, 1}; int hyCnt = 0; bool hyInit = false; // Independent state for four chord notes, each with three unison oscillators.
    float fmPrevious[4] = {}, fmEnv[4] = {}, fmEnvStep[4] = {}, fmRelease[4] = {};
    float fmInc[4] = {}, fmRoute[4][4] = {}, fmOutput[4] = {}; bool fmReleased = false; float fmReleaseT = 0.f;
    float pluckLp = 0, fLow2 = 0, fa = 0, fb = 0, fc = 0, fd = 0, fbk = 0, fLow = 0, fBand = 0;      // pluck lowpass, two formant filters, FM feedback, main filter
    float filterState[2][2]={},filterCoeff[4]={},filterStep[4]={},cutNorm=1,filterGoal[4]={},filterCutKey=-1,filterResKey=-1,levelKey=-1,levelGain=0;
    float rnd = 0; double spos = 0; int sample = -1, slice = 0;
    double xph[8] = {}; float xs[16] = {}; float dl[2048] = {}; int dlw = 0; bool xinit = false;      // (the new macro shapes) extra phases, filter states, a delay line for comb and plucked sounds
    double gph[8] = {}; float ginc[8] = {}, gage[8] = {}, glen[8] = {};      // grains of the granular cloud
    DrumState drum;
    uint32_t age = 0; int drone = -1;
    // set once when the note starts
    float A = 0.01f, Dc = 0.3f, Rl = 0.25f, decMul = 1.f, menvMul = 1.f, relMul = 1.f, lfoInc1 = 0, lfoInc2 = 0; bool useL1 = false, useL2 = false; float lr1 = -1.f, lr2 = -1.f;
    // run-time envelope state, and "control rate" values recomputed every 16 samples
    float lenScale = 1.f;      // how much longer or shorter than the standard two steps this note is: it stretches the decay too, so a percussive sound really changes with its length
    float decVal = 1.f, menvVal = 1.f, relEnv = 1.f, envCur = 0, envStep = 0; int ctl = 0;
    float cInc = 0, cp1 = 0.5f, cp2 = 0.5f, pitchMul = 1.f, cPluckK = 0, cBell[4] = {0, 0, 0, 0}, cFmEnv = 1.f, cRate = 1.f, gL = 0, gR = 0, ff = 0, qf = 1.f; bool filtOn = false;
};

// a table sine: several times cheaper than libm's sin on the handhelds' small processors, accurate to about 1e-6
static float gSinTab[2049]; static bool gSinReady = false;
static void sinInit() { if (gSinReady) return; for (int i = 0; i < 2049; i++) gSinTab[i] = (float)std::sin(6.283185307179586 * i / 2048.0); gSinReady = true; }
static inline float fsinCycles(float c) { c -= std::floor(c); float x = c * 2048.f; int i = (int)x; float f = x - i; return gSinTab[i] + (gSinTab[i + 1] - gSinTab[i]) * f; }
static inline float sinr(float radians) { return fsinCycles(radians * 0.15915494309f); }
// tiny numbers near zero are very slow on the handhelds' processors; tell this thread to treat them as zero
static inline void flushDenormals() {
#if defined(__aarch64__)
    uint64_t fpcr; __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr)); fpcr |= (1ULL << 24); __asm__ volatile("msr fpcr, %0" :: "r"(fpcr));
#elif defined(__SSE__)
    _mm_setcsr(_mm_getcsr() | 0x8040);
#endif
}
static inline float polyblep(float t, float dt) { if (t < dt) { t /= dt; return t + t - t * t - 1.f; } if (t > 1.f - dt) { t = (t - 1.f) / dt; return t * t + t + t + 1.f; } return 0.f; }
static inline float sawBL(float ph, float dt) { return 2.f * ph - 1.f - polyblep(ph, dt); }
static inline float sqBL(float ph, float dt, float pw) { float v = ph < pw ? 1.f : -1.f; v += polyblep(ph, dt); float p2 = ph - pw; if (p2 < 0) p2 += 1.f; v -= polyblep(p2, dt); return v; }


// ---- the glitch bus: sixteen effects on the whole mix, in two banks (TIME and WEATHER). Each is held while a pad is pressed (or latched) and fades in and out without clicks ----
constexpr int N_FX = 16;
static const char* kFxName[N_FX] = {"HICCUP", "REWIND", "STILL", "POWER CUT", "SHUTTERS", "DOORS", "ECHO PIPE", "CANYON", "FOG", "SANDSTORM", "CRUMBLE", "HEAT HAZE", "BELLS", "WHISTLE", "FLOOD", "PRESSURE"};
static const char* kFxSub[N_FX] = {"BEAT REPEAT", "BACKWARDS", "FREEZE A MOMENT", "TAPE STOP", "CHOP THE VOLUME", "RHYTHM GATE", "DUB DELAY", "PING-PONG ECHO", "DARKEN", "DISTORT", "BIT CRUSH", "WOBBLE", "RING MOD", "COMB WHISTLE", "BIG REVERB", "SQUASH"};
static const char* kFxAmtName[N_FX] = {"MIX", "MIX", "SIZE", "STOP TIME", "DEPTH", "DEPTH", "LEVEL", "LEVEL", "DEPTH", "DRIVE", "DEPTH", "DEPTH", "LEVEL", "LEVEL", "LEVEL", "DEPTH"};      // what each pad's amount means; for all of these but SIZE and STOP TIME, 0 is no effect at all
constexpr uint32_t FX_USES_DIV = (1u << 0) | (1u << 1) | (1u << 4) | (1u << 6) | (1u << 7);      // these have a note length (up/down); every effect has an amount (left/right)
struct MasterFx {
    float sr = 48000.f; std::vector<float> ring[2]; int rn = 0, rw = 0; uint32_t mask = 0, prev = 0, regrab = 0; float m[N_FX] = {}; uint8_t div[N_FX]; float amt[N_FX]; float sm = 0.002f;
    struct Loop { std::vector<float> buf[2]; int len = 1, pos = 0; } lp[3]; uint8_t lastDiv[N_FX] = {}; float lastAmt2 = 0.6f, preE = 0.f, postE = 0.f, lvG = 1.f, rootHz = 220.f, kE = 0.0001f, bellInc = 0.f, crLv = 1.f; int combLd = 100, crHoldN = 2, chk = 0; bool act = false; float tapeR = 0, tapeS = 1.f; double clock = 0; float gate = 1.f, door = 1.f;
    Delay dub, can; int dubTail = 0, canTail = 0, combTail = 0; Reverb rev; int revTail = 0;
    float fogF = 18000.f, fog[2][2] = {}; float drive = 0.f; int crCnt = 0; float crHold[2] = {}; float hz[2][4096] = {}; int hzW = 0; float hzPh = 0.f; float ringPh = 0.f; float comb[2][2048] = {}; int combW = 0; float prEnv = 0.f;
    void init(float s) {
        sr = s; rn = (int)(sr * 6.f); for (int c = 0; c < 2; c++) { ring[c].assign(rn, 0.f); for (auto& l : lp) l.buf[c].assign(rn / 2, 0.f); } dub.init(sr); can.init(sr); rev.init(sr); rev.configure(3, 6, 6, sr); sm = 1.f - std::exp(-1.f / (0.008f * sr)); kE = 1.f - std::exp(-1.f / (0.15f * sr));
        for (int i = 0; i < N_FX; i++) { div[i] = 7; amt[i] = 0.f; } div[0] = 4; div[1] = 7; div[4] = 4; div[6] = 9; div[7] = 12; amt[0] = 1.f; amt[1] = 1.f; amt[2] = 0.5f; amt[3] = 0.4f;      // levels start at nothing; the repeats start fully in, STILL at a middle size, POWER CUT at a middle stop time
    }
    int divSamples(int i, float bpm) const { return (int)(kDivBeats[std::min<int>(N_DIV - 1, div[i])] * 60.0 / bpm * sr); }
    void grab(int i, float bpm) {      // copy the last moment of the music into the loop: that is what repeats (it can be grabbed again at any time, so the repeat follows the music)
        Loop& l = lp[i]; l.len = i == 2 ? 1024 + (int)(amt[2] * 7000) : std::max(256, std::min(rn / 2, divSamples(i, bpm))); int st = (rw - l.len + rn) % rn;
        for (int c = 0; c < 2; c++) for (int k = 0; k < l.len; k++) l.buf[c][k] = ring[c][(st + k) % rn]; l.pos = 0; lastDiv[i] = div[i]; if (i == 2) lastAmt2 = amt[2]; m[i] = std::min(m[i], 0.15f);
    }
    void engage(int i, float bpm) {
        if (i <= 2) grab(i, bpm);
        else if (i == 3) { tapeR = (float)((rw - 2 + rn) % rn); tapeS = 1.f; }
        else if (i == 13) combTail = (int)(sr * 2); else if (i == 6) dubTail = (int)(sr * 8); else if (i == 7) canTail = (int)(sr * 8); else if (i == 14) revTail = (int)(sr * 7);
    }
    bool busy() const { if (mask) return true; for (int i = 0; i < N_FX; i++) if (m[i] > 0.001f) return true; return dubTail > 0 || canTail > 0 || revTail > 0 || combTail > 0 || fogF < 17000.f; }
    void process(float& L, float& R, float bpm) {
        uint32_t rise = mask & ~prev; prev = mask; if (rise) { act = true; for (int i = 0; i < N_FX; i++) if ((rise >> i) & 1) engage(i, bpm); }
        ring[0][rw] = L; ring[1][rw] = R; rw = rw + 1 >= rn ? 0 : rw + 1;
        if (!act && !regrab) return;
        if (--chk <= 0) { chk = 64; act = busy(); bellInc = rootHz * 2.f / sr; combLd = std::max(8, std::min(2000, (int)(sr / (rootHz * 2.f)))); crLv = std::pow(2.f, 11.f - amt[10] * 8.f); crHoldN = 1 + (int)(amt[10] * amt[10] * 40); if (!act) { preE = postE = 0.f; lvG = 1.f; return; } }
        if (regrab) { for (int i = 0; i < 3; i++) if ((regrab >> i) & 1) grab(i, bpm); regrab = 0; }      // pressing A on a latched repeat takes a fresh piece of the music
        for (int i = 0; i < 2; i++) if (((mask >> i) & 1) && div[i] != lastDiv[i]) grab(i, bpm);      // a new length while it is held takes effect straight away
        if (((mask >> 2) & 1) && std::fabs(amt[2] - lastAmt2) > 0.02f) grab(2, bpm);
        const float pre = 0.5f * (L * L + R * R);
        clock += bpm / 60.0 / sr; for (int i = 0; i < N_FX; i++) m[i] += (((mask >> i) & 1) - m[i]) * sm;
        float x[2] = {L, R};
        for (int i = 0; i < 3; i++) if (m[i] > 0.001f) {      // hiccup, rewind and still: play a piece of the recent past in place of the live sound
            Loop& l = lp[i]; float w[2];
            if (i == 2) { int G = l.len, h1 = (l.pos + G / 2) % G; float w0 = 0.5f - 0.5f * std::cos(6.2832f * l.pos / G), w1 = 0.5f - 0.5f * std::cos(6.2832f * h1 / G);
                for (int c = 0; c < 2; c++) w[c] = l.buf[c][l.pos] * w0 + l.buf[c][h1] * w1; }
            else { int idx = i == 0 ? l.pos : l.len - 1 - l.pos; w[0] = l.buf[0][idx]; w[1] = l.buf[1][idx]; }
            if (++l.pos >= l.len) l.pos = 0; for (int c = 0; c < 2; c++) x[c] += (w[c] - x[c]) * m[i] * (i == 2 ? 1.f : amt[i]); }
        if (m[3] > 0.001f || (mask & 8u)) {      // power cut: the tape slows to a stop; letting go snaps back to live
            if (mask & 8u) tapeS = std::max(0.f, tapeS - 1.f / (sr * (0.15f + amt[3] * 1.4f))); else { tapeS = 1.f; tapeR = (float)((rw - 2 + rn) % rn); }
            tapeR += tapeS; if (tapeR >= rn) tapeR -= rn; int i0 = (int)tapeR, i1 = (i0 + 1) % rn; float fr = tapeR - i0;
            for (int c = 0; c < 2; c++) { float w = ring[c][i0] * (1.f - fr) + ring[c][i1] * fr; x[c] += (w - x[c]) * m[3]; } }
        if (m[4] > 0.001f) { float per = kDivBeats[std::min<int>(N_DIV - 1, div[4])]; float ph = (float)std::fmod(clock, (double)per) / per; float tgt = ph < 0.5f ? 1.f : 1.f - amt[4]; gate += (tgt - gate) * 0.02f; for (int c = 0; c < 2; c++) x[c] *= 1.f + m[4] * (gate - 1.f); }
        if (m[5] > 0.001f) { int st = (int)(clock / 0.25) & 7; float tgt = ((0x49 >> st) & 1) ? 1.f : 1.f - 0.96f * amt[5]; door += (tgt - door) * 0.03f; for (int c = 0; c < 2; c++) x[c] *= 1.f + m[5] * (door - 1.f); }
        if (m[6] > 0.001f || dubTail > 0) { dub.fb = 0.68f; float wl, wr; int d = std::max(100, std::min(dub.n - 2, divSamples(6, bpm))); dub.run(x[0] * m[6], x[1] * m[6], d, wl, wr); x[0] += wl * 0.8f * amt[6]; x[1] += wr * 0.8f * amt[6]; if (!(mask & 64u) && dubTail > 0) { if (--dubTail == 0) dub.clear(); } }
        if (m[7] > 0.001f || canTail > 0) { can.fb = 0.55f; float wl, wr; int d = std::max(100, std::min(can.n - 2, divSamples(7, bpm))); can.run(x[0] * m[7], x[1] * m[7], d, wl, wr); x[0] += wl * 0.7f * amt[7]; x[1] += wr * 0.7f * amt[7]; if (!(mask & 128u) && canTail > 0) { if (--canTail == 0) can.clear(); } }
        { float tgt = (mask & 256u) ? 18000.f * std::pow(0.006667f, amt[8]) : 18000.f; fogF += (tgt - fogF) * 0.0005f;      // fog: a low-pass that closes in
          if (fogF < 17000.f) { float a = 1.f - std::exp(-6.2832f * fogF / sr); for (int c = 0; c < 2; c++) { fog[c][0] += (x[c] - fog[c][0]) * a; fog[c][1] += (fog[c][0] - fog[c][1]) * a; x[c] = fog[c][1]; } } }
        if (m[9] > 0.001f) { float dr = 1.f + amt[9] * 18.f, mk = std::min(1.f, amt[9] * 8.f) * m[9], gn = 1.f / std::pow(dr, 0.35f); for (int c = 0; c < 2; c++) x[c] += (std::tanh(x[c] * dr) * gn - x[c]) * mk; }
        if (m[10] > 0.001f) { int hold = crHoldN; float lv = crLv; if (++crCnt >= hold) { crCnt = 0; for (int c = 0; c < 2; c++) crHold[c] = std::round(x[c] * lv) / lv; } for (int c = 0; c < 2; c++) x[c] += (crHold[c] - x[c]) * m[10] * std::min(1.f, amt[10] * 6.f); }
        if (m[11] > 0.001f) { hzPh += (0.5f + 5.f * amt[11]) / sr; if (hzPh >= 1.f) hzPh -= 1.f; float dl = (0.002f + 0.006f * std::max(0.2f, amt[11])) * sr * (0.5f + 0.5f * std::sin(6.2832f * hzPh)) + 2.f; int w = hzW; for (int c = 0; c < 2; c++) { float rp = (float)w - dl; if (rp < 0) rp += 4096.f; int i0 = (int)rp & 4095, i1 = (i0 + 1) & 4095; float fr = rp - std::floor(rp), d = hz[c][i0] * (1.f - fr) + hz[c][i1] * fr; hz[c][w] = x[c] + d * 0.45f; x[c] += ((x[c] + d) * 0.5f - x[c]) * m[11] * std::min(1.f, amt[11] * 6.f); } hzW = (hzW + 1) & 4095; }
        if (m[12] > 0.001f) { ringPh += bellInc; if (ringPh >= 1.f) ringPh -= 1.f; float cr = std::sin(6.2832f * ringPh); for (int c = 0; c < 2; c++) x[c] += (x[c] * cr - x[c]) * m[12] * 0.9f * amt[12]; }
        if (m[13] > 0.001f || combTail > 0) { if (!(mask & 8192u)) --combTail; int Ld = combLd; for (int c = 0; c < 2; c++) { int rp = (combW - Ld + 2048) & 2047; float cv = comb[c][rp]; comb[c][combW] = x[c] * m[13] + cv * 0.88f; x[c] += cv * 0.5f * m[13] * amt[13]; } combW = (combW + 1) & 2047; }
        if (m[14] > 0.001f || revTail > 0) { float wl = rev.run(0, x[0] * 0.6f * m[14]), wr = rev.run(1, x[1] * 0.6f * m[14]); x[0] += wl * 0.9f * amt[14]; x[1] += wr * 0.9f * amt[14]; if (!(mask & 16384u) && revTail > 0) --revTail; }
        if (m[15] > 0.001f) { float pk = std::max(std::fabs(x[0]), std::fabs(x[1])); prEnv += (pk - prEnv) * (pk > prEnv ? 0.02f : 0.0006f); float thr = 0.5f - 0.38f * std::max(0.2f, amt[15]), g = prEnv > thr ? thr / prEnv : 1.f, mk = 1.f + (1.f - thr) * 0.8f; for (int c = 0; c < 2; c++) x[c] += (x[c] * g * mk - x[c]) * m[15] * std::min(1.f, amt[15] * 6.f); }
        { float post = 0.5f * (x[0] * x[0] + x[1] * x[1]); preE += (pre - preE) * kE; postE += (post - postE) * kE;      // keep the glitched sound from getting much louder than the plain mix, however many pads are down
          float tg = preE > 1e-5f ? std::min(1.f, std::sqrt(1.4f * preE / (postE + 1e-12f))) : 1.f; lvG += (tg - lvG) * (tg < lvG ? 0.01f : 0.0008f); x[0] *= lvG; x[1] *= lvG; }
        L = x[0]; R = x[1];
    }
};

// one cycle of an FM operator wave: x in radians (any size). SW2..SW6 are a sine with more and more harmonics stacked on.
static inline float fmWave(int shape, float x, float rnd) {
    float c = x * 0.15915494f; c -= std::floor(c);
    switch (shape) {
        case 0: return fsinCycles(c);
        case 1: case 2: case 3: case 4: case 5: { int n = shape + 1; float sum = 0, norm = 0; for (int k = 1; k <= n; k++) { float q = c * k; sum += fsinCycles(q - std::floor(q)) / (float)k; norm += 1.f / (float)k; } return sum / norm * 1.15f; }
        case 6: return 2.f * c - 1.f;
        case 7: return c < 0.5f ? 1.f : -1.f;
        case 8: return c < 0.25f ? 1.f : -1.f;
        case 9: { float t = 4.f * std::fabs(c - 0.5f) - 1.f; return t + 0.18f * fsinCycles(c * 3.f - std::floor(c * 3.f)) - 0.1f * t * t * t; }
        case 10: return rnd * 2.f - 1.f;
        default: return 4.f * std::fabs(c - 0.5f) - 1.f;
    }
}
struct Engine {
    float sr = 44100.f;
    Floor floors[MAX_FLOORS]; int nFloors = 1;
    Instrument bank[N_BANK], scratch;      // scratch: a sound that is only being heard (the next building's, before it is placed)
    std::vector<Sample> samples; std::unordered_map<std::string, int> sampleIdx; size_t loadedFloats = 0; static constexpr size_t SAMPLE_BUDGET = 50000000;      // about 200 MB of audio may be held at once
    bool playing = false; float bpm = 96.f; int root = 0, scale = 0;
    bool resetPhase = false;
    float retRev = 0.8f, retDly = 0.8f, retCho = 0.8f;      // (Orca handheld) the master returns: how loud all the reverb, all the delay and all the chorus come back into the mix (0.8 = as set on the sounds)
    float masterLevel = 0.56f, reverbLevel = 0.6f, delayLevel = 0.5f; int delayDiv = 3;      // delay time in 16th steps
    long step = 0; double stepPos = 0;
    Voice voices[28]; uint32_t ageCtr = 0, rng = 12345; float forceHz = 0.f; int lastVoiceIdx = -1; int heldIdx[128]; uint32_t heldAge[128];      // forceHz: play this exact pitch (MIDI); held notes remember their voice so letting go ends them
    uint64_t droneStarvedSamples = 0;
    DroneState drones[3];        // at most three stretched voices at once (each one runs FFTs)
    // the stretch engine's FFT work happens on a helper thread so the audio callback never has to wait for it
    bool asyncDrone = false; std::atomic<bool> workerStop{false}; std::thread worker;
    void startWorker() {
        if (worker.joinable()) return; asyncDrone = true; workerStop = false;
        worker = std::thread([this] {
            flushDenormals();
            while (!workerStop.load()) {
                bool did = false;
                for (auto& d : drones) if (d.state.load(std::memory_order_acquire) == 1) {
                    if (d.jsample >= 0 && d.jsample < (int)samples.size()) droneCompute(d, d.jin, samples[d.jsample], d.jrate, d.bufL[1 - d.cur], d.bufR[1 - d.cur]);
                    d.state.store(2, std::memory_order_release); did = true;
                }
                if (!did) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
    }
    void stopWorker() { workerStop = true; if (worker.joinable()) worker.join(); asyncDrone = false; }
    ~Engine() { stopWorker(); stopLoader(); }
    static constexpr int N_RVU = 4, N_DLU = 16;      // at most 4 different reverb settings and 16 separate delays sound at once
    struct RevUnit { Reverb r;StereoCuts cuts;int owner=-1;float lowCut=0,highCut=1;int type = -1, size = -1, decay = -1; uint64_t lastUse = 0; bool active = false; };
    struct DlyUnit { Delay d; int slot = -1; uint64_t lastUse = 0; };
    RevUnit rvu[N_RVU]; DlyUnit dlu[N_DLU]; Chorus cho; int nRvuActive = 0, nDluActive = 0;
    void assignFx(Voice& v) {      // finds the reverb that matches this sound's settings (or a free one, or the nearest) and gives it its own delay line
        const Instrument& in = v.in; uint64_t now = frameCounter; uint64_t tail = (uint64_t)(sr * 9.f); v.rvu = -1; v.dlu = -1;
        if (in.revSend > 0.004f) {
            int ty = std::min<int>(3, in.revType), sz = std::max(0, std::min(7, (int)(in.revSize * 7.99f))), dc = std::max(0, std::min(7, (int)(in.revDecay * 7.99f))), best = -1;
            for (int u = 0; u < N_RVU; u++) if (rvu[u].active && rvu[u].type == ty && rvu[u].size == sz && rvu[u].decay == dc && std::fabs(rvu[u].lowCut-in.revLowCut)<.0001f && std::fabs(rvu[u].highCut-in.revHighCut)<.0001f) { best = u; if(rvu[u].owner!=v.slot)rvu[u].owner=-1; break; }
            if (best < 0) for (int u = 0; u < N_RVU; u++) if (!rvu[u].active || now - rvu[u].lastUse > tail) { best = u; rvu[u].r.configure(ty, sz, dc, sr); rvu[u].type = ty; rvu[u].size = sz; rvu[u].decay = dc; rvu[u].active = true;rvu[u].owner=v.slot;rvu[u].lowCut=in.revLowCut;rvu[u].highCut=in.revHighCut;rvu[u].cuts.clear();rvu[u].cuts.configure(in.revLowCut,in.revHighCut,sr); break; }
            if (best < 0) { int bd = 1 << 30; for (int u = 0; u < N_RVU; u++) { int d = std::abs(rvu[u].type - ty) * 10 + std::abs(rvu[u].size - sz) + std::abs(rvu[u].decay - dc); if (d < bd) { bd = d; best = u; } } }
            rvu[best].lastUse = now; v.rvu = best;
        }
        if (in.dlySend > 0.004f) {
            int u = -1; for (int k = 0; k < N_DLU; k++) if (dlu[k].slot == v.slot) { u = k; break; }
            if (u < 0) for (int k = 0; k < N_DLU; k++) if (dlu[k].slot < 0 || now - dlu[k].lastUse > tail + (uint64_t)(sr * 4.f)) { u = k; dlu[k].d.clear(); dlu[k].slot = v.slot; break; }
            if (u >= 0) { dlu[u].lastUse = now; v.dlu = u; }
        }
    }
    std::function<void(float*, float*, int)> busFx;      // (Orca handheld) an effect for the one floor that has its own bus: it processes that floor's sound in place, a block at a time
    float lastTrigger[MAX_FLOORS] = {}; int trigCount[MAX_FLOORS] = {};
    std::vector<Link> links;
    std::vector<SongRow> song; bool songOn = false; int songPos = 0, stepInRow = 0;
    // timeline for the screen: snapshots stamped with the exact audio frame, plus a clock so the screen can work out which frame is being HEARD right now
    static constexpr int RING = 64; VisSnap ring[RING]; uint32_t ringSeq[RING] = {}; std::atomic<uint32_t> ringHead{0};
    uint8_t tickTn[MAX_FLOORS] = {}, tickTx[MAX_FLOORS][6] = {}, tickTy[MAX_FLOORS][6] = {};
    uint64_t frameCounter = 0; std::atomic<uint64_t> cbFrames{0}; std::atomic<int64_t> cbNs{0};
    double profSec[N_ENGINE+1] = {}; int profNotes[N_ENGINE] = {}; long profBuffers = 0;      // seconds spent per engine (0-4) and in effects (5); notes counted per buffer
    static int64_t nowNs() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
    void pushSnap(int prevTrig[]) {
        uint32_t h = ringHead.load(std::memory_order_relaxed); int idx = h % RING;
        __atomic_fetch_add(&ringSeq[idx], 1u, __ATOMIC_ACQ_REL);
        VisSnap& sn = ring[idx]; sn.at = frameCounter;
        for (int f = 0; f < nFloors; f++) { int n = (int)std::min<size_t>(48, floors[f].pulses.size()); sn.n[f] = (uint8_t)n; for (int i = 0; i < n; i++) sn.p[f][i] = floors[f].pulses[i]; sn.trig[f] = (uint8_t)std::min(255, trigCount[f] - prevTrig[f]); sn.tn[f] = tickTn[f]; for (int k = 0; k < tickTn[f] && k < 6; k++) { sn.tx[f][k] = tickTx[f][k]; sn.ty[f][k] = tickTy[f][k]; } }
        __atomic_fetch_add(&ringSeq[idx], 1u, __ATOMIC_ACQ_REL); ringHead.store(h + 1, std::memory_order_release);
    }
    // the newest snapshot that belongs to a frame at or before `played`; false if there is none yet
    bool fetchSnap(uint64_t played, VisSnap& out) const {
        uint32_t h = ringHead.load(std::memory_order_acquire);
        for (uint32_t k = 0; k < (uint32_t)RING && k < h; k++) {
            int idx = (h - 1 - k) % RING;
            for (int tries = 0; tries < 3; tries++) {
                uint32_t s1 = __atomic_load_n(&ringSeq[idx], __ATOMIC_ACQUIRE); if (s1 & 1u) continue;
                if (ring[idx].at > played) break;
                out = ring[idx]; if (s1 == __atomic_load_n(&ringSeq[idx], __ATOMIC_ACQUIRE)) return true;
            }
            if (ring[idx].at <= played) continue;
        }
        return false;
    }
    bool floorActive(int f) const { return !songOn || song.empty() || ((song[songPos % song.size()].mask >> f) & 1); }
    const Link* linkAt(int f, int x, int y) const { for (auto& l : links) if ((l.f0 == f && l.x0 == x && l.y0 == y) || (l.f1 == f && l.x1 == x && l.y1 == y)) return &l; return nullptr; }
    void removeLinkAt(int f, int x, int y) { links.erase(std::remove_if(links.begin(), links.end(), [&](const Link& l) { return (l.f0 == f && l.x0 == x && l.y0 == y) || (l.f1 == f && l.x1 == x && l.y1 == y); }), links.end()); }

    static constexpr int NSCALES = 6;
    static inline const int kScaleLen[NSCALES] = {5, 7, 7, 5, 7, 12};
    static inline const int kScaleNotes[NSCALES][12] = {{0, 3, 5, 7, 10}, {0, 2, 3, 5, 7, 8, 10}, {0, 2, 4, 5, 7, 9, 11}, {0, 2, 4, 7, 9}, {0, 2, 3, 5, 7, 9, 10}, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}};
    static constexpr const char* kScaleName[NSCALES] = {"MIN PENT", "MINOR", "MAJOR", "MAJ PENT", "DORIAN", "CHROMATIC"};
    static constexpr const char* kKeyName[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

    uint32_t rnd() { rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5; return rng; }
    float rndf() { return (rnd() & 0xFFFFFF) / 16777216.f; }

    // ---- WAV loading (PCM 16/24/32 or float32, any channels -> mono) ----
    struct WavInfo { int fmt = 0, ch = 0, bits = 0, rate = 0; long dataOff = 0; size_t dataLen = 0; };
    static bool wavHeader(FILE* f, WavInfo& w) {      // walks the chunks of a WAV file to find its format and where the audio starts (no audio is read)
        fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET); uint8_t h[12]; if (sz < 44 || fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return false;
        long p = 12; while (p + 8 <= sz) {
            uint8_t ch8[8]; fseek(f, p, SEEK_SET); if (fread(ch8, 1, 8, f) != 8) return false; uint32_t cl; memcpy(&cl, ch8 + 4, 4);
            if (!memcmp(ch8, "fmt ", 4)) { uint8_t b[40] = {0}; fread(b, 1, std::min<uint32_t>(cl, 40), f); uint16_t a, c, bb; uint32_t r; memcpy(&a, b, 2); memcpy(&c, b + 2, 2); memcpy(&r, b + 4, 4); memcpy(&bb, b + 14, 2); w.fmt = a; w.ch = c; w.rate = (int)r; w.bits = bb; if (w.fmt == 0xFFFE && cl >= 26) { uint16_t sub; memcpy(&sub, b + 24, 2); w.fmt = sub; } }
            else if (!memcmp(ch8, "data", 4)) { w.dataOff = p + 8; w.dataLen = std::min<size_t>(cl, (size_t)(sz - w.dataOff)); break; }
            p += 8 + (long)cl + (cl & 1);
        }
        int bps = w.bits / 8; return w.dataOff && w.ch >= 1 && w.ch <= 8 && w.rate >= 8000 && bps >= 2 && bps <= 4;
    }
    long wavFrames(const std::string& path) { FILE* f = fopen(path.c_str(), "rb"); if (!f) return -1; WavInfo w; bool ok = wavHeader(f, w); fclose(f); return ok ? (long)(w.dataLen / ((w.bits / 8) * w.ch)) : -1; }
    // reads a WAV into one mono channel of floats, in small pieces so the file itself is never held whole; at most maxFrames frames (the start) are kept
    bool loadWav(const std::string& path, Sample& out, size_t maxFrames = 25000000) {
        FILE* f = fopen(path.c_str(), "rb"); if (!f) return false; WavInfo w; if (!wavHeader(f, w)) { fclose(f); return false; }
        int bps = w.bits / 8, ch = w.ch; size_t frames = std::min(w.dataLen / (bps * ch), maxFrames); out.d.assign(frames, 0.f); out.sr = (float)w.rate; fseek(f, w.dataOff, SEEK_SET);
        std::vector<uint8_t> blk((size_t)16384 * bps * ch); size_t done = 0;
        while (done < frames) {
            size_t n = std::min<size_t>(16384, frames - done); if (fread(blk.data(), (size_t)bps * ch, n, f) != n) break;
            for (size_t i = 0; i < n; i++) { float acc = 0;
                for (int c = 0; c < ch; c++) { const uint8_t* q = &blk[(i * ch + c) * bps]; float v;
                    if (w.fmt == 3 && bps == 4) { float x; memcpy(&x, q, 4); v = x; }
                    else if (bps == 2) { int16_t x; memcpy(&x, q, 2); v = x / 32768.f; }
                    else if (bps == 3) { int32_t x = (q[0] << 8) | (q[1] << 16) | ((int32_t)q[2] << 24); v = x / 2147483648.f; }
                    else { int32_t x; memcpy(&x, q, 4); v = x / 2147483648.f; }
                    acc += v; }
                out.d[done + i] = acc / ch; }
            done += n;
        }
        fclose(f); out.d.resize(done); return done > 0;
    }
    // every .wav in the samples folder and its sub-folders (two levels deep); a sample's name is its path inside the folder, so a song finds it again by name
    void scanDir(const std::string& base, const std::string& rel, int depth, std::vector<std::string>& out) {
        std::string here = rel.empty() ? base : base + "/" + rel; DIR* d = opendir(here.c_str()); if (!d) return;
        std::vector<std::string> names; while (dirent* e = readdir(d)) names.push_back(e->d_name); closedir(d); std::sort(names.begin(), names.end());
        for (auto& n : names) {
            if (n.empty() || n[0] == '.' || out.size() >= 40000) continue; std::string r = rel.empty() ? n : rel + "/" + n; struct stat st; if (stat((base + "/" + r).c_str(), &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) { if (depth < 5) scanDir(base, r, depth + 1, out); }
            else if (n.size() > 4 && (n.substr(n.size() - 4) == ".wav" || n.substr(n.size() - 4) == ".WAV")) out.push_back(r);
        }
    }
    static std::string sampleKey(const std::string& n) {      // what a song remembers: the name itself, or (for very long names) its start plus a short fingerprint
        if (n.size() <= 94) return n; uint32_t h = 2166136261u; for (unsigned char c : n) { h ^= c; h *= 16777619u; } char t[16]; snprintf(t, sizeof t, "~%08x", h); return n.substr(0, 80) + t;
    }
    void loadSamples(const std::string& dir) {      // list every file now (names only); the audio of each is read the first time it is needed
        samples.clear(); sampleIdx.clear(); loadedFloats = 0; std::vector<std::string> names; scanDir(dir, "", 0, names); samples.reserve(names.size() + 600); sampleDir = dir;      // never grows again, so the audio threads can keep pointers into it
        for (auto& n : names) { Sample sm; sm.path = dir + "/" + n; sm.name = n.substr(0, n.size() - 4); struct stat st; sm.bytes = stat(sm.path.c_str(), &st) == 0 ? (long)st.st_size : 0; sampleIdx[sampleKey(sm.name)] = (int)samples.size(); samples.push_back(std::move(sm)); }
    }
    std::string sampleDir;
    int addSample(const std::string& rel) {      // a new file made while running (a recording): joins the list without moving the others (the list never grows past its reserve)
        if (samples.size() >= samples.capacity()) return -1; Sample sm; sm.path = sampleDir + "/" + rel + ".wav"; sm.name = rel; struct stat st; sm.bytes = stat(sm.path.c_str(), &st) == 0 ? (long)st.st_size : 0;
        sampleIdx[sampleKey(rel)] = (int)samples.size(); samples.push_back(std::move(sm)); return (int)samples.size() - 1;
    }
    // ---- keeping samples in memory: files are read in the background, and ones nothing is using are released when room is needed ----
    static constexpr size_t FILE_CAP = 25000000;      // the most that is kept of one file (about 8 minutes at 48 kHz)
    int loadsPending = 0; size_t reservedFloats = 0; uint64_t loadClock = 0; std::string loadErr; bool asyncLoads = false;
    std::mutex lq; std::condition_variable lcv; std::deque<int> lqueue; struct Done { int idx; std::vector<float> d; float sr; bool ok; }; std::vector<Done> ldone; std::thread loaderTh; std::atomic<bool> loaderRun{false};
    bool samplePinned(int i) const {      // a file that a sound you have, or a note still playing, depends on
        for (int b = 0; b < N_BANK; b++) { const Instrument& in = bank[b]; if (in.used && (in.engine == E_SAMPLER || in.engine == E_DRONE || in.engine == E_DRUM) && sampleIndex(in) == i) return true; }
        for (auto& v : voices) if (v.on && v.sample == i) return true;
        for (auto& d : drones) if (d.used && d.jsample == i) return true;
        return false;
    }
    void unloadSample(int i) { Sample& sm = samples[i]; if (!sm.loaded.load()) return; sm.loaded.store(false, std::memory_order_release); loadedFloats -= std::min(loadedFloats, sm.d.size()); std::vector<float>().swap(sm.d); }
    bool makeRoom(size_t need) {      // releases the oldest unused files until `need` more floats fit
        while (loadedFloats + reservedFloats + need > SAMPLE_BUDGET) { int best = -1; for (int i = 0; i < (int)samples.size(); i++) if (samples[i].loaded.load() && !samplePinned(i) && (best < 0 || samples[i].stamp < samples[best].stamp)) best = i; if (best < 0) return false; unloadSample(best); }
        return true;
    }
    void publish(int i, std::vector<float>& d, float sr, bool ok) {      // a finished read becomes a usable sample (interface thread, audio held still)
        Sample& sm = samples[i]; reservedFloats -= std::min(reservedFloats, sm.resv); sm.resv = 0; sm.loading.store(false); loadsPending = std::max(0, loadsPending - 1);
        if (!ok || d.empty()) { loadErr = "COULD NOT READ THAT FILE"; return; } loadedFloats += d.size(); sm.sr = sr; sm.d = std::move(d); sm.stamp = ++loadClock; sm.loaded.store(true, std::memory_order_release);
    }
    bool requestLoad(int i) {      // asks for a file to be in memory; false (with loadErr saying why) if that cannot be done
        if (i < 0 || i >= (int)samples.size()) return false; Sample& sm = samples[i]; sm.stamp = ++loadClock; if (sm.loaded.load() || sm.loading.load()) return true;
        long fr = wavFrames(sm.path); if (fr <= 0) { loadErr = "COULD NOT READ THAT FILE"; return false; } sm.total = (size_t)fr; size_t need = std::min<size_t>((size_t)fr, FILE_CAP);
        if (!makeRoom(need)) { loadErr = "MEMORY IS FULL OF SOUNDS YOU ARE USING"; return false; }
        sm.resv = need; reservedFloats += need; sm.loading.store(true); loadsPending++;
        if (!asyncLoads) { Sample tmp; bool ok = loadWav(sm.path, tmp); normalise(tmp.d); publish(i, tmp.d, tmp.sr, ok); return ok; }
        { std::lock_guard<std::mutex> g(lq); lqueue.push_back(i); } lcv.notify_one(); return true;
    }
    static void normalise(std::vector<float>& d) { float pk = 0; for (float x : d) pk = std::max(pk, std::fabs(x)); if (pk > 0.001f) { float g = 0.9f / pk; for (float& x : d) x *= g; } }      // playback gain only; the file on the card is never touched
    void startLoader() {
        if (loaderRun) return; asyncLoads = true; loaderRun = true;
        loaderTh = std::thread([this] { while (loaderRun) { int i = -1; { std::unique_lock<std::mutex> g(lq); lcv.wait_for(g, std::chrono::milliseconds(200), [&] { return !lqueue.empty() || !loaderRun; }); if (!lqueue.empty()) { i = lqueue.front(); lqueue.pop_front(); } }
            if (i < 0) continue; Sample tmp; bool ok = loadWav(samples[i].path, tmp); if (ok) normalise(tmp.d); std::lock_guard<std::mutex> g(lq); Done d; d.idx = i; d.d = std::move(tmp.d); d.sr = tmp.sr; d.ok = ok; ldone.push_back(std::move(d)); } });
    }
    void stopLoader() { loaderRun = false; lcv.notify_all(); if (loaderTh.joinable()) loaderTh.join(); }
    int pumpLoads() {      // call often, with the audio held still: finished reads become samples; returns how many arrived
        std::vector<Done> got; { std::lock_guard<std::mutex> g(lq); got.swap(ldone); } for (auto& d : got) publish(d.idx, d.d, d.sr, d.ok); return (int)got.size();
    }
    bool ensureLoaded(int i) {      // the same thing, waiting until it is in memory (used by tests and the recorder)
        if (!requestLoad(i)) return false; if (samples[i].loaded.load()) return true; for (int k = 0; k < 6000 && !samples[i].loaded.load(); k++) { pumpLoads(); std::this_thread::sleep_for(std::chrono::milliseconds(5)); } return samples[i].loaded.load();
    }
    bool sampleReady(int i) const { return i >= 0 && i < (int)samples.size() && samples[i].loaded.load(std::memory_order_acquire); }
    int sampleIndex(const Instrument& in) const {      // which loaded file this instrument means; empty or missing selections never fall back to a library file
        if (samples.empty() || !in.sample[0]) return -1;
        auto it = sampleIdx.find(in.sample); return it == sampleIdx.end() ? -1 : it->second;
    }

    void defaults() {
        auto set = [&](int i, const char* nm, int eng, std::initializer_list<float> p) { Instrument& in = bank[i]; in = Instrument(); in.engine = eng; snprintf(in.name, sizeof in.name, "%s", nm); int k = 0; for (float v : p) if (k < 8) in.p[k++] = v; };
        set(0, "PLUCK", E_MACRO, {0.34375f, 0.45f, 0.4f, 0.1f, 0.15f, 0.1f, 0.f, 0.5f}); bank[0].dec = 0.18f; bank[0].sus = 0.f; bank[0].cutoff = 0.7f; bank[0].atk = 0.f; bank[0].rel = 0.15f; bank[0].filterEnv=.5f;
        set(1, "PAD", E_HYPER, {0.21875f, 0.35f, 0.7f, 0.6f, 0.2f, 0.3f, 0.2f, 0.f}); bank[1].atk = 0.35f; bank[1].rel = 0.5f; bank[1].cutoff = 0.5f; bank[1].revSend = 0.5f; bank[1].mod[0] = {1, 0, 0.2f}; bank[1].lfo1 = 0.1f;
        set(2, "BELL", E_FM, {0.0625f, 0.55f, 0.75f, 0.9f, 0.5f, 0.1f, 0.f, 0.f}); bank[2].dec = 0.5f; bank[2].sus = 0.f; bank[2].rel = 0.5f; bank[2].revSend = 0.4f; bank[2].atk = 0.f;
        set(3, "BASS", E_MACRO, {0.21875f, 0.5f, 0.5f, 0.f, 0.5f, 0.35f, 0.f, 0.25f}); bank[3].dec = 0.25f; bank[3].sus = 0.5f; bank[3].cutoff = 0.4f; bank[3].revSend = 0.05f; bank[3].filterEnv=.5f;
        set(4, "STRINGS", E_HYPER, {0.03125f, 0.5f, 0.9f, 0.8f, 0.f, 0.f, 0.f, 0.f}); bank[4].atk = 0.5f; bank[4].rel = 0.6f; bank[4].cutoff = 0.6f; bank[4].revSend = 0.45f;
        set(5, "GLASS", E_MACRO, {0.46875f, 0.5f, 0.6f, 0.05f, 0.f, 0.f, 0.f, 0.75f}); bank[5].dec = 0.4f; bank[5].sus = 0.f; bank[5].atk = 0.f; bank[5].revSend = 0.4f;
        set(6, "FMBASS", E_FM, {0.0625f, 0.15f, 0.1f, 0.25f, 0.55f, 0.15f, 0.f, 0.25f}); bank[6].dec = 0.2f; bank[6].sus = 0.4f; bank[6].atk = 0.f; bank[6].revSend = 0.f;
        set(7, "SAMPLE", E_SAMPLER, {0.f, 0.f, 1.f, 0.5f, 0.f, 0.f, 0.f, 0.f}); bank[7].atk = 0.f; bank[7].sus = 1.f; bank[7].rel = 0.2f;
        set(8, "DRONE", E_DRONE, {0.95f, 0.1f, 0.62f, 0.35f, 0.7f, 0.25f, 0.8f, 0.2f}); bank[8].atk = 0.55f; bank[8].sus = 1.f; bank[8].rel = 0.7f; bank[8].revSend = 0.55f; bank[8].level = 0.9f; bank[8].mod[0] = {1, 0, 0.15f}; bank[8].lfo1 = 0.08f;
        set(9, "HAZE", E_DRONE, {0.f, 0.4f, 0.8f, 0.7f, 0.5f, 0.6f, 1.f, 0.5f}); bank[9].atk = 0.7f; bank[9].sus = 1.f; bank[9].rel = 0.8f; bank[9].revSend = 0.6f; bank[9].cutoff = 0.7f;
        bank[1].choSend = 0.4f; bank[4].choSend = 0.5f; bank[8].choSend = 0.25f; bank[9].choSend = 0.3f;      // pads, strings and the stretched sounds start with some chorus
        // pre-mixed: the stock sounds are levelled to sit together (the bass and bell are very strong, the pluck and glass are short and quiet)
        {auto preset=drumPreset(3,1);bank[10]=Instrument();bank[10].engine=E_DRUM;std::copy(preset.p,preset.p+8,bank[10].p);bank[10].drum=preset.drum;bank[10].sus=1;bank[10].atk=0;bank[10].level=.65f;std::strcpy(bank[10].name,"DRUM");}
        bank[0].level = 1.0f; bank[1].level = 0.5f; bank[2].level = 0.4f; bank[3].level = 0.35f; bank[4].level = 0.5f; bank[5].level = 1.0f; bank[6].level = 0.6f;
        for (int i = 11; i < N_TMPL; i++) { bank[i] = bank[i - 10]; snprintf(bank[i].name, sizeof bank[i].name, "%s2", bank[i - 10].name); }
    }

    // ---- presets: ready-made sounds for each engine, loaded into whichever sound you are editing ----
    struct PresetDef { int engine; const char* name; Instrument in; };
    std::vector<PresetDef> presets;
    static float M16(int i) { return (i + 0.5f) / 16.f; }      // a HYPER chord number as the parameter value
    static float HC(int i) { return (i + 0.5f) / (float)N_HCH; }      // a HYPER chord number as the parameter value
    static float MM(int i) { return (i + 0.5f) / (float)N_MACRO; }      // a MACRO shape number as the parameter value      // a MACRO model or HYPER chord number as the parameter value
    static float F8(int i) { return (i + 0.5f) / 8.f; }        // an FM algorithm
    static float RT(int i) { return (i + 0.45f) / 8.99f; }     // an FM ratio, by position in 0.5 1 2 3 4 5 6 7 8
    void buildPresets() {
        presets.clear();
        auto add = [&](int eng, const char* nm, std::initializer_list<float> pv, float cut, float res, int ft, float atk, float dec, float sus, float rel, float lvl, float rv, float dl, float ch, int chord = 0, int msrc = 0, int mdst = 0, float mamt = 0.f) {
            PresetDef d; d.engine = eng; d.name = nm; Instrument& in = d.in; in = Instrument(); in.engine = (uint8_t)eng; snprintf(in.name, sizeof in.name, "%s", nm); int k = 0; for (float v : pv) if (k < 8) in.p[k++] = v;
            in.cutoff = cut; in.res = res; in.ftype = (uint8_t)ft; in.atk = atk; in.dec = dec; in.sus = sus; in.rel = rel; in.level = lvl; in.revSend = rv; in.dlySend = dl; in.choSend = ch; in.chord = (uint8_t)chord; if(msrc==3&&mdst==0)in.filterEnv=mamt;else if (msrc) in.mod[0] = {(uint8_t)msrc, (uint8_t)mdst, mamt}; presets.push_back(d); };
        // ---- AMBIENT: soft, slow, wide (felt pianos, tape strings, dub chords, huge pads); chorus is off in all of them ----
        auto verb = [&](int type, float size, float decay) { Instrument& in = presets.back().in; in.revType = (uint8_t)type; in.revSize = size; in.revDecay = decay; };
        auto dub = [&](int mode, int div, float fb) { Instrument& in = presets.back().in; in.delay.mode = (uint8_t)mode; in.dlyDiv = (uint8_t)div; in.dlyFree = 0; in.dlyFb = fb; };
        // MACRO ambient   (add args: params, cutoff, res, filter, atk, dec, sus, rel, level, reverb, delay, chorus)
        add(E_MACRO, "WARM DRIFT",  {MM(14), 0.6f, 0.25f, 0.35f, 0.25f, 0.f, 0.f, 0.3f}, 0.42f, 0.1f, 0, 0.78f, 0.6f, 1.f, 0.85f, 0.6f, 0.55f, 0.f, 0.f); verb(3, 0.85f, 0.85f);
        add(E_MACRO, "LOW DRONE",   {MM(0), 0.3f, 0.5f, 0.3f, 0.55f, 0.f, 0.03f, 0.05f}, 0.28f, 0.12f, 0, 0.9f, 0.6f, 1.f, 0.9f, 0.6f, 0.5f, 0.f, 0.f); verb(1, 0.8f, 0.8f);
        add(E_MACRO, "TRIP BASS",   {MM(8), 0.3f, 0.5f, 0.f, 0.6f, 0.12f, 0.f, 0.05f}, 0.3f, 0.12f, 0, 0.01f, 0.5f, 0.7f, 0.35f, 0.7f, 0.05f, 0.f, 0.f);
        add(E_MACRO, "HARMONIUM",   {MM(9), 0.5f, 0.5f, 0.22f, 0.15f, 0.08f, 0.02f, 0.3f}, 0.55f, 0.1f, 0, 0.3f, 0.5f, 1.f, 0.55f, 0.55f, 0.4f, 0.f, 0.f); verb(1, 0.6f, 0.65f);
        add(E_MACRO, "CHOIR AAH",   {MM(4), 0.5f, 0.35f, 0.3f, 0.1f, 0.f, 0.05f, 0.3f}, 0.7f, 0.1f, 0, 0.78f, 0.6f, 1.f, 0.82f, 0.55f, 0.6f, 0.f, 0.f); verb(3, 0.8f, 0.8f);
        add(E_MACRO, "PLUCK DRIP",  {MM(5), 0.5f, 0.5f, 0.2f, 0.f, 0.05f, 0.f, 0.3f}, 0.6f, 0.12f, 0, 0.f, 0.35f, 0.f, 0.5f, 0.6f, 0.4f, 0.45f, 0.f); verb(2, 0.6f, 0.65f); dub(2, 9, 0.5f);
        add(E_MACRO, "SOFT SINE",   {MM(8), 0.5f, 0.5f, 0.05f, 0.f, 0.f, 0.f, 0.3f}, 0.6f, 0.05f, 0, 0.3f, 0.5f, 1.f, 0.6f, 0.7f, 0.45f, 0.1f, 0.f); verb(1, 0.7f, 0.7f);
        add(E_MACRO, "NIGHT SWELL", {MM(1), 0.3f, 0.3f, 0.3f, 0.3f, 0.f, 0.05f, 0.1f}, 0.35f, 0.15f, 0, 0.92f, 0.6f, 1.f, 0.92f, 0.4f, 0.6f, 0.f, 0.f); verb(3, 0.9f, 0.9f);
        // FM ambient
        add(E_FM, "FELT PIANO",  {F8(0), RT(1), RT(2), RT(4), 0.12f, 0.1f, 0.12f, 0.03f}, 0.6f, 0.08f, 0, 0.f, 0.7f, 0.12f, 0.7f, 0.5f, 0.45f, 0.f, 0.f, 0, 3, 0, 0.35f); verb(1, 0.7f, 0.7f);
        add(E_FM, "SOFT KEYS",   {F8(4), RT(2), RT(1), RT(5), 0.16f, 0.1f, 0.15f, 0.f}, 0.62f, 0.08f, 0, 0.f, 0.6f, 0.15f, 0.65f, 0.6f, 0.45f, 0.f, 0.f); verb(1, 0.65f, 0.7f);
        add(E_FM, "MUSIC BOX",   {F8(1), RT(4), RT(5), RT(1), 0.18f, 0.1f, 0.05f, 0.f}, 0.8f, 0.08f, 0, 0.f, 0.55f, 0.f, 0.65f, 0.5f, 0.5f, 0.2f, 0.f); verb(2, 0.7f, 0.75f); dub(2, 9, 0.45f);
        add(E_FM, "DUB RHODES",  {F8(0), RT(1), RT(2), RT(4), 0.22f, 0.18f, 0.3f, 0.08f}, 0.55f, 0.1f, 0, 0.f, 0.6f, 0.25f, 0.6f, 0.6f, 0.4f, 0.5f, 0.f, 0, 3, 0, 0.3f); verb(1, 0.7f, 0.7f); dub(2, 9, 0.6f);
        add(E_FM, "GLASS HARM",  {F8(0), RT(1), RT(3), RT(1), 0.1f, 0.05f, 0.f, 0.f}, 0.85f, 0.08f, 0, 0.55f, 0.6f, 1.f, 0.8f, 0.5f, 0.6f, 0.f, 0.f); verb(3, 0.85f, 0.85f);
        add(E_FM, "SOFT BELL",   {F8(0), RT(4), RT(1), RT(3), 0.22f, 0.1f, 0.08f, 0.f}, 0.8f, 0.08f, 0, 0.f, 0.6f, 0.f, 0.8f, 0.5f, 0.55f, 0.1f, 0.f); verb(3, 0.85f, 0.85f);
        add(E_FM, "SLOW ORGAN",  {F8(3), RT(1), RT(2), RT(3), 0.08f, 0.08f, 0.05f, 0.f}, 0.6f, 0.08f, 0, 0.45f, 0.5f, 1.f, 0.7f, 0.5f, 0.45f, 0.f, 0.f); verb(1, 0.7f, 0.7f);
        // HYPER ambient
        add(E_HYPER, "TAPE STRINGS", {HC(0), 0.45f, 0.9f, 0.8f, 0.1f, 0.3f, 0.f, 0.05f}, 0.5f, 0.1f, 0, 0.72f, 0.6f, 1.f, 0.8f, 0.5f, 0.55f, 0.f, 0.f); verb(1, 0.8f, 0.8f);
        add(E_HYPER, "MASSIVE DUB",  {HC(5), 0.25f, 0.6f, 0.6f, 0.3f, 0.3f, 0.3f, 0.f}, 0.38f, 0.2f, 0, 0.1f, 0.6f, 0.5f, 0.5f, 0.55f, 0.35f, 0.6f, 0.f); verb(1, 0.75f, 0.75f); dub(2, 9, 0.55f);
        add(E_HYPER, "SHIMMER",      {HC(14), 0.3f, 1.f, 1.f, 0.f, 0.f, 0.f, 0.1f}, 0.8f, 0.1f, 0, 0.85f, 0.6f, 1.f, 0.9f, 0.45f, 0.7f, 0.f, 0.f); verb(3, 0.95f, 0.9f);
        add(E_HYPER, "FROZEN LAKE",  {HC(2), 0.35f, 1.f, 1.f, 0.f, 0.f, 0.f, 0.2f}, 0.55f, 0.1f, 0, 0.95f, 0.6f, 1.f, 0.95f, 0.5f, 0.75f, 0.f, 0.f); verb(3, 0.95f, 0.95f);
        add(E_HYPER, "HAZE PAD",     {HC(7), 0.3f, 0.9f, 0.8f, 0.f, 0.2f, 0.1f, 0.15f}, 0.55f, 0.1f, 0, 0.88f, 0.6f, 1.f, 0.9f, 0.5f, 0.65f, 0.f, 0.f); verb(3, 0.9f, 0.9f);
        add(E_HYPER, "MINOR CLOUD",  {HC(3), 0.3f, 0.8f, 0.7f, 0.1f, 0.2f, 0.2f, 0.f}, 0.45f, 0.12f, 0, 0.8f, 0.6f, 1.f, 0.85f, 0.5f, 0.6f, 0.f, 0.f); verb(1, 0.85f, 0.85f);
        add(E_HYPER, "SLOW SUS",     {HC(8), 0.3f, 0.85f, 0.7f, 0.f, 0.f, 0.f, 0.1f}, 0.5f, 0.1f, 0, 0.82f, 0.6f, 1.f, 0.88f, 0.5f, 0.6f, 0.f, 0.f); verb(3, 0.9f, 0.9f);
        add(E_HYPER, "DEEP CHORD",   {HC(5), 0.2f, 0.5f, 0.5f, 0.2f, 0.4f, 0.5f, 0.f}, 0.3f, 0.15f, 0, 0.4f, 0.6f, 0.9f, 0.7f, 0.55f, 0.5f, 0.25f, 0.f); verb(1, 0.8f, 0.8f); dub(2, 12, 0.5f);
        // MACRO: p = model, timbre, colour, detune, sub, drive, noise, octave (0 = down one, 0.3 = normal, 0.55 = up one)
        add(E_MACRO, "WARM SAW",    {MM(0), 0.5f, 0.5f, 0.3f, 0.1f, 0.1f, 0.f, 0.3f}, 0.55f, 0.15f, 0, 0.02f, 0.5f, 0.7f, 0.3f, 0.7f, 0.2f, 0.f, 0.2f);
        add(E_MACRO, "PULSE LEAD",  {MM(1), 0.45f, 0.5f, 0.15f, 0.f, 0.2f, 0.f, 0.3f}, 0.75f, 0.2f, 0, 0.f, 0.3f, 0.6f, 0.2f, 0.7f, 0.25f, 0.2f, 0.f);
        add(E_MACRO, "FAT BASS",    {MM(0), 0.5f, 0.5f, 0.25f, 0.6f, 0.3f, 0.f, 0.f}, 0.35f, 0.25f, 0, 0.f, 0.3f, 0.6f, 0.15f, 0.55f, 0.05f, 0.f, 0.f, 0, 3, 0, 0.35f);
        add(E_MACRO, "SUB BASS",    {MM(8), 0.95f, 0.5f, 0.f, 0.5f, 0.1f, 0.f, 0.f}, 0.3f, 0.1f, 0, 0.005f, 0.4f, 0.8f, 0.2f, 0.65f, 0.f, 0.f, 0.f);
        add(E_MACRO, "ACID",        {MM(0), 0.5f, 0.5f, 0.05f, 0.f, 0.5f, 0.f, 0.3f}, 0.25f, 0.75f, 0, 0.f, 0.18f, 0.05f, 0.15f, 0.6f, 0.15f, 0.25f, 0.f, 0, 3, 0, 0.55f);
        add(E_MACRO, "ORGAN",       {MM(9), 0.4f, 0.5f, 0.05f, 0.f, 0.f, 0.f, 0.3f}, 0.9f, 0.1f, 0, 0.01f, 0.5f, 1.f, 0.1f, 0.6f, 0.2f, 0.f, 0.3f);
        add(E_MACRO, "SYNC LEAD",   {MM(10), 0.5f, 0.5f, 0.1f, 0.f, 0.2f, 0.f, 0.3f}, 0.8f, 0.2f, 0, 0.f, 0.4f, 0.6f, 0.25f, 0.6f, 0.2f, 0.25f, 0.f, 0, 1, 2, 0.35f);
        add(E_MACRO, "PWM PAD",     {MM(14), 0.8f, 0.2f, 0.3f, 0.2f, 0.f, 0.f, 0.3f}, 0.5f, 0.15f, 0, 0.4f, 0.6f, 1.f, 0.6f, 0.55f, 0.45f, 0.f, 0.5f);
        add(E_MACRO, "WIND",        {MM(12), 0.6f, 0.2f, 0.f, 0.f, 0.f, 0.f, 0.3f}, 0.7f, 0.3f, 0, 0.8f, 1.f, 1.f, 1.f, 0.6f, 0.5f, 0.f, 0.3f);
        add(E_MACRO, "RING BELL",   {MM(11), 0.4f, 0.2f, 0.f, 0.f, 0.f, 0.f, 0.3f}, 0.9f, 0.1f, 0, 0.f, 0.6f, 0.f, 0.5f, 0.55f, 0.4f, 0.1f, 0.f);
        add(E_MACRO, "CRUSHED",     {MM(13), 0.4f, 0.6f, 0.f, 0.f, 0.1f, 0.f, 0.3f}, 0.7f, 0.2f, 0, 0.f, 0.3f, 0.5f, 0.15f, 0.55f, 0.1f, 0.f, 0.f);
        add(E_MACRO, "SAW STAB",    {MM(15), 0.5f, 0.5f, 0.1f, 0.f, 0.15f, 0.f, 0.3f}, 0.65f, 0.2f, 0, 0.f, 0.2f, 0.3f, 0.15f, 0.6f, 0.25f, 0.2f, 0.2f);
        add(E_MACRO, "VOICE",       {MM(4), 0.4f, 0.5f, 0.05f, 0.f, 0.f, 0.f, 0.3f}, 0.9f, 0.1f, 0, 0.1f, 0.5f, 0.8f, 0.4f, 0.6f, 0.4f, 0.f, 0.3f, 0, 1, 1, 0.1f);
        // FM: p = algorithm, ratio 2, ratio 3, ratio 4, index 2, index 3, index 4, feedback
        add(E_FM, "E PIANO",   {F8(0), RT(1), RT(2), RT(4), 0.25f, 0.3f, 0.4f, 0.05f}, 0.95f, 0.1f, 0, 0.f, 0.5f, 0.2f, 0.5f, 0.5f, 0.3f, 0.f, 0.15f);
        add(E_FM, "GLASS BELL",{F8(0), RT(3), RT(4), RT(5), 0.5f, 0.3f, 0.2f, 0.f}, 0.95f, 0.1f, 0, 0.f, 0.55f, 0.f, 0.6f, 0.45f, 0.45f, 0.1f, 0.2f);
        add(E_FM, "TINES",     {F8(4), RT(2), RT(1), RT(5), 0.3f, 0.2f, 0.4f, 0.f}, 0.95f, 0.1f, 0, 0.f, 0.4f, 0.1f, 0.4f, 0.5f, 0.35f, 0.f, 0.1f);
        add(E_FM, "BRASS",     {F8(0), RT(1), RT(1), RT(2), 0.35f, 0.3f, 0.3f, 0.2f}, 0.85f, 0.1f, 0, 0.08f, 0.4f, 0.7f, 0.2f, 0.5f, 0.15f, 0.f, 0.f);
        add(E_FM, "MARIMBA",   {F8(1), RT(4), RT(1), RT(2), 0.3f, 0.2f, 0.f, 0.f}, 0.95f, 0.1f, 0, 0.f, 0.3f, 0.f, 0.3f, 0.55f, 0.2f, 0.f, 0.f);
        add(E_FM, "FM BASS",   {F8(0), RT(1), RT(1), RT(1), 0.55f, 0.15f, 0.f, 0.25f}, 0.8f, 0.1f, 0, 0.f, 0.2f, 0.4f, 0.1f, 0.6f, 0.f, 0.f, 0.f);
        add(E_FM, "ORGAN FM",  {F8(3), RT(2), RT(3), RT(4), 0.1f, 0.1f, 0.1f, 0.f}, 0.95f, 0.1f, 0, 0.01f, 0.5f, 1.f, 0.1f, 0.5f, 0.2f, 0.f, 0.3f);
        add(E_FM, "SPACE",     {F8(5), RT(1), RT(3), RT(2), 0.6f, 0.4f, 0.5f, 0.3f}, 0.8f, 0.1f, 0, 0.4f, 0.6f, 0.8f, 0.7f, 0.45f, 0.5f, 0.3f, 0.4f, 0, 1, 2, 0.4f);
        add(E_FM, "METAL",     {F8(7), RT(5), RT(6), RT(7), 0.5f, 0.6f, 0.5f, 0.4f}, 0.9f, 0.1f, 0, 0.f, 0.4f, 0.2f, 0.4f, 0.4f, 0.2f, 0.f, 0.f);
        // HYPER: p = chord, detune, spread, voices, shape, pwm, sub, noise
        add(E_HYPER, "SUPER PAD",  {HC(0), 0.4f, 0.8f, 1.f, 0.f, 0.3f, 0.2f, 0.f}, 0.5f, 0.1f, 0, 0.4f, 0.5f, 1.f, 0.6f, 0.5f, 0.5f, 0.f, 0.5f);
        add(E_HYPER, "MIN7 PAD",   {HC(5), 0.35f, 0.7f, 0.6f, 0.2f, 0.3f, 0.2f, 0.f}, 0.5f, 0.1f, 0, 0.35f, 0.5f, 1.f, 0.6f, 0.5f, 0.5f, 0.f, 0.45f);
        add(E_HYPER, "SUS STRINGS",{HC(8), 0.3f, 0.9f, 0.8f, 0.f, 0.f, 0.f, 0.f}, 0.6f, 0.1f, 0, 0.5f, 0.5f, 1.f, 0.6f, 0.5f, 0.45f, 0.f, 0.5f);
        add(E_HYPER, "LUSH MAJ7",  {HC(6), 0.3f, 0.8f, 0.8f, 0.1f, 0.2f, 0.f, 0.f}, 0.55f, 0.1f, 0, 0.3f, 0.6f, 0.9f, 0.7f, 0.5f, 0.55f, 0.f, 0.5f);
        add(E_HYPER, "OCTAVES",    {HC(14), 0.2f, 0.6f, 0.6f, 0.f, 0.f, 0.f, 0.f}, 0.7f, 0.1f, 0, 0.1f, 0.5f, 1.f, 0.3f, 0.55f, 0.3f, 0.f, 0.3f);
        add(E_HYPER, "POWER",      {HC(1), 0.2f, 0.5f, 0.5f, 0.7f, 0.5f, 0.f, 0.f}, 0.6f, 0.1f, 0, 0.f, 0.3f, 0.8f, 0.2f, 0.55f, 0.15f, 0.f, 0.f);
        add(E_HYPER, "AIR",        {HC(13), 0.4f, 1.f, 1.f, 0.f, 0.f, 0.f, 0.15f}, 0.8f, 0.1f, 0, 0.7f, 0.6f, 1.f, 0.9f, 0.45f, 0.6f, 0.1f, 0.6f);
        add(E_HYPER, "DARK CHORD", {HC(3), 0.3f, 0.6f, 0.5f, 0.3f, 0.5f, 0.4f, 0.f}, 0.3f, 0.2f, 0, 0.3f, 0.6f, 0.8f, 0.5f, 0.55f, 0.35f, 0.f, 0.3f);
        add(E_HYPER, "DIM SWELL",  {HC(9), 0.35f, 0.9f, 0.8f, 0.1f, 0.f, 0.2f, 0.f}, 0.4f, 0.2f, 0, 0.9f, 0.7f, 1.f, 0.9f, 0.5f, 0.55f, 0.f, 0.55f);
        // SAMPLER: p = file, start, length, tune, loop (0.5 loops), slices, reverse, drive
        add(E_SAMPLER, "ONE SHOT",   {0.f, 0.f, 1.f, 0.5f, 0.f, 0.f, 0.f, 0.f}, 1.f, 0.1f, 0, 0.f, 0.5f, 1.f, 0.2f, 0.7f, 0.2f, 0.f, 0.f);
        add(E_SAMPLER, "LOOPER",     {0.f, 0.f, 1.f, 0.5f, 0.5f, 0.f, 0.f, 0.f}, 1.f, 0.1f, 0, 0.01f, 0.5f, 1.f, 0.3f, 0.7f, 0.3f, 0.f, 0.f);
        add(E_SAMPLER, "SLICES 8",   {0.f, 0.f, 1.f, 0.5f, 0.f, 0.47f, 0.f, 0.f}, 1.f, 0.1f, 0, 0.f, 0.5f, 1.f, 0.15f, 0.7f, 0.2f, 0.15f, 0.f);
        add(E_SAMPLER, "REVERSE",    {0.f, 0.f, 1.f, 0.5f, 0.f, 0.f, 1.f, 0.f}, 1.f, 0.1f, 0, 0.1f, 0.5f, 1.f, 0.3f, 0.7f, 0.4f, 0.f, 0.2f);
        add(E_SAMPLER, "LO-FI",      {0.f, 0.f, 1.f, 0.42f, 0.f, 0.f, 0.f, 0.6f}, 0.6f, 0.2f, 0, 0.f, 0.5f, 1.f, 0.2f, 0.7f, 0.2f, 0.f, 0.f);
        // DRONE (ETHA): p = file, position, stretch, blur, tone, harmonics, spread, wander
        add(E_DRONE, "SOFT STRETCH", {0.f, 0.1f, 0.62f, 0.35f, 0.7f, 0.25f, 0.8f, 0.2f}, 1.f, 0.1f, 0, 0.55f, 0.5f, 1.f, 0.7f, 0.9f, 0.55f, 0.f, 0.25f);
        add(E_DRONE, "DEEP HAZE",    {0.f, 0.4f, 0.8f, 0.7f, 0.4f, 0.6f, 1.f, 0.5f}, 0.7f, 0.1f, 0, 0.7f, 0.5f, 1.f, 0.8f, 0.9f, 0.6f, 0.f, 0.3f);
        add(E_DRONE, "SHIMMER",      {0.f, 0.2f, 0.7f, 0.5f, 0.9f, 0.9f, 0.9f, 0.4f}, 1.f, 0.1f, 0, 0.4f, 0.5f, 1.f, 0.6f, 0.85f, 0.5f, 0.f, 0.4f);
        add(E_DRONE, "SLOW WANDER",  {0.f, 0.3f, 0.9f, 0.6f, 0.5f, 0.4f, 0.7f, 1.f}, 0.9f, 0.1f, 0, 0.8f, 0.5f, 1.f, 0.9f, 0.9f, 0.5f, 0.f, 0.3f);
        for(int index=0;index<N_DRUM_FACTORY;index++){
            PresetDef pd;pd.engine=E_DRUM;pd.name=kDrumFactoryName[index];auto settings=drumFactoryModel(kDrumFactoryModel[index]);pd.in.engine=E_DRUM;std::copy(settings.p,settings.p+8,pd.in.p);pd.in.drum=settings.drum;pd.in.atk=0;pd.in.sus=1;pd.in.level=.65f;presets.push_back(pd);
        }
    }
    int presetCount(int engine) const { int n = 0; for (auto& p : presets) n += p.engine == engine; return n; }
    const PresetDef* presetAt(int engine, int k) const { int n = 0; for (auto& p : presets) if (p.engine == engine) { if (n == k) return &p; n++; } return nullptr; }
    void applyPreset(Instrument& dst, int engine, int k) {      // sets the sound from a preset, keeping what makes it this building's own (its number, place and chosen file)
        const PresetDef* pd = presetAt(engine, k); if (!pd) return; Instrument keep = dst; dst = pd->in; dst.preset = (uint8_t)(k + 1); dst.used = keep.used; dst.tmpl = keep.tmpl; dst.num = keep.num; dst.ownF = keep.ownF; dst.ownX = keep.ownX; dst.ownY = keep.ownY;
        memcpy(dst.name, keep.name, sizeof dst.name); if (engine == E_SAMPLER || engine == E_DRONE || engine == E_DRUM) memcpy(dst.sample, keep.sample, sizeof dst.sample);
    }
    void init(float sampleRate) { sr = sampleRate; for (int i = 0; i < 128; i++) { heldIdx[i] = -1; heldAge[i] = 0; } buildPresets(); fftInit(); sinInit(); drumInit(); for (auto& u : rvu) { u.r.init(sr); u.active = false; } for (auto& u : dlu) { u.d.init(sr); u.slot = -1; } cho.init(sr); fx.init(sr); fxF.init(sr); defaults(); floors[0].colour = 0; }

    int midiOf(int deg, int octave) const {
        int n = kScaleLen[scale]; int oct = (deg >= 0) ? deg / n : -((-deg + n - 1) / n); int idx = deg - oct * n; return 36 + root + 12 * oct + kScaleNotes[scale][idx] + 12 * octave;
    }
    float degreeToHz(int deg, int octave) const {
        int n = kScaleLen[scale]; int oct = (deg >= 0) ? deg / n : -((-deg + n - 1) / n); int idx = deg - oct * n;
        int midi = 36 + root + 12 * oct + kScaleNotes[scale][idx] + 12 * octave;
        return 440.f * std::pow(2.f, (midi - 69) / 12.f);
    }

    // chord shapes as scale-degree steps above the building's note: up to two extra voices (three in all)
    static constexpr int N_CHORD = 10;
    static inline const int kChordOff[N_CHORD][2] = {{0, 0}, {2, 0}, {4, 0}, {2, 4}, {1, 4}, {3, 4}, {7, 0}, {4, 7}, {2, 6}, {2, 8}};
    static inline const int kChordVoices[N_CHORD] = {0, 1, 1, 2, 2, 2, 1, 2, 2, 2};
    int chordStep(int off) const { static const int semi[9] = {0, 2, 4, 5, 7, 9, 10, 12, 14}; return kScaleLen[scale] == 12 ? semi[std::min(8, off)] : off; }      // on the chromatic scale a 'third' is 4 semitones, not 2 steps
    // arpeggiator: a building with an arp plays its note (and chord, or a triad if it has none) as a run of notes over its length instead of all at once
    static constexpr int N_ARP = 6, N_ARPJOB = 24;
    struct ArpJob { float acc = 1.f; bool on = false; int fi = 0, instr = 0, dist = 0, row = 0, root = 0, np = 0, pat = 0, idx = 0, total = 0, per = 1, lenSteps = 1; int pool[16], po[16], pb[16]; double cd = 0, iv = 0; float gate = 0.8f; bool force = false; };
    ArpJob arps[N_ARPJOB]; int arpNext = 0; uint16_t arpLit[N_BANK + 1] = {}; uint64_t arpLitAt[N_BANK + 1] = {};      // which window of a building's tower the arp last played (storey << 4 | window, plus one) and when: the screen lights it
    static constexpr float kArpGate[4] = {0.25f, 0.5f, 0.8f, 1.1f};
    static int arpPick(int pat, int i, int np) {
        if (np <= 1) return 0; int per, k;
        switch (pat) {
            case 1: return np - 1 - (i % np);
            case 2: per = 2 * np - 2; k = i % per; return k < np ? k : per - k;
            case 4: k = i % np; return (k & 1) ? np - 1 - k / 2 : k / 2;
            default: return i % np;      // 0 = up (3 = random is chosen by the caller)
        }
    }
    void arpNote(ArpJob& j) {
        int pi = j.pat == 3 ? (int)(rnd() % (uint32_t)j.np) : arpPick(j.pat > 3 ? 4 : j.pat, j.idx, j.np);
        float vel = ((j.idx % j.per == 0) ? 0.9f : 0.62f) * j.acc; lastVoiceIdx = -1;
        triggerVoice(j.fi, j.root + j.pool[pi], j.instr, j.dist, j.row, j.force, vel, j.idx == 0, std::max(1, (int)(j.lenSteps / (float)j.per + 0.5f)));
        if (lastVoiceIdx >= 0 && voices[lastVoiceIdx].on) voices[lastVoiceIdx].lenT = (float)(j.iv / sr) * j.gate;
        arpLit[std::min(j.instr, (int)N_BANK)] = (uint16_t)(((j.po[pi] << 4) | j.pb[pi]) + 1); arpLitAt[std::min(j.instr, (int)N_BANK)] = frameCounter;
        j.idx++; if (j.idx >= j.total) j.on = false;
    }
    void startArp(int fi, int deg, int instr, int dist, int row, bool force, int lenSteps, const Instrument& ci, float accent = 1.f) {
        int n = kScaleLen[scale], ch = std::min<int>(ci.chord, N_CHORD - 1), nb = 0, base[4];
        base[nb++] = 0; if (ch) { for (int k = 0; k < kChordVoices[ch]; k++) base[nb++] = chordStep(kChordOff[ch][k]); } else { base[nb++] = chordStep(2); base[nb++] = chordStep(4); base[nb++] = n; }
        ArpJob* jp = nullptr; for (auto& a : arps) if (!a.on) { jp = &a; break; } if (!jp) jp = &arps[(arpNext++) % N_ARPJOB];
        ArpJob& j = *jp; j = ArpJob(); j.on = true; j.acc = veloScale(ci.velo) * accent; j.fi = fi; j.instr = instr; j.dist = dist; j.row = row; j.root = deg; j.force = force;
        int oct = std::min<int>(ci.arpOct, 3); for (int o = 0; o <= oct; o++) for (int b = 0; b < nb && j.np < 16; b++) { j.pool[j.np] = base[b] + o * n; j.po[j.np] = o; j.pb[j.np] = b; j.np++; }
        for (int a = 1; a < j.np; a++) for (int c = a; c > 0 && (j.pool[c] < j.pool[c - 1] || (j.pool[c] == j.pool[c - 1] && j.po[c] < j.po[c - 1])); c--) { std::swap(j.pool[c], j.pool[c - 1]); std::swap(j.po[c], j.po[c - 1]); std::swap(j.pb[c], j.pb[c - 1]); }
        float db = kDivBeats[std::min<int>(ci.arpRate, N_DIV - 1)]; j.per = std::max(1, (int)(0.25f / db + 0.5f)); j.lenSteps = lenSteps > 0 ? lenSteps : floors[fi].len; j.total = std::max(1, (int)(j.lenSteps * 0.25f / db + 0.5f)); j.pat = ci.arp - 1; j.gate = kArpGate[std::min<int>(ci.arpGate, 3)];
        j.iv = sr * 60.0 / bpm * db; arpNote(j); if (j.on) j.cd = j.iv;
    }
    void arpRun(int seg) {      // called after each stretch of audio: notes whose time has come are played
        for (auto& j : arps) if (j.on) { j.cd -= seg; while (j.on && j.cd <= 0) { arpNote(j); j.cd += j.iv; } }
    }
    int arpLimit(int seg) const { for (auto& j : arps) if (j.on) seg = std::min(seg, std::max(1, (int)std::ceil(j.cd))); return seg; }
    struct DrumEvent {bool on=false;double frames=0;int fi=0,deg=0,instr=0,dist=0,row=0,len=0;float velocity=1;};
    DrumEvent drumEvents[128];uint64_t drumHits=0;
    int drumLimit(int n)const{for(const auto& event:drumEvents)if(event.on)n=std::min(n,std::max(1,(int)std::ceil(event.frames)));return n;}
    void drumAdvance(int n){for(auto& event:drumEvents)if(event.on){event.frames-=n;if(event.frames<=.00001){auto hit=event;event.on=false;triggerVoice(hit.fi,hit.deg,hit.instr,hit.dist,hit.row,false,hit.velocity,true,hit.len);}}}
    void trigger(int fi, int deg, int instr, int dist, int row, bool force = false, int lenSteps = 0, float accent = 1.f) {
        instr = std::max(0, std::min(N_BANK, instr)); const Instrument& ci = instr >= N_BANK ? scratch : bank[instr]; int ch = std::min<int>(ci.chord, N_CHORD - 1); int nx = (ch && ci.engine != E_DRONE && ci.engine != E_DRUM) ? kChordVoices[ch] : 0;
        if (ci.arp && ci.engine != E_DRONE && ci.engine != E_SAMPLER && ci.engine != E_DRUM) { startArp(fi, deg, instr, dist, row, force, lenSteps, ci, accent); return; }
        if(ci.engine==E_DRUM && !force){
            if(ci.drum.probability<=0 || rndf()>=ci.drum.probability)return;
            double stepFrames=sr*60./bpm*.25;int parity=(int)std::floor(frameCounter/stepFrames+.0001)&1;
            double delay=sr*(ci.drum.delayMs+ci.drum.humanMs*rndf())/1000.+parity*ci.drum.swing*stepFrames;
            int repeats=std::max(1,std::min(8,int(ci.drum.rolls)));float velocity=veloScale(ci.velo)*accent;
            for(int k=0;k<repeats;k++){double when=delay+k*sr*60./bpm*kDivBeats[std::min<int>(N_DIV-1,ci.drum.rollDiv)];
                if(when<.5)triggerVoice(fi,deg,instr,dist,row,false,velocity,true,lenSteps);
                else {for(auto& event:drumEvents)if(!event.on){event={true,when,fi,deg,instr,dist,row,lenSteps,velocity};break;}}
                velocity*=ci.drum.rollFade;
            }return;
        }
        float vs = veloScale(ci.velo) * accent; triggerVoice(fi, deg, instr, dist, row, force, (nx ? 0.8f : 1.f) * vs, true, lenSteps);
        for (int k = 0; k < nx; k++) triggerVoice(fi, deg + chordStep(kChordOff[ch][k]), instr, dist, row, force, (0.62f - 0.04f * k) * vs, false, lenSteps);
    }
    void triggerVoice(int fi, int deg, int instr, int dist, int row, bool force, float velMul, bool count, int lenSteps) {
        Floor& fl = floors[fi]; instr = std::max(0, std::min(N_BANK, instr)); if (!force && silenced(fi, instr)) return;
        const Instrument& drumIn=instr>=N_BANK?scratch:bank[instr];
        if(drumIn.engine==E_DRUM){
            if(drumModel(drumIn.p[0])==2 && drumIn.drum.pitched && drumIn.drum.glide>.001f){for(auto& old:voices)if(old.on && old.in.engine==E_DRUM && old.flr==fi && drumModel(old.in.p[0])==2 && old.in.drum.pitched && (old.slot==instr || (drumIn.drum.choke && old.in.drum.choke==drumIn.drum.choke)) && !old.drum.choked){old.age=++ageCtr;old.slot=instr;old.in=drumIn;old.sample=sampleIndex(drumIn);if(!sampleReady(old.sample))old.sample=-1;old.spos=0;old.drum.layerEnv=1;old.ctl=0;assignFx(old);old.f=forceHz>0?forceHz:degreeToHz(deg,fl.octave);old.drum.targetHz=old.f;old.drum.ampStart=old.drum.amp;old.drum.env=old.drum.noiseEnv=old.drum.attack=1;old.drum.legato=true;old.lenT=old.t+drumDecay(drumIn.p[2])*1.5f+.1f;old.vel=levelCurve(fl.level)*velMul;old.rel=false;lastVoiceIdx=int(&old-voices);drumHits++;return;}}
            if(drumIn.drum.choke)for(auto& old:voices)if(old.on && old.in.engine==E_DRUM && old.flr==fi && old.in.drum.choke==drumIn.drum.choke)old.drum.choked=true;
        }
        Voice* vp = nullptr; for (auto& v : voices) if (!v.on) { vp = &v; break; }
        if (!vp) {
            float quiet = 1e9f; for (auto& v : voices) if (v.rel && v.envCur < quiet) { quiet = v.envCur; vp = &v; }      // a note already fading out goes first
            if (!vp) { uint32_t oldest = 0xFFFFFFFFu; for (auto& v : voices) if (v.age < oldest) { oldest = v.age; vp = &v; } }
        }
        Voice& v = *vp; lastVoiceIdx = (int)(vp - &voices[0]); float stepSec = 60.f / bpm / 4.f;
        if (v.on && v.drone >= 0) { drones[v.drone].used = false; v.drone = -1; }
        v = Voice(); v.on = true; v.flr = fi; v.in = instr >= N_BANK ? scratch : bank[instr]; v.f = forceHz > 0.f ? forceHz : degreeToHz(deg, fl.octave); v.lenT = stepSec * (lenSteps > 0 ? lenSteps : fl.len); v.slot = instr; v.age = ++ageCtr; v.vel = levelCurve(fl.level) * velMul; v.fpan = fl.pan;
        { const Instrument& in = v.in; float s16 = 16.f / sr;
          v.A = envTime(in.atk, 0.005f, 3.f);      // never faster than 5 ms: a quicker start is heard as a click
          v.lenScale = std::max(0.25f, std::min(16.f, (float)(lenSteps > 0 ? lenSteps : fl.len) / 2.f)); v.Dc = envTime(in.dec, 0.01f, 4.f) * v.lenScale; v.Rl = envTime(in.rel, 0.02f, 5.f);
          v.decMul = std::exp(-s16 / v.Dc); v.menvMul = std::exp(-s16 / (0.02f + v.Dc * 0.5f)); v.relMul = std::exp(-s16 / v.Rl * 4.f);
          v.lfoInc1 = lfoHz(in, 0) * s16; v.lfoInc2 = lfoHz(in, 1) * s16; v.lr1 = in.lfo1; v.lr2 = in.lfo2;
          for (const Mod& m : in.mod) { if (m.src == 1) v.useL1 = true; if (m.src == 2) v.useL2 = true; } }
        v.dist = std::min(1.f, dist / 40.f); v.row = row / (float)(GH - 1); v.rnd = rndf();
        for (int i = 0; i < 14; i++) v.ph[i] = resetPhase ? 0.0 : rndf();      // (Orca handheld: every note starts its waves at zero, so a note sounds the same each time and its attack sits exactly on the beat) { int ls = std::min(instr, (int)N_BANK); v.ph[14] = lfoPh[ls][0]; v.ph[15] = lfoPh[ls][1];v.lfoCycle[0]=lfoCycles[ls][0];v.lfoCycle[1]=lfoCycles[ls][1]; }
        if(v.in.engine==E_DRUM){v.f=v.in.drum.pitched?v.f:drumHz(drumModel(v.in.p[0]),v.in.p[1]);v.drum.hz=v.drum.targetHz=v.f;v.drum.rng=rnd()|1;v.drum.configure(v.in.p,v.in.drum,sr);v.in.sus=1;v.A=.0005f;v.lenT=drumDecay(v.in.p[2])*1.5f+.1f;v.sample=sampleIndex(v.in);if(!sampleReady(v.sample))v.sample=-1;else v.lenT=std::max(v.lenT,(float)samples[v.sample].d.size()/samples[v.sample].sr*std::pow(2.f,-v.in.drum.sampleTune/12.f)+.05f);drumHits++;}
        if (v.in.engine == E_SAMPLER && !samples.empty()) {
            v.sample = sampleIndex(v.in); if (!sampleReady(v.sample)) { v.on = false; return; }
            int sl = std::max(1, 1 + (int)(v.in.p[5] * 15.f + 0.5f)); v.slice = sl > 1 ? ((deg % sl) + sl) % sl : 0;
        }
        if (v.in.engine == E_DRONE) {
            if (samples.empty()) { v.on = false; return; }
            v.sample = sampleIndex(v.in); if (!sampleReady(v.sample)) { v.on = false; return; } int di = -1;
            for (int i = 0; i < 3; i++) if (!drones[i].used && drones[i].state.load() != 1) { di = i; break; }      // never take one the helper thread is still working on
            if (di < 0) { v.on = false; return; }      // all three stretched voices busy: skip this note
            DroneState& d = drones[di]; d.used = true; d.pos = v.in.p[1] * samples[v.sample].d.size(); d.gain = 1.f; d.wander=0; d.lastPosition=v.in.p[1]; d.spectrumReady=false; d.outPos = DroneState::H; d.cur = 0; d.state.store(0); d.seed = 1 + (rnd() | 1);
            std::memset(d.olaL, 0, sizeof d.olaL); std::memset(d.olaR, 0, sizeof d.olaR); v.drone = di;
        }
        assignFx(v);
        if (count) { lastTrigger[fi] = 1.f; trigCount[fi]++; }
    }
    void midiNoteOn(int fi, int slot, int midi, float vel) {      // a played note: its exact pitch, held until the key comes up
        midi = std::max(0, std::min(127, midi)); midiNoteOff(midi); slot = std::max(0, std::min(N_BANK - 1, slot)); lastVoiceIdx = -1;
        forceHz = 440.f * std::pow(2.f, (midi - 69) / 12.f); triggerVoice(std::max(0, std::min(nFloors - 1, fi)), midi - 60, slot, 0, 3, true, std::max(0.1f, vel), false, 2); forceHz = 0.f;
        if (lastVoiceIdx >= 0 && voices[lastVoiceIdx].on) { voices[lastVoiceIdx].lenT = 1e6f; heldIdx[midi] = lastVoiceIdx; heldAge[midi] = voices[lastVoiceIdx].age; }
    }
    void midiNoteOff(int midi) { midi = std::max(0, std::min(127, midi)); int i = heldIdx[midi]; if (i >= 0 && voices[i].on && voices[i].age == heldAge[midi]) voices[i].lenT = voices[i].t; heldIdx[midi] = -1; }
    void audition(int instr, int deg = 8) { trigger(0, deg, instr, 0, GH - 1 - deg, true); }

    static float veloScale(int v) { return 0.3f + 0.1f * std::max(0, std::min(7, v)); }
    static float pathVel(int pv) { static const float t[4] = {1.f, 0.4f, 0.7f, 1.f}; return t[std::max(0, std::min(3, pv))]; }
    static int doorSquare(const Floor& fl, int bx, int by) { static const int D[4][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}}; int f = fl.face[bx][by] & 3, x = bx + D[f][0], y = by + D[f][1]; return (x < 0 || y < 0 || x >= GW || y >= GH) ? -1 : x + y * GW; }      // the square in front of a building's door (-1 if it is off the floor)
    double fcd[MAX_FLOORS] = {}; long ftick[MAX_FLOORS] = {}; int prevTrigM[MAX_FLOORS] = {};      // each floor's own clock: samples until its next move, and how many moves it has made
    double floorInterval(const Floor& fl) const { return sr * 60.0 / bpm * kDivBeats[std::min<int>(fl.div, N_DIV - 1)]; }
    void floorTick(int fi) { if (floorActive(fi)) advanceFloor(fi); else floors[fi].pulses.clear(); publish(floors[fi]); }
    void advanceFloor(int fi) {
        Floor& fl = floors[fi];
        long tick = ftick[fi]++;
        auto fire = [&](int bx, int by, Pulse& p) { for (int q = 0; q < 3; q++) if (p.hx[q] == bx && p.hy[q] == by) return; p.hx[p.hn % 3] = (int8_t)bx; p.hy[p.hn % 3] = (int8_t)by; p.hn++; trigger(fi, (fl.deg[bx][by] ? (int)fl.deg[bx][by] - DEG_OFF : (GH - 1 - by) + PITCH_BASE) + p.trans, fl.note[bx][by] - 1, p.dist, by, false, fl.len2[bx][by], p.acc); if (tickTn[fi] < 6) { tickTx[fi][tickTn[fi]] = (uint8_t)bx; tickTy[fi][tickTn[fi]] = (uint8_t)by; tickTn[fi]++; } };
        for (auto& s : fl.src) if (((tick + s.phase) % s.period) == 0 && fl.pulses.size() < 48) {
            fl.pulses.push_back({s.x, s.y, 0, 0, 0, false, 0}); if (fl.pvel[s.x][s.y]) fl.pulses.back().acc = pathVel(fl.pvel[s.x][s.y]);
            for (int bx = std::max(0, s.x - 1); bx <= std::min(GW - 1, s.x + 1); bx++) for (int by = std::max(0, s.y - 1); by <= std::min(GH - 1, s.y + 1); by++) if (fl.note[bx][by] && std::abs(s.x - bx) + std::abs(s.y - by) <= 1 && doorSquare(fl, bx, by) == s.x + s.y * GW) fire(bx, by, fl.pulses.back());      // a start pin beside a building sounds it as the walker sets off
        }
        for (size_t i = 0; i < fl.pulses.size();) {
            Pulse& p = fl.pulses[i];
            if (p.warped) { p.warped = false; i++; continue; }
            static const int D[4][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
            int cand[4], nc = 0;
            for (int d = 0; d < 4; d++) { if (p.dx == -D[d][0] && p.dy == -D[d][1] && (p.dx || p.dy)) continue; if (fl.edge(p.x, p.y, D[d][0], D[d][1])) cand[nc++] = d; }
            if (nc == 0) { fl.pulses.erase(fl.pulses.begin() + i); continue; }
            int pick = nc == 1 ? cand[0] : cand[fl.turn[p.x][p.y]++ % nc];
            int ox = p.x, oy = p.y; p.dx = D[pick][0]; p.dy = D[pick][1]; p.x += p.dx; p.y += p.dy; p.dist++; if (fl.pvel[p.x][p.y]) p.acc = pathVel(fl.pvel[p.x][p.y]); for (int q = 0; q < 3; q++) if (p.hx[q] >= 0 && std::max(std::abs(p.hx[q] - p.x), std::abs(p.hy[q] - p.y)) >= 3) { p.hx[q] = -1; p.hy[q] = -1; }      // a building is forgotten once the walker is three squares away from it
            bool dead = false;
            switch (fl.gate[p.x][p.y]) {
                case G_BLOCK: dead = true; break; case G_BOUNCE: p.dx = -p.dx; p.dy = -p.dy; break;
                case G_CHANCE: if (rnd() & 1) dead = true; break; case G_UP: p.trans += 1; break; case G_DOWN: p.trans -= 1; break; default: break;
            }
            if (dead) { fl.pulses.erase(fl.pulses.begin() + i); continue; }
            for (int bx = std::max(0, p.x - 1); bx <= std::min(GW - 1, p.x + 1); bx++) for (int by = std::max(0, p.y - 1); by <= std::min(GH - 1, p.y + 1); by++) if (fl.note[bx][by] && std::abs(p.x - bx) + std::abs(p.y - by) <= 1 && doorSquare(fl, bx, by) == p.x + p.y * GW) fire(bx, by, p);      // a building sounds when a walker steps onto the square in front of its door: once, wherever the road bends
            if (const Link* lk = linkAt(fi, p.x, p.y)) {
                bool fromA = (lk->f0 == fi && lk->x0 == p.x && lk->y0 == p.y);
                int tf = fromA ? lk->f1 : lk->f0, tx = fromA ? lk->x1 : lk->x0, ty = fromA ? lk->y1 : lk->y0;
                if (tf < nFloors && floors[tf].pulses.size() < 48) { Pulse np{tx, ty, 0, 0, p.trans, true, p.dist}; np.acc = p.acc; floors[tf].pulses.push_back(np); fl.pulses.erase(fl.pulses.begin() + i); continue; }
            }
            i++;
        }
    }
    void publish(Floor& f) { __atomic_fetch_add(&f.pvSeq, 1u, __ATOMIC_ACQ_REL); int n = (int)std::min<size_t>(48, f.pulses.size()); for (int i = 0; i < n; i++) f.pv[i] = f.pulses[i]; f.pvn = n; __atomic_fetch_add(&f.pvSeq, 1u, __ATOMIC_ACQ_REL); }
    void publishAll() { for (int i = 0; i < nFloors; i++) publish(floors[i]); }
    static int snapshot(const Floor& f, Pulse* out) { for (int tries = 0; tries < 4; tries++) { uint32_t s1 = __atomic_load_n(&f.pvSeq, __ATOMIC_ACQUIRE); if (s1 & 1u) continue; int n = f.pvn; for (int i = 0; i < n; i++) out[i] = f.pv[i]; if (s1 == __atomic_load_n(&f.pvSeq, __ATOMIC_ACQUIRE)) return n; } return 0; }
    float glue = 0.f, ceilLvl = 0.95f;      // the master chain at the very end: GLUE is a gentle compressor on the whole mix, CEILING the level the limiter never lets the output pass
    float envC = 0.f, glueGain = 1.f, glueTarget = 1.f, limG = 1.f, grMeter = 0.f, limMeter = 0.f; int glueCtr = 0;
    float scope[2048] = {}; int scopeW = 0; float scopeI[2048] = {}; int scopeIW = 0; int scopeSlot = -1; std::vector<float> scBlock, scTmpL, scTmpR;      // the master output, and the output of just one sound (the one the ETHA page is showing)      // the last moments of the output, for the ETHA page's live waveform
    int flushFx = 0, flushTot = 1;      // after Stop: the reverb and delay tails fade out over a moment, then are emptied
    void stopAll() {      // Stop means stop: every note fades in about 15 ms and the tails go too
        for(auto& event:drumEvents)event.on=false;
        for (auto& a : arps) a.on = false;
        float s16 = 16.f / sr; for (auto& v : voices) if (v.on) { v.rel = true; v.relStart = std::max(v.envCur, 0.0005f); v.relEnv = 1.f; v.relMul = std::exp(-s16 / 0.012f * 4.f); }
        flushTot = std::max(1, (int)(sr * 0.25f)); flushFx = flushTot;
    }
    void resetPlayback() { for(auto& event:drumEvents)event.on=false; for (auto& a : arps) a.on = false; for (int f = 0; f < MAX_FLOORS; f++) { fcd[f] = 0.0; ftick[f] = 0; prevTrigM[f] = trigCount[f]; tickTn[f] = 0; } step = 0; stepPos = 0; stepInRow = 0; songPos = 0; for (int i = 0; i < nFloors; i++) { floors[i].pulses.clear(); std::memset(floors[i].turn, 0, sizeof floors[i].turn); } for (auto& v : voices) { v.on = false; v.drone = -1; } for (auto& d : drones) d.used = false; publishAll(); int z[MAX_FLOORS] = {}; for (int f = 0; f < MAX_FLOORS; f++) z[f] = trigCount[f]; pushSnap(z); }
    long songSteps() const { if (!songOn || song.empty()) return 128; long t = 0; for (auto& r : song) t += std::max(1, (int)r.bars) * 16; return t; }
    // renders the whole song (or 8 bars if the song page is off) plus a tail; stops live playback
    std::vector<float> exportSong(float tailSecs = 3.f) {
        bool wasPlaying = playing, wasAsync = asyncDrone; asyncDrone = false; resetPlayback(); playing = true; double spStep = sr * 60.0 / bpm / 4.0;
        long frames = (long)(songSteps() * spStep + tailSecs * sr); std::vector<float> out((size_t)frames * 2); long done = 0;
        while (done < frames) { int n = (int)std::min<long>(512, frames - done); render(out.data() + done * 2, n); done += n; }
        playing = wasPlaying && false; resetPlayback(); asyncDrone = wasAsync; return out;
    }
    void beginStep() { if (songOn && !song.empty()) { if (stepInRow >= std::max<int>(1, song[songPos % song.size()].bars) * 16) { stepInRow = 0; songPos = (songPos + 1) % song.size(); } stepInRow++; } }      // the song moves on a row when its bars are up
    uint8_t lastTn[MAX_FLOORS] = {}, lastTx[MAX_FLOORS][6] = {}, lastTy[MAX_FLOORS][6] = {};      // a copy of what sounded in the step just ended (for the tests)
    void endStep() { step++; pushSnap(prevTrigM); for (int f = 0; f < MAX_FLOORS; f++) { lastTn[f] = tickTn[f]; for (int k = 0; k < 6; k++) { lastTx[f][k] = tickTx[f][k]; lastTy[f][k] = tickTy[f][k]; } prevTrigM[f] = trigCount[f]; tickTn[f] = 0; } }      // what sounded since the last step is handed to the screen, then the list starts again
    void tickStep() { beginStep(); for (int f = 0; f < nFloors; f++) floorTick(f); endStep(); }      // one whole step with every floor moving once (used by the tests)
    void runFloors() { for (int f = 0; f < nFloors; f++) { int guard = 0; while (fcd[f] <= 0.0 && guard++ < 64) { floorTick(f); fcd[f] += floorInterval(floors[f]); } } }      // every floor whose time has come moves, as often as it is due

    // one long-window hop of the stretched sound: read a window at the current position, randomise the phases, overlap-add. Runs on the helper thread (or inline for offline renders).
    void droneCompute(DroneState& d, const Instrument& in, const Sample& sm, float pitchRate, float* outL, float* outR) {
        const int N = DroneState::N, Hh = DroneState::H; const int ns = (int)sm.d.size(); if (ns < 8) { std::memset(outL, 0, sizeof(float) * Hh); std::memset(outR, 0, sizeof(float) * Hh); return; }
        float stretch = std::pow(2.f, in.p[2] * 8.6f), step = pitchRate * sm.sr / sr;
        if(in.p[1]!=d.lastPosition){d.pos=in.p[1]*ns;d.lastPosition=in.p[1];}
        d.wander += ((drnd(d.seed)-.5f)*in.p[7]*.2f*sm.sr-d.wander)*.15f;
        double base = d.pos + d.wander; // Slow drift rather than independent read-point jumps.
        for (int i = 0; i < N; i++) {
            double q = base + i * step; q = std::fmod(q, (double)ns); if (q < 0) q += ns; int i0 = (int)q; float fr = (float)(q - i0); int i1 = i0 + 1 < ns ? i0 + 1 : 0;
            d.re[i] = (sm.d[i0] * (1.f - fr) + sm.d[i1] * fr) * gWin[i]; d.im[i] = 0.f;
        }
        fft(d.re, d.im, false);
        float mag[DroneState::N / 2 + 1];
        // Temporal spectral smoothing keeps partials in their original bins.
        float blur=std::max(0.f,std::min(1.f,in.p[3]));
        float follow=blur<.001f?1.f:1.f-std::exp(-Hh/(sr*(.02f+3.f*blur*blur*blur)));
        for(int k=0;k<=N/2;k++){
            float m=std::sqrt(d.re[k]*d.re[k]+d.im[k]*d.im[k]);
            if(!d.spectrumReady)d.spectrum[k]=m;else d.spectrum[k]+=(m-d.spectrum[k])*follow;
            mag[k]=d.spectrum[k];
        }
        mag[0]=mag[N/2]=0;d.spectrumReady=true;
        float harm = in.p[5]; if (harm > 0.01f) { for (int k = N / 2; k >= 2; k--) mag[k] += mag[k / 2] * harm * 0.6f; }
        float tone = in.p[4]; for (int k = 0; k <= N / 2; k++) { float fq = k * sr / N; float g = tone > 0.99f ? 1.f : 1.f / (1.f + std::pow(fq / (200.f + 15000.f * tone * tone), 2.f)); mag[k] *= g; }
        float spread = in.p[6]; float frameL[DroneState::N];
        for (int ch = 0; ch < 2; ch++) {
            if (ch == 1 && spread < 0.02f) break;
            float* re = ch == 0 ? d.re : d.re2; float* im = ch == 0 ? d.im : d.im2;
            for (int k = 0; k <= N / 2; k++) { float ph = 6.2831853f * drnd(d.seed); re[k] = mag[k] * std::cos(ph); im[k] = mag[k] * std::sin(ph); }
            for (int k = 1; k < N / 2; k++) { re[N - k] = re[k]; im[N - k] = -im[k]; } im[0] = 0; im[N / 2] = 0;
            fft(re, im, true);
            if (ch == 0) { for (int i = 0; i < N; i++) { frameL[i] = re[i] * gWin[i] * (1.f / N) * 1.41421356f; d.olaL[i] += frameL[i]; } }
            else { for (int i = 0; i < N; i++) { float fr = re[i] * gWin[i] * (1.f / N) * 1.41421356f; d.olaR[i] += fr * spread + frameL[i] * (1.f - spread); } }
        }
        if (spread < 0.02f) for (int i = 0; i < N; i++) d.olaR[i] += frameL[i];
        std::memcpy(outL, d.olaL, sizeof(float) * Hh); std::memcpy(outR, d.olaR, sizeof(float) * Hh);
        std::memmove(d.olaL, d.olaL + Hh, sizeof(float) * Hh); std::memset(d.olaL + Hh, 0, sizeof(float) * Hh);
        std::memmove(d.olaR, d.olaR + Hh, sizeof(float) * Hh); std::memset(d.olaR + Hh, 0, sizeof(float) * Hh);
        d.pos += (double)Hh * (sm.sr / sr) / stretch; if (d.pos >= ns) d.pos = std::fmod(d.pos, (double)ns);
    }
    static float envTime(float v, float lo, float hi) { return lo * std::pow(hi / lo, v); }
    static float modBase(const Instrument& in,int dst){switch(dst){case 0:return in.cutoff;case 1:return .5f;case 2:return in.p[1];case 3:return in.p[2];case 4:return in.level;case 5:return (in.pan+1.f)*.5f;default:return in.res;}}
    static float modScale(int dst){return .5f;}
    static float modCentre(const Instrument& in,const Mod& m){return modBase(in,m.dst);}
    static float modTarget(const Instrument& in,const Mod& m,float source){return std::max(0.f,std::min(1.f,modCentre(in,m)+source*m.amt*std::max(0.f,std::min(1.f,m.mix))*modScale(m.dst)));}
    float lfoHz(const Instrument& in, int w) const { if (!(in.lfoSync & (1 << w))) return lfoRate(w ? in.lfo2 : in.lfo1); return bpm / (60.f * kDivBeats[std::max(1,std::min<int>(N_DIV - 1, w ? in.lfoDiv2 : in.lfoDiv1))]); }      // tempo-locked (a length in beats) or free (a rate in Hz)
    float delaySamples(const Instrument& in,bool right=false) const { bool free=right?in.delay.rightFree:in.dlyFree;float ms=right?in.delay.rightMs:in.dlyMs;int div=right?in.delay.rightDiv:in.dlyDiv;double sec=free?ms/1000.:kDivBeats[std::min<int>(N_DIV-1,div)]*60./bpm;return (float)(sec*sr); }
    static float lfoRate(float v) { return envTime(v, 0.03f, 40.f); }      // an LFO runs from one wave in half a minute to a fast 40 swirls a second
    static float levelCurve(float l) { return 1.3f * std::pow(std::max(0.f, l), 1.6f); }      // a level knob moves the volume over a wide range, not just near the top
    float masterGain() const { float f = masterLevel / 0.8f; return f < 0.02f ? 0.f : std::pow(10.f, (6.f - 41.f * (1.f - f)) / 20.f); }      // the output knob in decibels: from silent up to 6 dB over full scale, with the middle leaving headroom
    MasterFx fx, fxF; std::atomic<int> fxTarget{-1}; std::atomic<uint32_t> fxHeld{0}, fxLatch{0}, fxRegrab{0};      // fx: the whole mix; fxF: one floor's own sound (fxTarget says which floor, -1 = the whole mix)
    //       // the glitch bus; the pads held right now and the ones latched on
    uint8_t instMute[N_BANK + 1] = {}, instSolo[N_BANK + 1] = {};      // per building, for the session only
    bool silenced(int fi, int instr) const {      // muted, or something else is soloed
        bool fs = false; for (int f = 0; f < nFloors; f++) if (floors[f].solo) fs = true; if (fs && !floors[fi].solo) return true;
        bool is = false; for (int i = 0; i < N_BANK; i++) if (instSolo[i]) is = true; if (is && !instSolo[instr]) return true;
        return floors[fi].mute || instMute[instr];
    }
    uint64_t lfoCycles[N_BANK+1][2]={};
    std::atomic<uint64_t> lfoVisualCycle[N_BANK+1][2]={};
    std::atomic<float> lfoVisual[N_BANK+1][2] = {};
    double lfoPh[N_BANK + 1][2] = {};      // every sound's two LFOs run all the time, so a slow one sweeps across notes instead of starting again with each

    // ---- every 16 samples a voice works out its slowly changing values (envelope, modulation, filter, level), so the per-sample loop stays cheap ----
    void controlUpdate(Voice& v) {
        const Instrument& in = v.in; float t = v.t, dt = 1.f / sr;
        if (!v.rel && t >= v.lenT) { v.rel = true; v.relStart = v.envLevel; v.relEnv = 1.f; }
        float envNew;
        if (!v.rel) { if (t < v.A) { float x = t / v.A; envNew = x * x * (3.f - 2.f * x); } else {      // a smooth S-shaped start, no corner to click on
             v.decVal *= v.decMul; envNew = in.sus + (1.f - in.sus) * v.decVal; if (envNew < 0.0004f) { v.on = false; return; } } v.envLevel = envNew; }      // a note that has faded to nothing stops costing anything
        else { v.relEnv *= v.relMul; envNew = v.relStart * v.relEnv; if (envNew < 0.0005f) { v.on = false; return; } }
        v.envStep = (envNew - v.envCur) * (1.f / 16.f);
        float l1 = 0, l2 = 0;
        v.useL1 = v.useL2 = false;
        for (const Mod& m : in.mod) { v.useL1 |= m.src == 1; v.useL2 |= m.src == 2; }
        if (v.useL1) { v.lr1 = in.lfo1; v.lfoInc1 = lfoHz(in, 0) * 16.f / sr; } if (v.useL2) { v.lr2 = in.lfo2; v.lfoInc2 = lfoHz(in, 1) * 16.f / sr; }
        if (v.useL1) l1 = lfoWave(in.lfoShape[0],(float)v.ph[14],v.lfoCycle[0],(uint32_t)std::max(0,v.slot)*2);
        if (v.useL2) l2 = lfoWave(in.lfoShape[1],(float)v.ph[15],v.lfoCycle[1],(uint32_t)std::max(0,v.slot)*2+1);
        v.menvVal *= v.menvMul;
        float dCut = v.menvVal*in.filterEnv, dPitch = 0, dP1 = 0, dP2 = 0, dLvl = 0, dPan = 0, dRes = 0;
        for (const Mod& m : in.mod) {
            if (!m.src) continue; float sv = m.src == 1 ? l1 : m.src == 2 ? l2 : m.src == 3 ? v.menvVal : m.src == 4 ? v.row : m.src == 5 ? v.dist : (v.rnd * 2.f - 1.f); float a = sv * m.amt * std::max(0.f,std::min(1.f,m.mix)); float normalized=(m.src==1||m.src==2)?a*.5f:a;
            switch (m.dst) { case 0: dCut += normalized; break; case 1: dPitch += a * 12.f; break; case 2: dP1 += normalized; break; case 3: dP2 += normalized; break; case 4: dLvl += normalized; break; case 5: dPan += a; break; default: dRes += normalized; }
        }
        v.pitchMul = dPitch != 0.f ? std::pow(2.f, dPitch / 12.f) : 1.f; v.cInc = v.f * v.pitchMul * dt;
        v.cp1 = std::max(0.f, std::min(1.f, in.p[1] + dP1)); v.cp2 = std::max(0.f, std::min(1.f, in.p[2] + dP2));
        if(in.engine==E_DRUM){
            float params[8];std::copy(in.p,in.p+8,params);params[2]=v.cp2;v.drum.configure(params,in.drum,sr);int model=drumModel(in.p[0]);
            if(v.drum.tuneKey!=v.cp1||v.drum.tuneModel!=model||v.drum.tuneMode!=in.drum.pitched){v.drum.tuneKey=v.cp1;v.drum.tuneModel=model;v.drum.tuneMode=in.drum.pitched;if(in.drum.pitched)v.drum.pitchFactorCache=std::pow(2.f,(v.cp1-.5f)*2.f);else v.drum.baseHzCache=drumHz(model,v.cp1);}
            v.drum.targetHz=(in.drum.pitched?v.f*v.drum.pitchFactorCache:v.drum.baseHzCache)*v.pitchMul;
            if(v.sample>=0){if(v.drum.sampleTuneKey!=in.drum.sampleTune||v.drum.sampleKey!=v.sample){v.drum.sampleTuneKey=in.drum.sampleTune;v.drum.sampleKey=v.sample;v.drum.sampleRatioCache=samples[v.sample].sr/sr*std::pow(2.f,in.drum.sampleTune/12.f);}v.cRate=v.drum.sampleRatioCache*(in.drum.pitched?v.f/261.625565f:1.f);}
        }
        if (in.engine == E_MACRO) {
            int model = std::min(N_MACRO - 1, (int)(in.p[0] * (float)N_MACRO));
            if (model == 5) { float cut = 200.f + 6000.f * v.cp1 * std::exp(-(t / v.lenScale) * (4.f + 20.f * (1.f - v.cp2))); v.cPluckK = 1.f - std::exp(-6.2832f * std::min(cut, sr * 0.4f) * dt); }
            else if (model == 6) for (int q = 0; q < 4; q++) v.cBell[q] = std::exp(-t * (1.5f + q * (1.5f + 4.f * (1.f - v.cp2)))) * (q ? 0.5f : 1.f);
        } else if (in.engine == E_FM) v.cFmEnv = in.sus + (1.f - in.sus) * std::exp(-t / (0.04f + v.Dc * 0.6f));
        else if (in.engine == E_SAMPLER && v.sample >= 0 && v.sample < (int)samples.size()) {
            int slices = std::max(1, 1 + (int)(in.p[5] * 15.f + 0.5f)); float tune = (in.p[3] - 0.5f) * 24.f;
            v.cRate = (slices > 1 ? 1.f : v.f * v.pitchMul / 261.63f * 0.5f) * std::pow(2.f, tune / 12.f) * (samples[v.sample].sr / sr);
        }
        if(in.engine == E_FM) {
            static const float ratios[9]={.5f,1.f,2.f,3.f,4.f,5.f,6.f,7.f,8.f};
            fmRouting(in,v.fmRoute,v.fmOutput);
            if(v.rel && !v.fmReleased){for(int q=0;q<4;q++)v.fmRelease[q]=v.fmEnv[q];v.fmReleased=true;v.fmReleaseT=t;}
            for(int q=0;q<4;q++) {
                const FmOperator& op=in.fm.op[q];
                float coarse=q==0?1.f:ratios[std::max(0,std::min(8,int((q==1?v.cp1:q==2?v.cp2:in.p[3])*8.99f)))];
                float hz=(op.fixed?op.hz:v.f*v.pitchMul*coarse*op.ratio)*std::pow(2.f,op.fine/1200.f);
                v.fmInc[q]=std::max(0.f,std::min(sr*.49f,hz))/sr;
                float a=std::max(.0001f,op.attack), d=std::max(.001f,op.decay), r=std::max(.001f,op.release), target;
                if(v.rel)target=v.fmRelease[q]*std::exp(-4.f*std::max(0.f,t-v.fmReleaseT)/r);
                else if(t<a){float x=t/a;target=x*x*(3.f-2.f*x);}
                else target=op.sustain+(1.f-op.sustain)*std::exp(-4.f*(t-a)/d);
                v.fmEnvStep[q]=(target-v.fmEnv[q])/16.f;
                v.fmRoute[q][q]+=op.feedback;
            }
        }
        float cut=std::max(0.f,std::min(1.f,in.cutoff+dCut));v.cutNorm=cut;v.filtOn=true;
        float resonance=std::max(0.f,std::min(1.f,in.res+dRes));
        if(cut==v.filterCutKey&&resonance==v.filterResKey){for(int q=0;q<4;q++){v.filterCoeff[q]=v.filterGoal[q];v.filterStep[q]=0;}}
        else{float hz=std::min(25.f*std::pow(18000.f/25.f,cut),sr*.45f),g=std::tan(3.14159265359f*hz/sr),damping=2.f-1.95f*resonance;
            float a1=1.f/(1.f+g*(g+damping)),target[4]={a1,g*a1,g*g*a1,damping};
            for(int q=0;q<4;q++){v.filterGoal[q]=target[q];v.filterStep[q]=(target[q]-v.filterCoeff[q])/16.f;}v.filterCutKey=cut;v.filterResKey=resonance;}
        float level=std::max(0.f,in.level+dLvl);if(level!=v.levelKey){v.levelKey=level;v.levelGain=levelCurve(level);}
        float lvl = v.levelGain * v.vel * 1.2f, pan = std::max(-1.f, std::min(1.f, in.pan + dPan + v.fpan));
        v.gL = lvl * (pan > 0 ? 1.f - pan : 1.f); v.gR = lvl * (pan < 0 ? 1.f + pan : 1.f);
    }

    // ---- one voice, one sample: returns stereo ----
    // ---- the newer macro shapes (16..49): one sample of the chosen shape. fk = cycles per sample, pf = the main phase (0..1), p1 = timbre, p2 = colour ----
    static float svfBand(float& low, float& band, float in, float f, float q) { low += f * band; float hi = in - low - q * band; band += f * hi; return band; }
    float macroNew(Voice& v, int m, float fk, float pf, float p1, float p2) {
        auto wrap1 = [](double& p) { p -= std::floor(p); };
        auto saw = [&](float ph, float dt) { return sawBL(ph, dt); };
        auto tri = [](float ph) { return 4.f * std::fabs(ph - 0.5f) - 1.f; };
        auto interval = [](float x) { static const int st[8] = {0, 3, 4, 5, 7, 12, 19, 24}; return std::pow(2.f, st[std::min(7, (int)(x * 8.f))] / 12.f); };      // a knob snapped to musical intervals
        float x = 0.f;
        switch (m) {
            case 16: { float nw = 0.05f + p1 * 0.45f, depth = (0.5f - p2) * 2.f; x = saw(pf, fk); if (pf < nw) x *= depth; } break;      // CSAW: a saw with a notch after the edge
            case 17: { float sq = sqBL(pf, fk, 0.1f + 0.8f * p1); float sw = saw(pf, fk); x = sw + (sq - sw) * p2; } break;      // SAW SQUARE
            case 18: { float r = std::min(0.93f, p1 * 0.95f), th = 6.2831853f * pf; float a = r * sinr(th) / (1.f - 2.f * r * sinr(th + 1.5708f) + r * r);      // BUZZ: sine to a bright comb of harmonics, two copies drifting apart
                       double& p2s = v.xph[0]; p2s += fk * (1.f + p2 * 0.02f); wrap1(p2s); float th2 = 6.2831853f * (float)p2s; float b = r * sinr(th2) / (1.f - 2.f * r * sinr(th2 + 1.5708f) + r * r); x = (a + b) * (1.f - r) * 0.9f; } break;
            case 19: case 20: { float main = m == 19 ? sqBL(pf, fk, 0.5f + 0.4f * (p1 - 0.5f) * 2.f * 0.9f) : saw(pf, fk); double& sp = v.xph[0]; bool two = p2 > 0.5f; sp += fk * (two ? 0.25f : 0.5f); wrap1(sp);
                       float sub = m == 19 ? ((float)sp < 0.5f ? 1.f : -1.f) : saw((float)sp, fk * 0.5f); x = main * 0.6f + sub * 0.4f; } break;      // SQUARE SUB / SAW SUB
            case 21: { double& sl = v.xph[0]; if (pf < fk) sl = 0; sl += fk * (1.f + p1 * 7.f); wrap1(sl); float fs = fk * (1.f + p1 * 7.f); float mst = 1.f - 0.3f * pf; float sq = sqBL((float)sl, fs, 0.5f) * mst; float mn = sqBL(pf, fk, 0.5f); x = sq + (mn - sq) * p2 * 0.5f; } break;      // SQUARE SYNC
            case 22: case 23: case 24: case 25: {      // TRIPLE saw / square / triangle / sine: three oscillators on musical intervals
                double& a = v.xph[0]; double& b = v.xph[1]; float r1 = interval(p1), r2 = interval(p2); a += fk * r1; wrap1(a); b += fk * r2; wrap1(b);
                auto osc = [&](float ph, float dt) { return m == 22 ? saw(ph, dt) : m == 23 ? sqBL(ph, dt, 0.5f) : m == 24 ? tri(ph) : fsinCycles(ph); };
                x = (osc(pf, fk) + osc((float)a, fk * r1) + osc((float)b, fk * r2)) * 0.45f; } break;
            case 26: { double& a = v.xph[0]; double& b = v.xph[1]; float r1 = 1.f + p1 * 4.f, r2 = 1.f + p2 * 6.f; a += fk * r1; wrap1(a); b += fk * r2; wrap1(b); x = std::tanh(fsinCycles(pf) * fsinCycles((float)a) * fsinCycles((float)b) * 3.2f); } break;      // TRIPLE RING
            case 27: { float spread = p1 * 0.025f; float sum = 0; for (int i = 0; i < 7; i++) { double& p = v.xph[i]; float d = (i - 3) / 3.f * spread; p += fk * (1.f + d); wrap1(p); sum += saw((float)p, fk * (1.f + d)); }
                       float lp = v.xs[0] += (sum - v.xs[0]) * (0.02f + 0.0f); float hpf = p2 * p2 * 0.2f + 0.0005f; v.xs[1] += (sum - v.xs[1]) * hpf; x = (sum - v.xs[1] * std::min(1.f, p2 * 1.2f)) * 0.22f; (void)lp; } break;      // SAW SWARM: seven saws, colour = high-pass
            case 28: { float sw = saw(pf, fk); float D = std::max(2.f, std::min(2040.f, 1.f / std::max(1e-5f, fk * interval(p1)))); float fb = (p2 - 0.5f) * 1.8f;      // SAW COMB
                       float rp = (float)v.dlw - D; if (rp < 0) rp += 2048.f; int i0 = (int)rp; float fr = rp - i0; float dly = v.dl[i0 & 2047] * (1.f - fr) + v.dl[(i0 + 1) & 2047] * fr; float y = sw + fb * dly; v.dl[v.dlw] = std::max(-4.f, std::min(4.f, y)); v.dlw = (v.dlw + 1) & 2047; x = y * (0.6f - 0.25f * std::fabs(fb)); } break;
            case 29: { double& hp = v.xph[0]; hp += fk * (1.f + p1 * 12.f); bool tick = hp >= 1.f; if (tick) { hp -= 1.f; v.xs[0] = saw(pf, fk * 8.f); } int mask = (int)(p2 * 255.f); int q = (int)(v.xs[0] * 127.f); x = (float)(((q ^ mask) & 255) - 128 + 128 - 128) / 127.f; if (mask == 0) x = v.xs[0]; } break;      // TOY: a clocked, glitched converter
            case 30: case 31: case 32: case 33: {      // DIGITAL FILTER: the filtered waveform built directly (resonant sine under a window), cutoff = timbre, colour = saw..square..triangle
                float R = 1.f + p1 * 14.f; float ph = pf; float win = p2 < 0.5f ? (1.f - ph) * (1.f - p2 * 2.f) + 0.5f * (p2 * 2.f) * (ph < 0.5f ? 1.f : 0.f) + 0.f : (ph < 0.5f ? 1.f - 2.f * ph * (p2 - 0.5f) * 2.f : 0.f);
                float res = fsinCycles((float)(ph * R - std::floor(ph * R)));
                if (m == 30) x = res * win * 1.2f; else if (m == 31) x = (res * win + (1.f - ph) * 0.3f) * 1.0f; else if (m == 32) x = res * win * fsinCycles(ph * 0.5f) * 2.f; else x = (res * (1.f - win) + (ph < 0.5f ? 0.4f : -0.4f) * 0.4f) * 1.1f; } break;
            case 34: { float R1 = 1.f + p1 * 12.f, R2 = 1.f + p2 * 12.f; float a = fsinCycles((float)(pf * R1 - std::floor(pf * R1))), b = fsinCycles((float)(pf * R2 - std::floor(pf * R2))); x = (a * a * (1.f - pf) + b * b * (1.f - pf) * 0.8f - 0.5f) * 1.2f; } break;      // VOSIM: two formants of squared sine pulses
            case 35: case 36: {      // VOWEL / VOWEL FOF: three formants (a e i o u by timbre), colour shifts them
                static const float F[5][3] = {{800, 1150, 2900}, {400, 1600, 2700}, {350, 1700, 2700}, {450, 800, 2830}, {325, 700, 2530}}; float vp = p1 * 4.f; int i0 = std::min(3, (int)vp); float fr = vp - i0; float shift = 0.7f + p2 * 0.8f;
                float src = m == 35 ? saw(pf, fk) : (pf < fk ? 1.f / std::max(fk, 0.001f) * 0.2f : 0.f);
                float sum = 0; static const float gain[3] = {1.f, 0.7f, 0.4f}, qv[3] = {0.12f, 0.08f, 0.06f};
                for (int i = 0; i < 3; i++) { float fc = (F[i0][i] * (1.f - fr) + F[i0 + 1][i] * fr) * shift; float f = 2.f * sinr(3.14159f * std::min(0.45f, fc / sr)); sum += svfBand(v.xs[2 * i], v.xs[2 * i + 1], src, f, qv[i] * 8.f) * gain[i]; }
                x = sum * (m == 35 ? 0.9f : 0.55f); } break;
            case 37: { float c = 1.f + p1 * 11.f, w = 0.5f + p2 * 5.f; float sum = 0, norm = 0; int nmax = std::max(1, std::min(12, (int)(0.45f / std::max(fk, 1e-4f)))); for (int n = 1; n <= nmax; n++) { float a = std::exp(-((n - c) / w) * ((n - c) / w)); float q = pf * n; sum += a * fsinCycles(q - std::floor(q)); norm += a; } x = sum / std::max(0.5f, norm) * 0.8f; } break;      // HARMONICS: twelve sine partials around a centre
            case 38: case 39: case 40: {      // FM / FEEDBACK FM / CHAOTIC FEEDBACK FM: two operators
                double& mp = v.xph[0]; float ratio = 0.5f + std::floor(p2 * 12.f) * 0.5f; mp += fk * ratio; wrap1(mp); float I = p1 * 6.f; float th = 6.2831853f * pf;
                if (m == 38) x = sinr(th + I * fsinCycles((float)mp));
                else if (m == 39) { float y = sinr(th + p1 * 2.4f * v.xs[0] + 0.5f * fsinCycles((float)mp) * p1); v.xs[0] = y; x = y; }
                else { float mo = sinr(6.2831853f * (float)mp + 1.4f * v.xs[1] * p1 + 0.5f * v.xs[0]); float c = sinr(th + I * 0.6f * mo + 1.1f * v.xs[0] * p1); v.xs[1] = mo; v.xs[0] = c; x = c * 0.8f; } } break;
            case 41: {      // PLUCKED: a Karplus-Strong string; timbre = brightness, colour = how long it rings
                float D = std::max(3.f, std::min(2040.f, 1.f / std::max(1e-5f, fk))); if (!v.xinit) { v.xinit = true; for (int i = 0; i < 2048; i++) v.dl[i] = rndf() * 2.f - 1.f; v.xs[0] = 0.f; }
                float rp = (float)v.dlw - (D - 0.5f); if (rp < 0) rp += 2048.f; int i0 = (int)rp; float fr = rp - i0; float rd = v.dl[i0 & 2047] * (1.f - fr) + v.dl[(i0 + 1) & 2047] * fr;
                float k = 0.15f + p1 * 0.8f; v.xs[0] += (rd - v.xs[0]) * k; float gfb = 0.985f + p2 * 0.0149f; float y = v.xs[0] * gfb; v.dl[v.dlw] = y; v.dlw = (v.dlw + 1) & 2047; x = y * 3.5f; } break;
            case 42: { float nmax = std::max(1.f, std::min(20.f, 0.45f / std::max(fk, 1e-4f))); float sum = 0; for (int n = 1; n <= (int)nmax; n++) { float a = std::fabs(sinr(3.14159f * n * (0.05f + p2 * 0.45f))) / (float)n * std::pow(0.97f, (float)n * (1.f - p1) * 2.f); float q = pf * n; sum += a * fsinCycles(q - std::floor(q)); }
                       v.xs[0] += ((rndf() * 2.f - 1.f) - v.xs[0]) * 0.2f; x = sum * 1.3f + v.xs[0] * 0.04f * p1; } break;      // BOWED: a string's harmonics shaped by bow position, plus a little bow noise
            case 43: { float nmax = std::max(1.f, std::min(21.f, 0.45f / std::max(fk, 1e-4f))); float sum = 0; for (int n = 1; n <= (int)nmax; n += 2) { float q = pf * n; sum += fsinCycles(q - std::floor(q)) / (float)n * std::pow(0.92f, (float)n * (1.f - p1) * 2.f); }
                       v.xs[0] += ((rndf() * 2.f - 1.f) - v.xs[0]) * 0.3f; x = sum * 1.1f + v.xs[0] * p2 * 0.15f; } break;      // BLOWN: odd harmonics like a reed pipe, colour = breath noise
            case 44: { float th = pf; float vib = 1.f; (void)vib; x = fsinCycles(th) * 0.8f + 0.18f * p1 * fsinCycles(th * 2.f - std::floor(th * 2.f)) + 0.08f * p1 * fsinCycles(th * 3.f - std::floor(th * 3.f));
                       v.xs[0] += ((rndf() * 2.f - 1.f) - v.xs[0]) * 0.15f; v.xs[1] += (v.xs[0] - v.xs[1]) * 0.3f; x += v.xs[1] * p2 * 0.35f * fsinCycles(th); x *= 1.1f; } break;      // FLUTED: a nearly pure tone with a breathy edge
            case 45: { float f = 2.f * sinr(3.14159f * std::min(0.45f, fk * std::pow(2.f, p1 * 5.f - 1.f))); float q = std::max(0.015f, 1.f - p2 * 0.985f); x = svfBand(v.xs[0], v.xs[1], rndf() * 2.f - 1.f, f, q) * (0.6f + 2.4f * (1.f - q)); } break;      // FILTERED NOISE: noise through a pitched resonator
            case 46: { float f1 = 2.f * sinr(3.14159f * std::min(0.45f, fk)), f2 = 2.f * sinr(3.14159f * std::min(0.45f, fk * (1.f + p1 * 5.f))); float q = std::max(0.02f, 1.f - p2 * 0.98f); float n = rndf() * 2.f - 1.f;
                       x = (svfBand(v.xs[0], v.xs[1], n, f1, q) + svfBand(v.xs[2], v.xs[3], n, f2, q)) * (0.25f + (1.f - q)); } break;      // TWIN PEAKS NOISE: two resonant peaks
            case 47: { double& cp = v.xph[0]; cp += fk * std::pow(2.f, p1 * 5.f); if (cp >= 1.f) { cp -= 1.f; v.xs[0] = rndf() * 2.f - 1.f; } v.xs[1] += (v.xs[0] - v.xs[1]) * (1.f - p2 * 0.97f); x = v.xs[1]; } break;      // CLOCKED NOISE: sample-and-hold noise at the pitch
            case 48: { float dens = 0.0005f + p1 * 0.05f; float imp = rndf() < dens ? (rndf() * 2.f - 1.f) * 6.f : 0.f; float f = 2.f * sinr(3.14159f * std::min(0.45f, fk)); float q = std::max(0.02f, 1.f - p2 * 0.98f); x = svfBand(v.xs[0], v.xs[1], imp, f, q) * 3.f; } break;      // PARTICLE NOISE: random clicks ringing a resonator
            default: {      // 49 GRANULAR CLOUD: small sine grains around the pitch
                float dens = 0.0003f + p1 * 0.012f; if (rndf() < dens) for (int g = 0; g < 8; g++) if (v.gage[g] >= v.glen[g]) { v.gage[g] = 0; v.glen[g] = 100.f + rndf() * 400.f; v.ginc[g] = fk * std::pow(2.f, (rndf() * 2.f - 1.f) * p2 * 1.5f); v.gph[g] = 0; break; }
                float sum = 0; for (int g = 0; g < 8; g++) if (v.gage[g] < v.glen[g]) { float u = v.gage[g] / v.glen[g]; float w = 0.5f - 0.5f * std::cos(6.2831853f * u); v.gph[g] += v.ginc[g]; v.gph[g] -= std::floor(v.gph[g]); sum += w * fsinCycles((float)v.gph[g]); v.gage[g] += 1.f; } x = sum * 0.6f; } break;
        }
        return x;
    }
    void renderVoice(Voice& v, float& outL, float& outR) {
        if (v.ctl <= 0) { controlUpdate(v); v.ctl = 16; if (!v.on) { outL = outR = 0; return; } }
        v.ctl--; v.envCur += v.envStep; v.t += 1.f / sr;
        if(v.useL1){v.ph[14]+=v.lfoInc1/16.f;double wraps=std::floor(v.ph[14]);v.ph[14]-=wraps;v.lfoCycle[0]+=(uint64_t)wraps;}if(v.useL2){v.ph[15]+=v.lfoInc2/16.f;double wraps=std::floor(v.ph[15]);v.ph[15]-=wraps;v.lfoCycle[1]+=(uint64_t)wraps;}
        for(int q=0;q<4;q++)v.filterCoeff[q]+=v.filterStep[q];
        const Instrument& in = v.in; float inc = v.cInc, t = v.t;
        float sL = 0, sR = 0;
        switch (in.engine) {
            case E_DRUM: {
                bool layerRunning=v.sample>=0&&in.drum.sampleMix>0&&v.spos<(double)samples[v.sample].d.size()*in.drum.sampleLength&&v.drum.layerEnv>.0001f;
                if(v.drum.env<.00003f&&v.drum.noiseEnv<.00003f&&!layerRunning){v.on=false;outL=outR=0;return;}
                float source=v.drum.process(in.p,in.drum,sr),layer=0;
                if(v.sample>=0 && v.sample<(int)samples.size()){
                    const Sample& sm=samples[v.sample];int first=(int)(in.drum.sampleStart*sm.d.size()),length=(int)(in.drum.sampleLength*sm.d.size());int end=std::min((int)sm.d.size(),first+std::max(1,length));double pos=first+v.spos;int index=(int)pos;
                    if(index>=0 && index<end-1){float fraction=pos-index;layer=sm.d[index]+(sm.d[index+1]-sm.d[index])*fraction;layer*=v.drum.layerEnv;}v.spos+=v.cRate;
                }
                if(v.drum.choked){v.drum.chokeGain=std::max(0.f,v.drum.chokeGain-1.f/(sr*.004f));if(v.drum.chokeGain==0){v.on=false;outL=outR=0;return;}}
                float mix=v.sample>=0?in.drum.sampleMix:0;sL=sR=(source*(1-mix)+layer*mix)*v.drum.chokeGain;
            } break;
            case E_MACRO: {
                int model = std::min(N_MACRO - 1, (int)(in.p[0] * (float)N_MACRO)); float det = in.p[3] * 0.012f; int oct = (int)(in.p[7] * 3.99f) - 1; float fo = inc * (oct >= 0 ? (float)(1 << oct) : 0.5f);
                float p1 = v.cp1, p2 = v.cp2, s = 0; int nOsc = (in.p[3] > 0.02f && model < 16) ? 2 : 1;
                for (int k = 0; k < nOsc; k++) {
                    float fk = fo * (k ? 1.f + det : 1.f); double& ph = v.ph[k]; ph += fk; if (ph >= 1) ph -= 1; float x = 0, pf = (float)ph;
                    switch (model) {
                        case 0: x = sawBL(pf, fk); break;
                        case 1: x = sqBL(pf, fk, 0.1f + 0.8f * p1); break;
                        case 2: { float tri = 4.f * std::fabs(pf - 0.5f) - 1.f; x = sinr(tri * (1.f + p1 * 5.f) * 1.5708f); } break;
                        case 3: { double& pm = v.ph[4 + k]; pm += fk * (1.f + std::floor(p2 * 4.f)); if (pm >= 1) pm -= 1; x = sinr(6.2832f * pf + p1 * 6.f * sinr(6.2832f * (float)pm)); } break;
                        case 4: {
                            float src = sawBL(pf, fk); float fc1 = 300.f + 700.f * p1, fc2 = 800.f + 1700.f * p1 + 300.f * p2, dt = 1.f / sr;
                            float k1 = 2.f * sinr(3.14159f * std::min(0.45f, fc1 * dt)), k2 = 2.f * sinr(3.14159f * std::min(0.45f, fc2 * dt));
                            v.fa += k1 * v.fb; float h1 = src - v.fa - 0.15f * v.fb; v.fb += k1 * h1;
                            v.fc += k2 * v.fd; float h2 = src - v.fc - 0.15f * v.fd; v.fd += k2 * h2;
                            x = (v.fb + v.fd * 0.7f) * 0.9f;
                        } break;
                        case 5: { x = sawBL(pf, fk); v.pluckLp += (x - v.pluckLp) * v.cPluckK; x = v.pluckLp * 1.4f; } break;
                        case 6: { static const float r[4] = {1.f, 2.76f, 5.4f, 8.93f}; x = 0; for (int q = 0; q < 4; q++) { double& pq = v.ph[8 + q]; pq += fk * r[q] * (1.f + (q ? (p1 - 0.5f) * 0.1f * q : 0.f)); if (pq >= 1) pq -= 1; x += sinr(6.2832f * (float)pq) * v.cBell[q]; } x *= 0.5f; } break;
                        case 7: { float tri = 4.f * std::fabs(pf - 0.5f) - 1.f; float m = p1 * 3.f; if (m < 1) x = fsinCycles(pf) + (tri - fsinCycles(pf)) * m; else if (m < 2) x = tri + (sawBL(pf, fk) - tri) * (m - 1); else { float sw = sawBL(pf, fk); x = sw + (sqBL(pf, fk, 0.5f) - sw) * (m - 2); } if (p2 > 0.5f) x = sinr(x * (1.f + (p2 - 0.5f) * 8.f)); } break;
                        case 8: { float tri = 4.f * std::fabs(pf - 0.5f) - 1.f; x = tri + (fsinCycles(pf) - tri) * p1; if (p2 > 0.5f) x = std::tanh(x * (1.f + (p2 - 0.5f) * 8.f)); } break;      // TRI: triangle to sine, then a little push
                        case 9: { auto h = [&](int n) { float q = pf * n; return fsinCycles(q - std::floor(q)); }; x = (h(1) + p1 * h(2) + p2 * 0.8f * h(3) + p1 * 0.5f * h(4) + p2 * 0.4f * h(6)) * 0.55f; } break;      // ORGAN: drawbars
                        case 10: { double& sl = v.ph[12 + k]; float mst = (float)ph; if (mst < fk) sl = 0; sl += fk * (1.f + p1 * 7.f); sl -= std::floor(sl); x = sawBL((float)sl, fk * (1.f + p1 * 7.f)) * (1.f - 0.3f * mst); } break;      // SYNC: a saw reset by the main pitch
                        case 11: { float r = 1.f + p1 * 5.f; float q = pf * r; x = fsinCycles(pf) * fsinCycles(q - std::floor(q)) * 1.6f; if (p2 > 0.5f) x += fsinCycles(pf) * (p2 - 0.5f); } break;      // RING: two sines multiplied
                        case 12: { float kk = 0.01f + 0.9f * p1 * p1; v.pluckLp += ((rndf() * 2.f - 1.f) - v.pluckLp) * kk; v.fLow2 += (v.pluckLp - v.fLow2) * (kk * 1.4f); x = v.fLow2 * (2.5f + 6.f * (1.f - p1)); if (p2 > 0.3f) x *= 0.6f + 0.4f * fsinCycles(pf * (1.f + std::floor(p2 * 4.f)) - std::floor(pf * (1.f + std::floor(p2 * 4.f)))); } break;      // WIND: filtered noise, tuned if wanted
                        case 13: { float lv = std::pow(2.f, 2.f + (1.f - p1) * 6.f); x = sawBL(pf, 0.f); x = std::floor(x * lv + 0.5f) / lv; if (p2 > 0.5f) { float hold = 1.f + std::floor((p2 - 0.5f) * 12.f); float qq = std::floor(pf * hold * 8.f) / (hold * 8.f); x = std::floor(sawBL(qq, 0.f) * lv + 0.5f) / lv; } } break;      // CRUSH: a saw quantised to a few steps
                        case 14: { float w = 0.5f + 0.42f * p1 * fsinCycles((float)std::fmod(v.t * (0.3f + p2 * 5.f), 1.0)); x = sqBL(pf, fk, w); } break;      // PWM: a pulse whose width wobbles
                        case 15: { double& pa = v.ph[4 + k]; double& pb = v.ph[6 + k]; float d3 = 0.002f + p1 * 0.03f; pa += fk * (1.f + d3); if (pa >= 1) pa -= 1; pb += fk * (1.f - d3); if (pb >= 1) pb -= 1; x = (sawBL(pf, fk) + sawBL((float)pa, fk * (1.f + d3)) + sawBL((float)pb, fk * (1.f - d3))) * 0.45f; } break;      // SAW3: three saws pulling apart
                        default: x = macroNew(v, model, fk, pf, p1, p2); break;
                    }
                    s += x;
                }
                s /= nOsc;
                if (in.p[4] > 0.01f) { double& sp = v.ph[10]; sp += fo * 0.5f; if (sp >= 1) sp -= 1; s += sinr(6.2832f * (float)sp) * in.p[4] * 0.8f; }
                if (in.p[6] > 0.01f) s += (rndf() * 2.f - 1.f) * in.p[6] * 0.5f;
                if (in.p[5] > 0.01f) s = std::tanh(s * (1.f + in.p[5] * 6.f)) / (0.6f + in.p[5] * 0.4f);
                sL = sR = s;
            } break;
            case E_FM: {
                float next[4];
                for(int q=0;q<4;q++) {
                    v.fmEnv[q]+=v.fmEnvStep[q];float phaseMod=0.f;
                    for(int j=0;j<4;j++)phaseMod+=v.fmRoute[q][j]*v.fmPrevious[j];
                    v.ph[q]+=v.fmInc[q];v.ph[q]-=std::floor(v.ph[q]);
                    next[q]=(in.fm.op[q].shape ? fmWave(in.fm.op[q].shape, 6.283185307f*(float)v.ph[q]+phaseMod, rndf()) : sinr(6.283185307f*(float)v.ph[q]+phaseMod))*v.fmEnv[q]*in.fm.op[q].level;
                    sL+=next[q]*v.fmOutput[q];
                }
                std::memcpy(v.fmPrevious,next,sizeof next);sR=sL;
            } break;
            case E_HYPER: {
                if (!v.hyInit) { v.hyInit = true; float off[6] = {0}; v.hyCnt = hyperChord(in, 69.f + 12.f * std::log2(std::max(1.f, v.f) / 440.f), off); for (int k = 0; k < v.hyCnt; k++) v.hyMul[k] = std::pow(2.f, off[k] / 12.f); }      // the chord is worked out once, when the note starts
                int nv = 1 + (int)(in.p[3] * 2.99f); float det = 0.001f + v.cp1 * 0.012f, spread = v.cp2; float shape = in.p[4], pw = 0.5f + in.p[5] * 0.4f;
                float accL = 0, accR = 0; int cnt = 0;
                for (int c = 0; c < v.hyCnt; c++) {
                    float ci = inc * v.hyMul[c];
                    for (int u = 0; u < nv; u++) {
                        float off = nv == 1 ? 0.f : (u / (float)(nv - 1) * 2.f - 1.f); float fk = ci * (1.f + off * det); double& ph = v.hyperPhase[c * 3 + u]; ph += fk; if (ph >= 1) ph -= 1;
                        float x = shape < 0.35f ? sawBL((float)ph, fk) : shape > 0.99f ? sqBL((float)ph, fk, pw) : sawBL((float)ph, fk) * (1.f - shape) + sqBL((float)ph, fk, pw) * shape; /* the square is only worked out when it is really wanted */ float pan = off * spread;
                        accL += x * (0.5f - 0.5f * pan); accR += x * (0.5f + 0.5f * pan); cnt++;
                    }
                }
                float norm = 1.f / std::sqrt((float)std::max(1, cnt)); accL *= norm * 1.2f; accR *= norm * 1.2f;
                if (in.p[6] > 0.01f) { double& sp = v.ph[11]; sp += inc * 0.5f; if (sp >= 1) sp -= 1; float sb = sinr(6.2832f * (float)sp) * in.p[6] * 0.6f; accL += sb; accR += sb; }
                if (in.p[7] > 0.01f) { float n = (rndf() * 2.f - 1.f) * in.p[7] * 0.3f; accL += n; accR += n; }
                sL = accL; sR = accR;
            } break;
            case E_DRONE: {
                if (v.drone < 0 || v.sample < 0 || v.sample >= (int)samples.size()) { v.on = false; outL = outR = 0; return; }
                DroneState& d = drones[v.drone]; const int H = DroneState::H; float rate = v.f * v.pitchMul / 261.63f * 0.5f;
                auto request = [&]() { d.jin = in; d.jsample = v.sample; d.jrate = rate; d.state.store(1, std::memory_order_release); };
                if (asyncDrone) {
                    if (d.outPos >= H && d.state.load(std::memory_order_acquire) == 2) { d.cur ^= 1; d.state.store(0, std::memory_order_relaxed); d.outPos = 0; }
                    if (d.outPos < H) { sL = d.bufL[d.cur][d.outPos]; sR = d.bufR[d.cur][d.outPos]; d.outPos++; if (d.outPos == DroneState::PREFETCH && d.state.load() == 0) request(); }
                    else { ++droneStarvedSamples; if (d.state.load() == 0) request(); } // Track starvation without blocking the audio callback.
                } else {
                    if (d.outPos >= H) { droneCompute(d, in, samples[v.sample], rate, d.bufL[d.cur], d.bufR[d.cur]); d.outPos = 0; }
                    sL = d.bufL[d.cur][d.outPos]; sR = d.bufR[d.cur][d.outPos]; d.outPos++;
                }
            } break;
            default: {      // sampler: your own files
                if (v.sample < 0 || v.sample >= (int)samples.size()) { sL = sR = 0; break; }
                const Sample& sm = samples[v.sample]; int N = (int)sm.d.size(); if (N < 4) break;
                int slices = std::max(1, 1 + (int)(in.p[5] * 15.f + 0.5f)); float a0 = v.cp1, len = std::max(0.002f, v.cp2); int s0, s1;
                if (slices > 1) { s0 = (int)((float)v.slice / slices * N); s1 = (int)((float)(v.slice + 1) / slices * N); } else { s0 = std::max(0,std::min(N-4,(int)(a0 * N))); s1 = std::min(N, s0 + (int)(len * N)); }
                s1 = std::max(s0 + 4, std::min(N, s1)); int L = s1 - s0;
                bool rev = in.p[6] > 0.5f; float rate = v.cRate;
                if (t <= 1.5f / sr) v.spos = rev ? L - 1 : 0;
                double pos = v.spos; int loopMode = (int)(in.p[4] * 2.99f);
                if (pos < 0 || pos >= L) { if (loopMode == 0) { v.on = false; outL = outR = 0; return; } pos = std::fmod(pos, (double)L); if (pos < 0) pos += L; v.spos = pos; }
                int i0 = (int)pos; float fr = (float)(pos - i0); int ia = s0 + i0, ib = std::min(s1 - 1, ia + 1);
                float x = sm.d[ia] * (1.f - fr) + sm.d[ib] * fr; v.spos += rev ? -rate : rate;
                if (in.p[7] > 0.01f) x = std::tanh(x * (1.f + in.p[7] * 6.f));
                sL = sR = x;
            }
        }
        if(v.filtOn){float* channels[2]={&sL,&sR};for(int ch=0;ch<2;ch++){float x=*channels[ch],v3=x-v.filterState[ch][1],band=v.filterCoeff[0]*v.filterState[ch][0]+v.filterCoeff[1]*v3,low=v.filterState[ch][1]+v.filterCoeff[1]*v.filterState[ch][0]+v.filterCoeff[2]*v3;
            v.filterState[ch][0]=2*band-v.filterState[ch][0];v.filterState[ch][1]=2*low-v.filterState[ch][1];*channels[ch]=in.ftype==0?low:in.ftype==1?x-v.filterCoeff[3]*band-low:band;}}
        outL = sL * v.envCur * v.gL; outR = sR * v.envCur * v.gR;
    }

    // a voice rendered for a whole block (a stretch of the buffer with no tick inside): the notes' own state stays hot in the cache
    void renderBlock(Voice& v, int n, float* L, float* R, float* RL, float* RR, float* DL, float* DR, float* CL, float* CR) {
        float rs = v.in.revSend, ds = v.in.dlySend, cs = v.in.choSend;
        for (int i = 0; i < n; i++) {
            float a, b; renderVoice(v, a, b); if (!v.on) break;
            L[i] += a; R[i] += b; RL[i] += a * rs; RR[i] += b * rs; DL[i] += a * ds; DR[i] += b * ds; CL[i] += a * cs; CR[i] += b * cs;
        }
    }
    std::vector<float> pv; size_t pvPos = 0; bool pvOn = false;      // a clip played straight to the output (the recorder's editor listens to a take with it); set only while the audio is locked
    void render(float* out, int n) { while (n > 0) { int c = std::min(n, 8192); renderChunk(out, c); if (pvOn) { for (int i = 0; i < c; i++) { if (pvPos >= pv.size()) { pvOn = false; break; } float x = pv[pvPos++] * 0.8f; out[2 * i] += x; out[2 * i + 1] += x; } } out += 2 * c; n -= c; } }      // any length: handled in chunks the work arrays can hold
    void renderChunk(float* out, int n) {
        flushDenormals();
        static float tl[8192], tr[8192], bl[8192], br[8192], cl[8192], cr[8192], dumA[8192], dumB[8192], dumC[8192], dumD[8192], wetL[8192], wetR[8192], rvB[N_RVU][2][8192], dlB[N_DLU][2][8192];
        double spStep = sr * 60.0 / bpm / 4.0; const float mGain = masterGain(), limRel = 1.f - std::exp(-1.f / (0.08f * sr)), glAtk = 1.f - std::exp(-1.f / (0.008f * sr)), glRel = 1.f - std::exp(-1.f / (0.18f * sr)); const int ft = fxTarget.load(); const uint32_t fm = fxHeld.load() | fxLatch.load(); fx.mask = ft < 0 ? fm : 0u; fxF.mask = ft >= 0 ? fm : 0u; fx.rootHz = fxF.rootHz = 55.f * std::pow(2.f, (root - 9) / 12.f) * 2.f; { uint32_t rg = fxRegrab.exchange(0); if (ft < 0) fx.regrab |= rg; else fxF.regrab |= rg; } if (ft >= 0) { std::memcpy(fxF.div, fx.div, sizeof fx.div); std::memcpy(fxF.amt, fx.amt, sizeof fx.amt); } const bool fxBusy = true;
        const float rg = retRev / 0.8f, dg = retDly / 0.8f, cg = retCho / 0.8f;
        int done = 0; int nvoices[N_ENGINE] = {};
        while (done < n) {
            int seg = n - done;
            if (playing) { int toTick = (int)std::ceil(spStep - stepPos); if (toTick < 1) toTick = 1; seg = std::min(seg, toTick); }
            if (playing) for (int f = 0; f < nFloors; f++) seg = std::min(seg, std::max(1, (int)std::ceil(fcd[f])));      // never run past the moment a floor is due to move
            seg = drumLimit(arpLimit(seg));

            if (ft >= 0) { std::memset(tl, 0, sizeof(float) * seg); std::memset(tr, 0, sizeof(float) * seg); }
            std::memset(bl, 0, sizeof(float) * seg); std::memset(br, 0, sizeof(float) * seg); std::memset(wetL, 0, sizeof(float) * seg); std::memset(wetR, 0, sizeof(float) * seg); std::memset(cl, 0, sizeof(float) * seg); std::memset(cr, 0, sizeof(float) * seg);
            if (scopeSlot >= 0) { if ((int)scBlock.size() < seg) scBlock.assign(seg, 0.f); std::fill(scBlock.begin(), scBlock.begin() + seg, 0.f); }
            for (int u = 0; u < N_RVU; u++) if (rvu[u].active) { std::memset(rvB[u][0], 0, sizeof(float) * seg); std::memset(rvB[u][1], 0, sizeof(float) * seg); }
            for (int u = 0; u < N_DLU; u++) if (dlu[u].slot >= 0) { std::memset(dlB[u][0], 0, sizeof(float) * seg); std::memset(dlB[u][1], 0, sizeof(float) * seg); }
            for (auto& v : voices) {
                if (!v.on) continue; int eng = std::min<int>(v.in.engine, N_ENGINE-1); nvoices[eng]++;
                { const Instrument& lv = v.slot >= N_BANK ? scratch : bank[std::max(0, v.slot)]; if (lv.engine == v.in.engine) {      // knobs turned while a note sounds are heard at once (filter, level, pan, the sound's own settings, modulation)
                    v.in.drum=lv.drum;v.in.lfoShape[0]=lv.lfoShape[0];v.in.lfoShape[1]=lv.lfoShape[1];v.in.filterEnv=lv.filterEnv;v.in.lfo1 = lv.lfo1; v.in.lfo2 = lv.lfo2; v.in.lfoSync = lv.lfoSync; v.in.lfoDiv1 = lv.lfoDiv1; v.in.lfoDiv2 = lv.lfoDiv2; v.in.cutoff = lv.cutoff; v.in.res = lv.res; v.in.ftype = lv.ftype; v.in.level = lv.level; v.in.pan = lv.pan; v.in.fm = lv.fm; v.in.revLowCut=lv.revLowCut;v.in.revHighCut=lv.revHighCut;v.in.revSend=lv.revSend; v.in.dlySend=lv.dlySend; v.in.choSend=lv.choSend; for (int q = 0; q < 8; q++) { if (v.in.engine == E_SAMPLER && q == 0) continue; v.in.p[q] = lv.p[q]; } for (int q = 0; q < N_MOD; q++) v.in.mod[q] = lv.mod[q]; } }
                {int slot=std::max(0,std::min(N_BANK,v.slot));v.ph[14]=lfoPh[slot][0];v.ph[15]=lfoPh[slot][1];v.lfoCycle[0]=lfoCycles[slot][0];v.lfoCycle[1]=lfoCycles[slot][1];}
                if(v.rvu>=0){auto& unit=rvu[v.rvu];if(unit.lowCut!=v.in.revLowCut||unit.highCut!=v.in.revHighCut){if(unit.owner==v.slot){unit.lowCut=v.in.revLowCut;unit.highCut=v.in.revHighCut;unit.cuts.configure(unit.lowCut,unit.highCut,sr);}else v.rvu=-1;}}
                if((v.in.dlySend>.004f && v.dlu<0)||(v.in.revSend>.004f && v.rvu<0))assignFx(v);
                auto t0 = std::chrono::steady_clock::now();
                const bool tgt = ft >= 0 && v.flr == ft; float* oL = tgt ? tl : bl; float* oR = tgt ? tr : br; bool tap = v.slot == scopeSlot && scopeSlot >= 0; if (tap) { scTmpL.assign(oL, oL + seg); scTmpR.assign(oR, oR + seg); if ((int)scBlock.size() < seg) scBlock.assign(seg, 0.f); }
                { bool hr = v.rvu >= 0 && rvu[v.rvu].active, hd = v.dlu >= 0 && dlu[v.dlu].slot >= 0; if (hr) rvu[v.rvu].lastUse = frameCounter; if (hd) dlu[v.dlu].lastUse = frameCounter;
                  renderBlock(v, seg, oL, oR, hr ? rvB[v.rvu][0] : dumA, hr ? rvB[v.rvu][1] : dumB, hd ? dlB[v.dlu][0] : dumC, hd ? dlB[v.dlu][1] : dumD, cl, cr); }
                if (tap) for (int i = 0; i < seg; i++) scBlock[i] += 0.5f * ((oL[i] - scTmpL[i]) + (oR[i] - scTmpR[i]));
                profSec[eng] += std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                if (!v.on && v.drone >= 0) { drones[v.drone].used = false; v.drone = -1; }
            }
            if (scopeSlot >= 0) for (int i = 0; i < seg; i++) { scopeI[scopeIW] = scBlock[i]; scopeIW = (scopeIW + 1) & 2047; }
            auto t1 = std::chrono::steady_clock::now(); int na = 0, nd = 0;
            for (int u = 0; u < N_RVU; u++) if (rvu[u].active) {      // every reverb in use runs over its own bus; one unused for a while is released
                if (frameCounter - rvu[u].lastUse > (uint64_t)(sr * 9.f)) { rvu[u].active = false; continue; } na++;
                if(rvu[u].owner>=0 && rvu[u].owner<=N_BANK){const Instrument& owner=rvu[u].owner==N_BANK?scratch:bank[rvu[u].owner];if(owner.used||rvu[u].owner==N_BANK){rvu[u].lowCut=owner.revLowCut;rvu[u].highCut=owner.revHighCut;rvu[u].cuts.configure(owner.revLowCut,owner.revHighCut,sr);}}
                for (int i = 0; i < seg; i++) {float l=rvu[u].r.run(0,rvB[u][0][i]),r=rvu[u].r.run(1,rvB[u][1][i]);rvu[u].cuts.process(l,r);wetL[i]+=l*rg;wetR[i]+=r*rg;} }
            for (int u = 0; u < N_DLU; u++) if (dlu[u].slot >= 0) {      // every sound with a delay has its own line, with its own time and feedback
                if (frameCounter - dlu[u].lastUse > (uint64_t)(sr * 13.f)) { dlu[u].slot = -1; continue; } nd++;
                const Instrument& di = bank[std::min(N_BANK - 1, dlu[u].slot)]; int dn = std::max(100, std::min(dlu[u].d.n - 2, (int)delaySamples(di))); dlu[u].d.fb = std::max(0.f, std::min(0.9f, di.dlyFb)); dlu[u].d.configure(di.delay,delaySamples(di),delaySamples(di,true));
                for (int i = 0; i < seg; i++) { float xl, xr; dlu[u].d.run(dlB[u][0][i], dlB[u][1][i], dn, xl, xr); wetL[i] += xl * dg; wetR[i] += xr * dg; } }
            nRvuActive = na; nDluActive = nd;
            if (ft >= 0 && busFx) busFx(tl, tr, seg);
            for (int i = 0; i < seg; i++) {
                float fxg = 1.f; if (flushFx > 0) { fxg = flushFx / (float)flushTot; if (--flushFx == 0) { for (auto& u : rvu) { u.r.clear(); u.active = false; } for (auto& u : dlu) { u.d.clear(); u.slot = -1; } cho.clear(); } }
                float xcl, xcr; cho.run(cl[i], cr[i], xcl, xcr); bl[i] += xcl * cg; br[i] += xcr * cg;      // the chorus return joins the dry sound
                float wl = wetL[i] * fxg, wr = wetR[i] * fxg;
                float fl_l = 0.f, fl_r = 0.f; if (ft >= 0) { fl_l = tl[i]; fl_r = tr[i]; fxF.process(fl_l, fl_r, bpm); }      // one floor's own sound goes through the glitch pads before it joins the rest
                float oL = (bl[i] + fl_l + wl) * mGain, oR = (br[i] + fl_r + wr) * mGain;
#ifndef LAMINA_NOFX
                if (fxBusy) fx.process(oL, oR, bpm);
#endif
                if (glue > 0.001f) {      // compressor: it follows how loud the mix is and eases the loud parts down, then lifts everything a little to make up for it
                    float pk = std::max(std::fabs(oL), std::fabs(oR)); float aA = glAtk, aR = glRel; envC += (pk - envC) * (pk > envC ? aA : aR);
                    if (--glueCtr <= 0) { glueCtr = 16; float db = 20.f * std::log10(envC + 1e-6f), thr = -9.f - 7.f * glue, over = std::max(0.f, db - thr), ratio = 1.f + glue * 3.f, grdb = over * (1.f - 1.f / ratio); glueTarget = std::pow(10.f, (-grdb + glue * 4.5f) / 20.f); grMeter = std::max(grMeter * 0.9995f, grdb); }
                    glueGain += (glueTarget - glueGain) * 0.01f; oL *= glueGain; oR *= glueGain;
                } else { glueGain = 1.f; grMeter *= 0.999f; }
                float lk = std::max(std::fabs(oL), std::fabs(oR)), need = lk > ceilLvl ? ceilLvl / lk : 1.f;      // limiter: instant when something is too loud, easing back over about 80 ms
                if (need < limG) limG = need; else limG += (1.f - limG) * limRel; oL *= limG; oR *= limG; if (limG < 0.999f) limMeter = std::max(limMeter, 1.f - limG); else limMeter *= 0.9995f;
                out[2 * (done + i)] = std::max(-1.f, std::min(1.f, oL)); out[2 * (done + i) + 1] = std::max(-1.f, std::min(1.f, oR));
                scope[scopeW] = 0.5f * (out[2 * (done + i)] + out[2 * (done + i) + 1]); scopeW = (scopeW + 1) & 2047;
            }
            profSec[N_ENGINE] += std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
            for (int q = 0; q <= N_BANK; q++) { const Instrument& li = q == N_BANK ? scratch : bank[q]; if (q < N_BANK && !li.used) continue; for (int w = 0; w < 2; w++) { double& ph = lfoPh[q][w]; ph += lfoHz(li, w) * (double)seg / sr; double wraps=std::floor(ph);ph-=wraps;lfoCycles[q][w]+=(uint64_t)wraps;lfoVisualCycle[q][w].store(lfoCycles[q][w],std::memory_order_relaxed);lfoVisual[q][w].store((float)ph,std::memory_order_relaxed); } }
            done += seg; frameCounter += seg; drumAdvance(seg);
            if (playing) { stepPos += seg; for (int f = 0; f < nFloors; f++) fcd[f] -= seg; if (stepPos >= spStep) { stepPos -= spStep; beginStep(); runFloors(); endStep(); } else runFloors(); }
            arpRun(seg);
        }
        for (int e = 0; e < N_ENGINE; e++) profNotes[e] += nvoices[e]; profBuffers++;
        for (int f = 0; f < nFloors; f++) lastTrigger[f] *= std::exp(-(float)n / sr * 6.f);
        cbFrames.store(frameCounter, std::memory_order_release); cbNs.store(nowNs(), std::memory_order_release);
    }
};

}  // namespace lam
