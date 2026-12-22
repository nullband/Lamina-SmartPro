// LP_SYNTH engine: an 8-voice analog-modelled polysynth for a handheld, played from a Launchpad Pro.
// Voice: 3 oscillators (+ sub, noise), each a small detuned stack, polyBLEP band-limited, with analog drift and per-voice component tolerance
//        -> stereo Moog-style transistor-ladder filter (saturating, self-oscillating) -> VCA, two exponential ADSRs, two LFOs.
// Effects: ensemble chorus, tape-ish ping-pong delay, large modulated feedback-delay-network reverb, soft output ceiling.
// Everything the panel shows is one entry in kParam (a 0..1 value, mapped to real units for display), so UI, MIDI learn and patches share one table.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <algorithm>
#include <string>
#include <vector>

namespace sy {

constexpr int NV = 8;           // voices
constexpr int MAXUNI = 4;       // detuned copies per oscillator
constexpr int CTRL = 32;        // samples per control step (filter coefficients, LFOs)

// ---------------------------------------------------------------- parameters
enum Param {
    O1_WAVE, O1_OCT, O1_TUNE, O1_PW, O1_LVL,
    O2_WAVE, O2_OCT, O2_TUNE, O2_PW, O2_LVL,
    O3_WAVE, O3_OCT, O3_TUNE, O3_PW, O3_LVL,
    SUBLVL, NOISE, UNI, DETUNE, SPREAD, DRIFT, GLIDE,
    F_CUT, F_RES, F_DRV, F_ENV, F_KEY, F_TYPE,
    FE_A, FE_D, FE_S, FE_R,
    AE_A, AE_D, AE_S, AE_R,
    L1_RATE, L1_SHAPE, L1_PITCH, L1_FILT, L1_PWM, L1_AMP,
    L2_RATE, L2_SHAPE, L2_PITCH, L2_FILT, L2_PWM, L2_PAN,
    T_VEL, T_AFTF, T_AFTV,
    CH_MIX, CH_RATE, CH_DEPTH,
    DL_TIME, DL_FB, DL_TONE, DL_WOW, DL_MIX,
    RV_SIZE, RV_DECAY, RV_TONE, RV_PRE, RV_MIX,
    M_LEVEL, M_TUNE,
    LIFE, T_AFTD, T_AFTA, T_AFTR,      // appended last so older patch files still line up
    L1_DIV, L2_DIV, DL_DIV, DL_MODE,
    ARP_ON, ARP_MODE, ARP_DIV, ARP_OCT, ARP_GATE, ARP_SWING, ARP_HOLD,
    V_MODE, ARP_TAIL, RV_TYPE,
    NP
};

enum Kind { K_LIN, K_EXP, K_TIME, K_STEP, K_BIP, K_PCT };
struct ParamInfo {
    const char* name; const char* group; Kind kind; float def; float lo, hi; int steps; const char* opt[6]; const char* unit;
};
static const char* WAVES[6] = {"SAW", "SQR", "TRI", "SIN", nullptr, nullptr};
static const char* FTYPES[6] = {"LP 24", "LP 12", "BAND", "HIGH", nullptr, nullptr};
static const char* LSHAPES[6] = {"SIN", "TRI", "SAW", "SQR", "S&H", nullptr};
static const char* OCTS[6] = {"-2", "-1", "0", "+1", "+2", nullptr};
static const char* UNIS[6] = {"1", "2", "3", "4", nullptr, nullptr};
#define NOOPT {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr}
static const ParamInfo kParam[NP] = {
    {"WAVE", "OSC 1", K_STEP, 0.0f, 0, 3, 4, {"SAW", "SQR", "TRI", "SIN"}, ""}, {"OCT", "OSC 1", K_STEP, 0.5f, -2, 2, 5, {"-2", "-1", "0", "+1", "+2"}, ""},
    {"TUNE", "OSC 1", K_BIP, 0.5f, -100, 100, 0, NOOPT, "ct"}, {"WIDTH", "OSC 1", K_PCT, 0.5f, 5, 95, 0, NOOPT, "%"}, {"LEVEL", "OSC 1", K_PCT, 0.8f, 0, 100, 0, NOOPT, "%"},
    {"WAVE", "OSC 2", K_STEP, 0.0f, 0, 3, 4, {"SAW", "SQR", "TRI", "SIN"}, ""}, {"OCT", "OSC 2", K_STEP, 0.5f, -2, 2, 5, {"-2", "-1", "0", "+1", "+2"}, ""},
    {"TUNE", "OSC 2", K_BIP, 0.5f, -100, 100, 0, NOOPT, "ct"}, {"WIDTH", "OSC 2", K_PCT, 0.5f, 5, 95, 0, NOOPT, "%"}, {"LEVEL", "OSC 2", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"},
    {"WAVE", "OSC 3", K_STEP, 0.0f, 0, 3, 4, {"SAW", "SQR", "TRI", "SIN"}, ""}, {"OCT", "OSC 3", K_STEP, 0.5f, -2, 2, 5, {"-2", "-1", "0", "+1", "+2"}, ""},
    {"TUNE", "OSC 3", K_BIP, 0.5f, -100, 100, 0, NOOPT, "ct"}, {"WIDTH", "OSC 3", K_PCT, 0.5f, 5, 95, 0, NOOPT, "%"}, {"LEVEL", "OSC 3", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"},
    {"SUB", "MIX", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"}, {"NOISE", "MIX", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"},
    {"UNISON", "VOICE", K_STEP, 0.0f, 1, 4, 4, {"1", "2", "3", "4"}, ""}, {"DETUNE", "VOICE", K_EXP, 0.3f, 0.5f, 40, 0, NOOPT, "ct"},
    {"SPREAD", "VOICE", K_PCT, 0.6f, 0, 100, 0, NOOPT, "%"}, {"DRIFT", "VOICE", K_PCT, 0.3f, 0, 100, 0, NOOPT, "%"}, {"GLIDE", "VOICE", K_TIME, 0.0f, 0.0f, 2.0f, 0, NOOPT, "s"},
    {"CUTOFF", "FILTER", K_EXP, 0.7f, 20, 20000, 0, NOOPT, "Hz"}, {"RESO", "FILTER", K_PCT, 0.15f, 0, 100, 0, NOOPT, "%"}, {"DRIVE", "FILTER", K_PCT, 0.2f, 0, 100, 0, NOOPT, "%"},
    {"ENV", "FILTER", K_BIP, 0.5f, -6, 6, 0, NOOPT, "oct"}, {"KEY", "FILTER", K_PCT, 0.4f, 0, 100, 0, NOOPT, "%"}, {"TYPE", "FILTER", K_STEP, 0.0f, 0, 3, 4, {"LP 24", "LP 12", "BAND", "HIGH"}, ""},
    {"ATTACK", "FILTER ENV", K_TIME, 0.1f, 0.001f, 10, 0, NOOPT, "s"}, {"DECAY", "FILTER ENV", K_TIME, 0.4f, 0.005f, 10, 0, NOOPT, "s"},
    {"SUSTAIN", "FILTER ENV", K_PCT, 0.5f, 0, 100, 0, NOOPT, "%"}, {"RELEASE", "FILTER ENV", K_TIME, 0.4f, 0.005f, 15, 0, NOOPT, "s"},
    {"ATTACK", "AMP ENV", K_TIME, 0.1f, 0.001f, 10, 0, NOOPT, "s"}, {"DECAY", "AMP ENV", K_TIME, 0.4f, 0.005f, 10, 0, NOOPT, "s"},
    {"SUSTAIN", "AMP ENV", K_PCT, 0.8f, 0, 100, 0, NOOPT, "%"}, {"RELEASE", "AMP ENV", K_TIME, 0.4f, 0.005f, 15, 0, NOOPT, "s"},
    {"RATE", "LFO 1", K_EXP, 0.4f, 0.03f, 25, 0, NOOPT, "Hz"}, {"SHAPE", "LFO 1", K_STEP, 0.0f, 0, 4, 5, {"SIN", "TRI", "SAW", "SQR", "S&H"}, ""},
    {"PITCH", "LFO 1", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"}, {"FILTER", "LFO 1", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"}, {"WIDTH", "LFO 1", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"}, {"AMP", "LFO 1", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"},
    {"RATE", "LFO 2", K_EXP, 0.3f, 0.03f, 25, 0, NOOPT, "Hz"}, {"SHAPE", "LFO 2", K_STEP, 1.0f, 0, 4, 5, {"SIN", "TRI", "SAW", "SQR", "S&H"}, ""},
    {"PITCH", "LFO 2", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"}, {"FILTER", "LFO 2", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"}, {"WIDTH", "LFO 2", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"}, {"PAN", "LFO 2", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"},
    {"VELOCITY", "TOUCH", K_PCT, 0.5f, 0, 100, 0, NOOPT, "%"}, {"PRESS>FILT", "TOUCH", K_BIP, 0.5f, -6, 6, 0, NOOPT, "oct"}, {"PRESS>VIB", "TOUCH", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"},
    {"MIX", "CHORUS", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"}, {"RATE", "CHORUS", K_EXP, 0.35f, 0.1f, 4, 0, NOOPT, "Hz"}, {"DEPTH", "CHORUS", K_PCT, 0.5f, 0, 100, 0, NOOPT, "%"},
    {"TIME", "DELAY", K_EXP, 0.55f, 40, 1200, 0, NOOPT, "ms"}, {"FEEDBACK", "DELAY", K_PCT, 0.4f, 0, 95, 0, NOOPT, "%"}, {"TONE", "DELAY", K_EXP, 0.55f, 600, 12000, 0, NOOPT, "Hz"},
    {"WOW", "DELAY", K_PCT, 0.2f, 0, 100, 0, NOOPT, "%"}, {"MIX", "DELAY", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"},
    {"SIZE", "REVERB", K_PCT, 0.6f, 0, 100, 0, NOOPT, "%"}, {"DECAY", "REVERB", K_TIME, 0.55f, 0.3f, 20, 0, NOOPT, "s"}, {"TONE", "REVERB", K_EXP, 0.55f, 800, 14000, 0, NOOPT, "Hz"},
    {"PREDELAY", "REVERB", K_PCT, 0.1f, 0, 200, 0, NOOPT, "ms"}, {"MIX", "REVERB", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"},
    {"LEVEL", "MASTER", K_PCT, 0.7f, 0, 100, 0, NOOPT, "%"}, {"TUNE", "MASTER", K_BIP, 0.5f, -50, 50, 0, NOOPT, "ct"},
    {"LIFE", "LIFE", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"}, {"PRESS>WIDE", "TOUCH", K_PCT, 0.3f, 0, 100, 0, NOOPT, "%"}, {"PRESS>SWELL", "TOUCH", K_PCT, 0.25f, 0, 100, 0, NOOPT, "%"}, {"PRESS>BLOOM", "TOUCH", K_PCT, 0.25f, 0, 100, 0, NOOPT, "%"},
    {"SYNC", "LFO 1", K_STEP, 0.0f, 0, 19, 20, NOOPT, "div"}, {"SYNC", "LFO 2", K_STEP, 0.0f, 0, 19, 20, NOOPT, "div"}, {"SYNC", "DELAY", K_STEP, 0.0f, 0, 19, 20, NOOPT, "div"},
    {"MODE", "DELAY", K_STEP, 0.0f, 0, 3, 4, {"PING", "STEREO", "MONO", "DUAL"}, ""},
    {"ARP", "ARP", K_STEP, 0.0f, 0, 1, 2, {"OFF", "ON"}, ""}, {"MODE", "ARP", K_STEP, 0.0f, 0, 5, 6, {"UP", "DOWN", "UP-DN", "RANDOM", "ORDER", "CHORD"}, ""},
    {"RATE", "ARP", K_STEP, 16.f / 18.f, 0, 18, 19, NOOPT, "divs"}, {"OCTAVES", "ARP", K_STEP, 0.0f, 1, 4, 4, {"1", "2", "3", "4"}, ""},
    {"GATE", "ARP", K_PCT, 0.3f, 5, 200, 0, NOOPT, "%"}, {"SWING", "ARP", K_PCT, 0.0f, 0, 60, 0, NOOPT, "%"}, {"HOLD", "ARP", K_STEP, 0.0f, 0, 1, 2, {"OFF", "ON"}, ""},
    {"MODE", "VOICE", K_STEP, 0.0f, 0, 2, 3, {"POLY", "MONO", "LEGATO"}, ""},
    {"TAIL", "ARP", K_PCT, 0.0f, 0, 100, 0, NOOPT, "%"},
    {"TYPE", "REVERB", K_STEP, 0.0f, 0, 3, 4, {"HALL", "ROOM", "PLATE", "SPACE"}, ""},
};
// clock divisions: index 0 is FREE (the dialled-in value); the arpeggiator's list starts at index 1
static const char* DIVNAME[20] = {"FREE", "32 BARS", "16 BARS", "8 BARS", "4 BARS", "2 BARS", "1 BAR", "1/2.", "1/2", "1/2T", "1/4.", "1/4", "1/4T", "1/8.", "1/8", "1/8T", "1/16.", "1/16", "1/16T", "1/32"};
static const float DIVBEATS[20] = {0.f, 128.f, 64.f, 32.f, 16.f, 8.f, 4.f, 3.f, 2.f, 4.f / 3.f, 1.5f, 1.f, 2.f / 3.f, 0.75f, 0.5f, 1.f / 3.f, 0.375f, 0.25f, 1.f / 6.f, 0.125f};      // tempo sync runs from 1/32 up to 32 bars

// n (0..1) -> real value in the parameter's own unit (stepped parameters give the step number from lo)
inline float mapParam(int i, float n) {
    const ParamInfo& p = kParam[i]; n = std::min(1.f, std::max(0.f, n));
    switch (p.kind) {
        case K_LIN: case K_BIP: case K_PCT: return p.lo + (p.hi - p.lo) * n;
        case K_EXP: return p.lo * std::pow(p.hi / p.lo, n);
        case K_TIME: { float a = std::max(p.lo, 0.0005f); return p.lo <= 0.f ? p.hi * n * n * n : a * std::pow(p.hi / a, n); }      // a zero minimum (glide) is a cubic from 0
        case K_STEP: { int s = (int)std::lround(n * (p.steps - 1)); return p.lo + s; }
    }
    return 0;
}
inline int stepOf(int i, float n) { const ParamInfo& p = kParam[i]; return std::min(p.steps - 1, std::max(0, (int)std::lround(std::min(1.f, std::max(0.f, n)) * (p.steps - 1)))); }
inline std::string display(int i, float n) {
    const ParamInfo& p = kParam[i]; char b[40];
    if (p.kind == K_STEP) { int s = stepOf(i, n); if (p.opt[0]) return p.opt[s] ? p.opt[s] : "?"; if (!strcmp(p.unit, "div")) return DIVNAME[s]; if (!strcmp(p.unit, "divs")) return DIVNAME[s + 1]; return "?"; }
    float v = mapParam(i, n);
    if (p.kind == K_TIME) { if (v < 0.01f) snprintf(b, sizeof b, "%.1f ms", v * 1000); else if (v < 1.f) snprintf(b, sizeof b, "%d ms", (int)std::lround(v * 1000)); else snprintf(b, sizeof b, "%.2f s", v); return b; }
    if (!strcmp(p.unit, "Hz")) { if (v >= 1000) snprintf(b, sizeof b, "%.2f kHz", v / 1000); else if (v >= 100) snprintf(b, sizeof b, "%d Hz", (int)std::lround(v)); else snprintf(b, sizeof b, "%.1f Hz", v); return b; }
    if (!strcmp(p.unit, "ms")) { snprintf(b, sizeof b, "%d ms", (int)std::lround(v)); return b; }
    if (!strcmp(p.unit, "oct")) { snprintf(b, sizeof b, "%+.1f oct", v); return b; }
    if (!strcmp(p.unit, "ct")) { if (p.kind == K_BIP) snprintf(b, sizeof b, "%+d ct", (int)std::lround(v)); else snprintf(b, sizeof b, "%.1f ct", v); return b; }
    snprintf(b, sizeof b, "%d%s", (int)std::lround(v), p.unit); return b;
}

// Saved values from builds before the sync lists reached 32 bars (17 / 16 steps) -> the same musical division in the new lists (3 longer entries were added after FREE)
inline void migrateOldDivs(float* v, int count) {      // count: how many parameters the old file held (later ones are already at the new defaults)
    auto mv = [&](int p, int oldSteps, bool hasFree) { if (p >= count) return; int oi = (int)std::lround(std::min(1.f, std::max(0.f, v[p])) * (oldSteps - 1)); if (hasFree && oi == 0) { v[p] = 0.f; return; } int ni = oi + 3; int newSteps = oldSteps + 3; v[p] = (float)ni / (float)(newSteps - 1); };
    mv(L1_DIV, 17, true); mv(L2_DIV, 17, true); mv(DL_DIV, 17, true); mv(ARP_DIV, 16, false);
}
// ---------------------------------------------------------------- small pieces
static inline float fastTanh(float x) { x = std::max(-3.f, std::min(3.f, x)); float x2 = x * x; return x * (27.f + x2) / (27.f + 9.f * x2); }
static inline float softClip(float x) { float a = std::fabs(x); if (a < .75f) return x; float s = x < 0 ? -1.f : 1.f; return s * (.75f + .25f * fastTanh((a - .75f) / .25f)); }
struct Rng { uint32_t s = 22222; inline uint32_t u() { s = s * 1664525u + 1013904223u; return s; } inline float f() { return (u() >> 8) * (1.f / 8388608.f) - 1.f; } inline float f01() { return (u() >> 8) * (1.f / 16777216.f); } };
static inline float expCoef(float seconds, float sr) { return 1.f - std::exp(-1.f / (std::max(seconds, 1e-5f) * sr)); }
static inline float fastExp2(float x) {      // 2^x to about 1e-5, without a library call
    x = std::max(-60.f, std::min(60.f, x)); float fl = std::floor(x); float f = x - fl; int i = (int)fl;
    float p = 1.f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f + f * (0.00961813f + f * 0.00133336f)))); union { float f; int32_t b; } u; u.f = p; u.b += (i << 23); return u.f;
}
static inline void enableFlushToZero() {      // denormal numbers (the tail of a long reverb, a ringing filter) are very slow on ARM: flush them to zero
#if defined(__aarch64__)
    uint64_t fpcr; asm volatile("mrs %0, fpcr" : "=r"(fpcr)); fpcr |= (1ull << 24); asm volatile("msr fpcr, %0" :: "r"(fpcr));
#elif defined(__SSE__)
    unsigned int csr = __builtin_ia32_stmxcsr(); __builtin_ia32_ldmxcsr(csr | 0x8040);
#endif
}
struct OnePole { float z = 0; inline float lp(float x, float a) { z += a * (x - z); return z; } };

static float gSin[4097]; static bool gSinInit = false;
static inline void initTables() { if (gSinInit) return; for (int i = 0; i <= 4096; i++) gSin[i] = std::sin(2.0 * M_PI * i / 4096.0); gSinInit = true; }
static inline float sinTab(float p) { float x = p * 4096.f; int i = (int)x; float f = x - i; return gSin[i] + (gSin[i + 1] - gSin[i]) * f; }
static inline float polyBlep(float t, float dt) { if (t < dt) { t /= dt; return t + t - t * t - 1.f; } if (t > 1.f - dt) { t = (t - 1.f) / dt; return t * t + t + t + 1.f; } return 0.f; }
static inline float polyBlamp(float t, float dt) { if (t < dt) { t = t / dt - 1.f; return -1.f / 3.f * t * t * t; } if (t > 1.f - dt) { t = (t - 1.f) / dt + 1.f; return 1.f / 3.f * t * t * t; } return 0.f; }

// one oscillator sample; p in [0,1), dt = frequency / sample rate; wave 0 saw, 1 pulse, 2 triangle, 3 sine
static inline float oscSample(int wave, float p, float dt, float pw) {
    switch (wave) {
        case 0: return 2.f * p - 1.f - polyBlep(p, dt);
        case 1: { float v = p < pw ? 1.f : -1.f; v += polyBlep(p, dt); float q = p - pw; if (q < 0) q += 1.f; v -= polyBlep(q, dt); return v; }
        case 2: { float v = 2.f * std::fabs(2.f * p - 1.f) - 1.f; v -= 8.f * dt * polyBlamp(p, dt); float q = p + .5f; if (q >= 1.f) q -= 1.f; v += 8.f * dt * polyBlamp(q, dt); return v; }
        default: return sinTab(p);
    }
}

// ---------------------------------------------------------------- the ladder (zero-delay feedback, saturating input and stage nonlinearity)
struct LadCoef { float G, w3, w2, w1, w0, k, inv, drive; int type; };
static inline float cubicSat(float u) { u = std::max(-1.5f, std::min(1.5f, u)); return u - 0.148148f * u * u * u; }      // a smooth ceiling at +-1 without a division (tanh-like)
static inline LadCoef ladCoef(float g, float k, float drive, int type) {
    LadCoef c; c.G = g / (1.f + g); float o = 1.f - c.G, G2 = c.G * c.G, G4 = G2 * G2; c.w3 = G2 * c.G * o; c.w2 = G2 * o; c.w1 = c.G * o; c.w0 = o; c.k = k; c.inv = 1.f / (1.f + k * G4); c.drive = drive; c.type = type; return c;
}
struct Ladder {
    float s[4] = {0, 0, 0, 0};
    // zero-delay-feedback 4-pole: the resonance feedback is solved in one step from the stages' stored states; the input and the first stage saturate
    inline float run(float x, const LadCoef& c) {
        float S = c.w3 * s[0] + c.w2 * s[1] + c.w1 * s[2] + c.w0 * s[3];
        float u = (x * c.drive - c.k * S) * c.inv; float in = cubicSat(u); float G = c.G;
        float y1 = G * (in - s[0]) + s[0]; s[0] = y1 + G * (in - s[0]);
        float in2 = y1 * (1.f - 0.06f * y1 * y1);      // a touch of per-stage compression: the transistor pairs round off before the loop does
        float y2 = G * (in2 - s[1]) + s[1]; s[1] = y2 + G * (in2 - s[1]);
        float y3 = G * (y2 - s[2]) + s[2]; s[2] = y3 + G * (y2 - s[2]);
        float y4 = G * (y3 - s[3]) + s[3]; s[3] = y4 + G * (y3 - s[3]);
        switch (c.type) {
            case 0: return y4;
            case 1: return y2 * 1.15f;
            case 2: return (y2 - y4) * 2.2f;
            default: return (in - 4.f * y1 + 6.f * y2 - 4.f * y3 + y4) * 0.9f;
        }
    }
};

// ---------------------------------------------------------------- envelope: exponential segments like an RC network
struct Env {
    enum { IDLE, ATK, DEC, SUS, REL } st = IDLE; float v = 0;
    void gate(bool on) { if (on) st = ATK; else if (st != IDLE) st = REL; }
    inline float tick(float ca, float cd, float sus, float cr) {
        switch (st) {
            case ATK: v += (1.25f - v) * ca; if (v >= 1.f) { v = 1.f; st = DEC; } break;
            case DEC: v += (sus - v) * cd; if (std::fabs(v - sus) < 1e-4f) { v = sus; st = SUS; } break;
            case SUS: v = sus; break;
            case REL: v += (0.f - v) * cr; if (v < 1.5e-4f) { v = 0; st = IDLE; } break;
            default: v = 0;
        }
        return v;
    }
};

struct ArpNoteT { int n = 0, v = 0; };
// ---------------------------------------------------------------- voice
struct Voice {
    bool on = false, gate = false, held = false; int note = 60; float vel = 0, polyPress = 0; uint32_t age = 0;
    float phase[3][MAXUNI]; float subPhase = 0; float pitch = 60.f;      // pitch: the gliding note number
    Env fe, ae; Ladder lad[2];
    float driftState[3] = {0, 0, 0}, driftTarget[3] = {0, 0, 0}; int driftCount = 0;
    float tolCut = 1.f, tolLvl = 1.f, tolPitch = 0.f;      // per-voice component tolerance, fixed for the voice's life
    float pink[3] = {0, 0, 0}; float dcX[2] = {0, 0}, dcY[2] = {0, 0};      // DC blockers ahead of the filter (a pulse with a narrow width is mostly DC)
    float fenvOut = 0, aenvOut = 0;
    float lifeW = 0, lifeT = 0; int lifeCnt = 0; float ramp = 1.f, gain = -1.f, pressS = 0.f, arpRel = 0.f;      // arpRel: seconds, when the arpeggiator's gate closes the note with its own short release      // ramp: a 5 ms fade-in so a new note never starts with a step      // LIFE: this voice's own slow wander
};

// ---------------------------------------------------------------- effects
struct DelayLine {
    std::vector<float> b; int mask = 0, w = 0;
    void init(int pow2) { b.assign(pow2, 0.f); mask = pow2 - 1; w = 0; }
    inline void push(float x) { b[w] = x; w = (w + 1) & mask; }
    inline float read(float d) const { float rp = (float)w - 1.f - d; int i = (int)std::floor(rp); float f = rp - i; int a = i & mask, c = (i + 1) & mask; return b[a] + (b[c] - b[a]) * f; }
};
struct Allpass { std::vector<float> b; int w = 0; float g = .6f; void init(int n, float gg) { b.assign(n, 0.f); w = 0; g = gg; } inline float run(float x) { float d = b[w]; float y = d - g * x; b[w] = x + g * d; w = (w + 1) % (int)b.size(); return y; } };

struct Chorus {      // string-ensemble style: three modulated lines, phases 120 degrees apart, a gentle high cut
    DelayLine dl[2]; float ph = 0; OnePole lpL, lpR;
    void init() { dl[0].init(2048); dl[1].init(2048); }
    float lpc = 0.5f; void prepare(float sr) { lpc = 1.f - std::exp(-6.2831853f * 8500.f / sr); }
    inline void run(float inL, float inR, float rate, float depthMs, float sr, float& oL, float& oR) {
        ph += rate / sr; if (ph >= 1.f) ph -= 1.f;
        float m = (inL + inR) * .5f; dl[0].push(m); dl[1].push(m);
        float base = 0.011f * sr, dep = depthMs * 0.001f * sr; float p2 = ph + 0.33333f, p3 = ph + 0.66667f; if (p2 >= 1.f) p2 -= 1.f; if (p3 >= 1.f) p3 -= 1.f;
        float t1 = base + dep * sinTab(ph), t2 = base + dep * sinTab(p2), t3 = base + dep * sinTab(p3);
        float l = dl[0].read(t1) * .6f + dl[0].read(t2) * .4f, r = dl[1].read(t3) * .6f + dl[1].read(t2) * .4f;
        oL = lpL.lp(l, lpc); oR = lpR.lp(r, lpc);
    }
};

struct PingDelay {
    DelayLine dl[2]; OnePole tone[2], hp[2]; float wowPh = 0; Rng rng; float wowRand = 0, wowRandT = 0; int wowCnt = 0;
    void init() { dl[0].init(1 << 17); dl[1].init(1 << 17); }
    float lpc = 0.5f, hpc = 0.01f; void prepare(float toneHz, float sr) { lpc = 1.f - std::exp(-6.2831853f * toneHz / sr); hpc = 1.f - std::exp(-6.2831853f * 110.f / sr); }
    inline void run(float inL, float inR, float timeMs, float fb, float toneHz, float wow, float sr, int mode, float& oL, float& oR) {
        (void)toneHz; if (--wowCnt <= 0) { wowCnt = (int)(sr * 0.12f); wowRandT = rng.f(); }
        wowRand += (wowRandT - wowRand) * 0.002f; wowPh += 0.55f / sr; if (wowPh >= 1.f) wowPh -= 1.f;
        float mod = (sinTab(wowPh) * 0.6f + wowRand * 0.4f) * wow * 0.0016f * sr;      // up to ~1.6 ms of wobble
        float d = timeMs * 0.001f * sr; float dL = d + mod, dR = (mode == 0 || mode == 3) ? d * 0.75f - mod : d - mod; if (mode == 2) dR = dL;
        float yl = dl[0].read(std::max(2.f, dL)), yr = dl[1].read(std::max(2.f, dR));
        if (mode == 0) {      // ping-pong: each side feeds the other
            float fl = tone[0].lp(yr, lpc), fr = tone[1].lp(yl, lpc); fl -= hp[0].lp(fl, hpc); fr -= hp[1].lp(fr, hpc);
            dl[0].push(fastTanh((inL + inR) * 0.5f + fl * fb)); dl[1].push(fastTanh(fr * fb)); oL = yl; oR = yr;
        } else if (mode == 2) {      // mono: one line, the same in both ears
            float fl = tone[0].lp(yl, lpc); fl -= hp[0].lp(fl, hpc); dl[0].push(fastTanh((inL + inR) * 0.5f + fl * fb)); dl[1].push(0.f); oL = yl; oR = yl;
        } else {      // stereo (equal times) and dual (right at three quarters): each side feeds itself
            float fl = tone[0].lp(yl, lpc), fr = tone[1].lp(yr, lpc); fl -= hp[0].lp(fl, hpc); fr -= hp[1].lp(fr, hpc);
            dl[0].push(fastTanh(inL + fl * fb)); dl[1].push(fastTanh(inR + fr * fb)); oL = yl; oR = yr;
        }
    }
};

struct Reverb {      // 8-line feedback delay network, Householder mixing, modulated lines, input diffusion, predelay
    static constexpr int N = 8; DelayLine line[N]; float state[N]; OnePole damp[N]; Allpass apL[4], apR[4]; DelayLine pre[2];
    float modPh[N]; float sr = 48000.f; OnePole inLp[2];
    static constexpr int base[N] = {1087, 1283, 1499, 1693, 1951, 2179, 2381, 2617};
    void init(float rate) {
        sr = rate; float k = rate / 48000.f;
        for (int i = 0; i < N; i++) { line[i].init(1 << 14); state[i] = 0; modPh[i] = (float)i / N; }
        static const int apl[4] = {142, 107, 379, 277}, apr[4] = {149, 113, 389, 283};
        for (int i = 0; i < 4; i++) { apL[i].init((int)(apl[i] * k) + 1, .6f); apR[i].init((int)(apr[i] * k) + 1, .6f); }
        pre[0].init(1 << 14); pre[1].init(1 << 14);
    }
    float gA[N], lenA[N], dampA = 0.5f, pdS = 1.f, modDepth = 3.f;
    float tS = 1.f, tT = 1.f, tM = 1.f, tP = 0.f;      // the type's character (line length, brightness, modulation, extra predelay), slewed so a change never clicks
    void prepare(float size, float decaySec, float toneHz, float preMs, int type = 0) {      // once per block: the per-line gains, lengths and filter coefficient
        static const float TS[4] = {1.f, 0.42f, 0.62f, 1.7f}, TT[4] = {1.f, 1.15f, 1.6f, 0.55f}, TM[4] = {1.f, 0.5f, 1.5f, 2.0f}, TP[4] = {0.f, 0.f, 0.f, 60.f};
        float ta = 1.f - std::exp(-32.f / (0.15f * sr)); tS += (TS[type] - tS) * ta; tT += (TT[type] - tT) * ta; tM += (TM[type] - tM) * ta; tP += (TP[type] - tP) * ta; toneHz = std::min(toneHz * tT, sr * 0.4f); preMs += tP;
        float k = sr / 48000.f; float sc = (0.45f + size * 2.4f) * k * tS;
        for (int i = 0; i < N; i++) { lenA[i] = base[i] * sc; gA[i] = std::pow(10.f, -3.f * (lenA[i] / sr) / std::max(decaySec, 0.1f)); }      // gain per pass for a 60 dB decay of decaySec
        dampA = 1.f - std::exp(-6.2831853f * toneHz / sr); pdS = std::max(1.f, preMs * 0.001f * sr); modDepth = (3.f + size * 6.f) * k * tM;
    }
    inline void run(float inL, float inR, float& oL, float& oR) {
        pre[0].push(inL); pre[1].push(inR); float l = pre[0].read(pdS), r = pre[1].read(pdS);
        l = inLp[0].lp(l, 0.55f); r = inLp[1].lp(r, 0.55f);
        for (int i = 0; i < 4; i++) { l = apL[i].run(l); r = apR[i].run(r); }
        float sum = 0; float y[N];
        for (int i = 0; i < N; i++) {
            modPh[i] += (0.07f + 0.013f * i) / sr; if (modPh[i] >= 1.f) modPh[i] -= 1.f;
            float len = lenA[i] + sinTab(modPh[i]) * modDepth;
            y[i] = damp[i].lp(line[i].read(std::max(2.f, len)), dampA) * gA[i]; sum += y[i];
        }
        float mixk = sum * (2.f / N);
        for (int i = 0; i < N; i++) { float in = (i & 1) ? r : l; line[i].push(y[i] - mixk + in * 0.5f); }
        oL = (y[0] - y[2] + y[4] - y[6]) * 0.55f; oR = (y[1] - y[3] + y[5] - y[7]) * 0.55f;
    }
};

// ---------------------------------------------------------------- the synth
struct Synth {
    float sr = 48000.f; float p[NP]; float ps[NP];      // p: targets (0..1, from the panel / MIDI), ps: smoothed values used for audio
    Voice v[NV]; uint32_t ageCounter = 0;
    float bend = 0, modWheel = 0, chanPress = 0; bool sustain = false; int lastNote = 60;
    float lfo1 = 0, lfo2 = 0, lfo1Ph = 0, lfo2Ph = 0, snh1 = 0, snh1T = 0, snh2 = 0, snh2T = 0; Rng rng;
    Chorus chorus; PingDelay delay; Reverb rev; float autoPh = 0;
    float clockBpm = 0;      // > 0 when a MIDI clock is being received (the delay can lock to it later)
    float meterL = 0, meterR = 0; int active = 0; float limGain = 1.f;
    float gw[6] = {0,0,0,0,0,0}, gwT[6] = {0,0,0,0,0,0}; int gwC[6] = {0,0,0,0,0,0}; float bloomS = 0.f;      // LIFE: slow shared wanderers; bloom: smoothed pressure
    float bpm = 120.f; float dlTimeS = 0.f;      // global tempo (set from the settings page); dlTimeS: the delay time, slewed like a tape head
    ArpNoteT arpList[16]; int arpCnt = 0, arpPhys = 0, arpStep = 0, arpOutN = 0, arpOut[24]; float arpRem[24]; float arpAcc = 0.f, arpCurLen = 1.f; bool arpGateOn = false, arpWasOn = false;
    int swapPhase = 0; float swapGain = 1.f;      // patch change: 1 = fading out (panel values held), 2 = fading in

    void init(float rate) {
        initTables(); sr = rate; for (int i = 0; i < NP; i++) p[i] = ps[i] = kParam[i].def;
        for (int i = 0; i < NV; i++) { v[i] = Voice(); v[i].tolCut = 1.f + 0.015f * rng.f(); v[i].tolLvl = 1.f + 0.02f * rng.f(); v[i].tolPitch = 1.5f * rng.f(); }
        chorus.init(); delay.init(); rev.init(rate);
    }
    void setParam(int i, float n) { if (i >= 0 && i < NP) p[i] = std::min(1.f, std::max(0.f, n)); }
    void beginSwap() { swapPhase = 1; }
    void snap() { for (int i = 0; i < NP; i++) ps[i] = p[i]; }

    // ---- MIDI
    bool arpEnabled() const { return p[ARP_ON] > 0.5f; }
    void arpSync() { bool on = arpEnabled(); if (on == arpWasOn) return; arpWasOn = on; allOff(); arpCnt = arpPhys = 0; arpOutN = 0; arpGateOn = false; arpStep = 0; }
    void noteOn(int n, int velocity) {
        if (velocity <= 0) { noteOff(n); return; }
        arpSync();
        if (arpEnabled()) {      // the arpeggiator collects the held notes and plays them itself
            bool hold = p[ARP_HOLD] > 0.5f; if (hold && arpPhys == 0) arpCnt = 0; arpPhys++;
            int at = -1; for (int i = 0; i < arpCnt; i++) if (arpList[i].n == n) at = i;
            if (at >= 0) arpList[at].v = velocity; else if (arpCnt < 16) { if (arpCnt == 0) { arpAcc = 1e9f; arpStep = 0; } arpList[arpCnt].n = n; arpList[arpCnt].v = velocity; arpCnt++; }
            return;
        }
        vNoteOn(n, velocity);
    }
    void noteOff(int n) {
        arpSync();
        if (arpEnabled()) { if (arpPhys > 0) arpPhys--; if (p[ARP_HOLD] < 0.5f) for (int i = 0; i < arpCnt; i++) if (arpList[i].n == n) { for (int k = i; k + 1 < arpCnt; k++) arpList[k] = arpList[k + 1]; arpCnt--; break; } return; }
        vNoteOff(n);
    }
    int voiceCap = NV, uniCap = MAXUNI;      // CPU savers (the host sets them): at most this many voices / unison copies
    int monoStack[16]; int monoN = 0; int lastVMode = 0;
    void vNoteOn(int n, int velocity) {
        for (int i = 0; i < NV; i++) if (v[i].note == n) v[i].arpRel = 0.f;
        int vm = stepOf(V_MODE, p[V_MODE]); if (vm != lastVMode) { lastVMode = vm; allOff(); monoN = 0; }
        if (vm > 0) {      // one voice: a new note slides from the last (set GLIDE); legato does not restart the envelopes while a note is held
            for (int i = 0; i < monoN; i++) if (monoStack[i] == n) { for (int k = i; k + 1 < monoN; k++) monoStack[k] = monoStack[k + 1]; monoN--; break; }
            if (monoN < 16) monoStack[monoN++] = n; Voice& x = v[0]; bool sounding = x.on && x.gate;
            if (!sounding) { x.pitch = (mapParam(GLIDE, p[GLIDE]) < 0.002f || !x.on) ? (mapParam(GLIDE, p[GLIDE]) < 0.002f ? (float)n : (float)lastNote) : x.pitch; x.on = true; x.gate = true; x.held = true; x.note = n; x.vel = velocity / 127.f; x.age = ++ageCounter; x.polyPress = 0;
                if (!x.on || x.ae.st == Env::IDLE) { x.ramp = 0.f; x.gain = -1.f; x.pressS = 0.f; for (int o = 0; o < 3; o++) for (int u = 0; u < MAXUNI; u++) x.phase[o][u] = rng.f01(); x.lad[0] = Ladder(); x.lad[1] = Ladder(); x.fe = Env(); x.ae = Env(); }
                x.fe.gate(true); x.ae.gate(true); }
            else { x.note = n; x.vel = velocity / 127.f; x.held = true; if (vm == 1) { x.fe.gate(true); x.ae.gate(true); } if (mapParam(GLIDE, p[GLIDE]) < 0.002f) x.pitch = (float)n; }
            lastNote = n; return;
        }
        int pick = -1; for (int i = 0; i < NV; i++) if (v[i].on && v[i].note == n) pick = i;
        if (pick < 0) for (int i = 0; i < voiceCap; i++) if (!v[i].on) { pick = i; break; }
        if (pick < 0) { uint32_t best = 0xFFFFFFFFu; for (int i = 0; i < voiceCap; i++) if (!v[i].gate && v[i].age < best) { best = v[i].age; pick = i; } }
        if (pick < 0) { uint32_t best = 0xFFFFFFFFu; for (int i = 0; i < voiceCap; i++) if (v[i].age < best) { best = v[i].age; pick = i; } }
        Voice& x = v[pick]; bool fresh = !x.on;
        x.arpRel = 0.f; if (fresh) { x.ramp = 0.f; x.gain = -1.f; x.pressS = 0.f; } x.on = true; x.gate = true; x.held = true; x.note = n; x.vel = velocity / 127.f; x.polyPress = 0; x.age = ++ageCounter;
        float glide = mapParam(GLIDE, p[GLIDE]); if (glide < 0.002f) x.pitch = (float)n; else if (fresh) x.pitch = (float)lastNote;      // with glide on, a new note slides from the last one
        if (fresh) { int U = 1 + stepOf(UNI, p[UNI]); for (int o = 0; o < 3; o++) for (int u = 0; u < MAXUNI; u++) x.phase[o][u] = (U > 1 || o > 0) ? rng.f01() : 0.f; x.subPhase = 0; x.lad[0] = Ladder(); x.lad[1] = Ladder(); x.fe = Env(); x.ae = Env(); }
        x.fe.gate(true); x.ae.gate(true); lastNote = n;
    }
    void vNoteOff(int n) {
        if (lastVMode > 0) {
            int at = -1; for (int i = 0; i < monoN; i++) if (monoStack[i] == n) at = i; if (at < 0) return; bool wasTop = at == monoN - 1; for (int k = at; k + 1 < monoN; k++) monoStack[k] = monoStack[k + 1]; monoN--; Voice& x = v[0];
            if (monoN > 0) { if (wasTop) { x.note = monoStack[monoN - 1]; if (mapParam(GLIDE, p[GLIDE]) < 0.002f) x.pitch = (float)x.note; if (lastVMode == 1) { x.fe.gate(true); x.ae.gate(true); } } }
            else if (x.on) { x.held = false; if (!sustain) { x.gate = false; x.fe.gate(false); x.ae.gate(false); } }
            return;
        }
        for (int i = 0; i < NV; i++) if (v[i].on && v[i].note == n && v[i].held) { v[i].held = false; if (!sustain) { v[i].gate = false; v[i].fe.gate(false); v[i].ae.gate(false); } } }
    void allOff() { arpCnt = arpPhys = 0; arpOutN = 0; arpGateOn = false; for (int i = 0; i < NV; i++) if (v[i].on) { v[i].gate = false; v[i].held = false; v[i].fe.gate(false); v[i].ae.gate(false); } }
    void panic() { for (int i = 0; i < NV; i++) v[i] = Voice(); }
    void setSustain(bool on) { sustain = on; if (!on) for (int i = 0; i < NV; i++) if (v[i].on && !v[i].held && v[i].gate) { v[i].gate = false; v[i].fe.gate(false); v[i].ae.gate(false); } }
    void setBend(int value14) { bend = (value14 - 8192) / 8192.f; }
    void setPressure(int val) { chanPress = val / 127.f; }
    void setPolyPressure(int n, int val) { for (int i = 0; i < NV; i++) if (v[i].on && v[i].note == n) v[i].polyPress = val / 127.f; }
    void setModWheel(int val) { modWheel = val / 127.f; }

    // ---- audio
    void render(float* outL, float* outR, int n) {
        int done = 0;
        arpSync(); while (done < n) { int m = std::min(CTRL, n - done); stepArp(m); block(outL + done, outR + done, m); done += m; }
    }

private:
    void arpNoteOff(int note) {      // the gate closes: the note ends with the arp's own release (TAIL), not the patch's long one
        vNoteOff(note); float tail = p[ARP_TAIL]; float sec = 0.012f + tail * tail * 3.f;
        for (int i = 0; i < NV; i++) if (v[i].on && v[i].note == note && !v[i].gate) v[i].arpRel = sec;
    }
    void arpRelease() { for (int i = 0; i < arpOutN; i++) arpNoteOff(arpOut[i]); arpOutN = 0; arpGateOn = false; }
    void arpExpire(int n) { int w = 0; for (int i = 0; i < arpOutN; i++) { arpRem[i] -= (float)n; if (arpRem[i] <= 0.f) arpNoteOff(arpOut[i]); else { arpOut[w] = arpOut[i]; arpRem[w] = arpRem[i]; w++; } } arpOutN = w; arpGateOn = arpOutN > 0; }
    void arpAdd(int note, float len) { int w = 0; for (int i = 0; i < arpOutN; i++) if (arpOut[i] != note) { arpOut[w] = arpOut[i]; arpRem[w] = arpRem[i]; w++; } arpOutN = w; if (arpOutN < 24) { arpOut[arpOutN] = note; arpRem[arpOutN] = len; arpOutN++; } arpGateOn = true; }
    void stepArp(int n) {
        if (!arpEnabled()) return;
        if (p[ARP_HOLD] < 0.5f && arpPhys == 0 && arpCnt > 0) arpCnt = 0;      // hold released with nothing pressed: the latched notes go
        float b = std::max(20.f, std::min(300.f, bpm)); float L = DIVBEATS[1 + stepOf(ARP_DIV, p[ARP_DIV])] * 60.f / b * sr; float swing = mapParam(ARP_SWING, p[ARP_SWING]) * 0.01f; float gate = mapParam(ARP_GATE, p[ARP_GATE]) * 0.01f;
        arpExpire(n);
        if (arpAcc >= arpCurLen) {
            arpAcc = arpAcc > 1e8f ? 0.f : arpAcc - arpCurLen;
            if (arpCnt > 0) {
                arpCurLen = std::max(64.f, L * (1.f + ((arpStep & 1) ? -swing : swing) * 0.5f)); int mode = stepOf(ARP_MODE, p[ARP_MODE]); int O = 1 + stepOf(ARP_OCT, p[ARP_OCT]);
                ArpNoteT s[16]; for (int i = 0; i < arpCnt; i++) s[i] = arpList[i]; if (mode != 4) std::sort(s, s + arpCnt, [](const ArpNoteT& a, const ArpNoteT& c) { return a.n < c.n; });
                int S = arpCnt * O; auto at = [&](int i) { ArpNoteT r = s[i % arpCnt]; r.n += 12 * (i / arpCnt); return r; }; int idx = 0;
                switch (mode) { case 1: idx = S - 1 - arpStep % S; break; case 2: { int per = std::max(1, 2 * S - 2); int k = arpStep % per; idx = k < S ? k : per - k; break; } case 3: idx = (int)(rng.u() % (uint32_t)S); break; default: idx = arpStep % S; break; }
                if (mode == 5) { int oc = arpStep % O; for (int i = 0; i < arpCnt; i++) { int nn = std::min(127, s[i].n + 12 * oc); vNoteOn(nn, s[i].v); arpAdd(nn, gate * arpCurLen); } }
                else { ArpNoteT r = at(idx); r.n = std::min(127, r.n); vNoteOn(r.n, r.v); arpAdd(r.n, gate * arpCurLen); }
                arpStep++;
            } else arpCurLen = std::max(64.f, L);
        }
        arpAcc += (float)n;
    }
    inline float lfoWave(int shape, float ph, float& snh, float& snhT, bool wrapped) {
        switch (shape) {
            case 0: return std::sin(6.2831853f * ph);
            case 1: return ph < .5f ? 4.f * ph - 1.f : 3.f - 4.f * ph;
            case 2: return 1.f - 2.f * ph;
            case 3: return ph < .5f ? 1.f : -1.f;
            default: if (wrapped) snhT = rng.f(); snh += (snhT - snh) * 0.02f; return snh;
        }
    }

    void block(float* outL, float* outR, int n) {
        // smooth the panel values (~12 ms) so no knob ever zippers
        if (swapPhase == 1 && swapGain <= 0.0005f) { snap(); panic(); chorus.init(); delay.init(); rev.init(sr); dlTimeS = 0.f; limGain = 1.f; arpCnt = arpPhys = 0; arpOutN = 0; arpGateOn = false; swapPhase = 2; }      // silent now: swap the whole sound under the mute
        float a = 1.f - std::exp(-(float)n / (0.012f * sr)); if (swapPhase != 1) for (int i = 0; i < NP; i++) ps[i] += (p[i] - ps[i]) * a;
        const float* q = ps;
        // ---- LFOs (global, free running)
        const int d1 = stepOf(L1_DIV, p[L1_DIV]), d2 = stepOf(L2_DIV, p[L2_DIV]); const float bps = std::max(20.f, std::min(300.f, bpm)) / 60.f;
        float r1 = d1 > 0 ? bps / DIVBEATS[d1] : mapParam(L1_RATE, q[L1_RATE]), r2 = d2 > 0 ? bps / DIVBEATS[d2] : mapParam(L2_RATE, q[L2_RATE]); bool w1 = false, w2 = false;
        lfo1Ph += r1 * n / sr; if (lfo1Ph >= 1.f) { lfo1Ph -= 1.f; w1 = true; } lfo2Ph += r2 * n / sr; if (lfo2Ph >= 1.f) { lfo2Ph -= 1.f; w2 = true; }
        lfo1 = lfoWave(stepOf(L1_SHAPE, q[L1_SHAPE]), lfo1Ph, snh1, snh1T, w1); lfo2 = lfoWave(stepOf(L2_SHAPE, q[L2_SHAPE]), lfo2Ph, snh2, snh2T, w2);
        float vibWheel = modWheel * 0.35f;      // the mod wheel brings in pitch vibrato from LFO 1 on top of whatever the panel asks
        float l1p = q[L1_PITCH] + vibWheel, l2p = q[L2_PITCH];
        float pressVib = q[T_AFTV];
        const float tuneCents = mapParam(M_TUNE, q[M_TUNE]);
        const float life = q[LIFE]; { static const float tau[6] = {2.5f, 3.5f, 5.f, 4.f, 6.f, 3.f}; for (int k = 0; k < 6; k++) { if (--gwC[k] <= 0) { gwC[k] = (int)(sr / n * tau[k] * 1.5f * (0.6f + rng.f01())); gwT[k] = rng.f(); } gw[k] += (gwT[k] - gw[k]) * (1.f - std::exp(-(float)n / (tau[k] * sr))); } }
        const float lifeA = 1.f - std::exp(-(float)n / (2.5f * sr)); const float pressA = 1.f - std::exp(-(float)n / (0.03f * sr)); const float aftD = q[T_AFTD], aftA = q[T_AFTA]; float bloom = 0.f;
        const int U = std::min(uniCap, 1 + stepOf(UNI, q[UNI])); const float detCents = mapParam(DETUNE, q[DETUNE]) * (1.f + life * 0.6f * gw[1]); const float spread = std::min(1.f, q[SPREAD] * (1.f + life * 0.3f * gw[3])); const float driftAmt = q[DRIFT];
        const float baseCut = mapParam(F_CUT, q[F_CUT]); const float res = q[F_RES]; const float drive = 1.f + q[F_DRV] * 3.5f; const float envOct = mapParam(F_ENV, q[F_ENV]);
        const float keyAmt = q[F_KEY]; const int ftype = stepOf(F_TYPE, q[F_TYPE]); const float aftOct = mapParam(T_AFTF, q[T_AFTF]); const float velSens = q[T_VEL];
        const float glideT = mapParam(GLIDE, q[GLIDE]); const float glideCoef = glideT < 0.002f ? 1.f : expCoef(glideT * 0.35f, sr / n);
        const float feA = expCoef(mapParam(FE_A, q[FE_A]) / 1.8f, sr), feD = expCoef(mapParam(FE_D, q[FE_D]) / 3.f, sr), feS = q[FE_S], feR = expCoef(mapParam(FE_R, q[FE_R]) / 3.f, sr);
        const float aeA = expCoef(mapParam(AE_A, q[AE_A]) / 1.8f, sr), aeD = expCoef(mapParam(AE_D, q[AE_D]) / 3.f, sr), aeS = q[AE_S], aeR = expCoef(mapParam(AE_R, q[AE_R]) / 3.f, sr);
        int wave[3] = {stepOf(O1_WAVE, q[O1_WAVE]), stepOf(O2_WAVE, q[O2_WAVE]), stepOf(O3_WAVE, q[O3_WAVE])};
        float octv[3] = {mapParam(O1_OCT, q[O1_OCT]), mapParam(O2_OCT, q[O2_OCT]), mapParam(O3_OCT, q[O3_OCT])};
        float tune[3] = {mapParam(O1_TUNE, q[O1_TUNE]), mapParam(O2_TUNE, q[O2_TUNE]), mapParam(O3_TUNE, q[O3_TUNE])};
        float pwBase[3] = {mapParam(O1_PW, q[O1_PW]) * .01f, mapParam(O2_PW, q[O2_PW]) * .01f, mapParam(O3_PW, q[O3_PW]) * .01f};
        float lvl[3] = {q[O1_LVL], q[O2_LVL], q[O3_LVL]}; const float subLvl = q[SUBLVL] * .35f, noiseLvl = q[NOISE] * .25f;
        float uniGain = 1.f / std::sqrt((float)U);
        float pwmMod = q[L1_PWM] * lfo1 + q[L2_PWM] * lfo2 + life * 0.6f * gw[2];
        float ampMod = (1.f - q[L1_AMP] * (0.5f + 0.5f * lfo1) * 0.9f) * (1.f + 0.10f * life * gw[5]);
        // pan law per unison copy
        float panL[MAXUNI], panR[MAXUNI]; for (int u = 0; u < U; u++) { float pos = U > 1 ? ((float)u / (U - 1) * 2.f - 1.f) * spread : 0.f; float th = (pos * .5f + .5f) * 1.5707963f; panL[u] = std::cos(th); panR[u] = std::sin(th); }
        float bufL[CTRL], bufR[CTRL]; for (int i = 0; i < n; i++) bufL[i] = bufR[i] = 0.f;
        active = 0;
        for (int vi = 0; vi < NV; vi++) {
            Voice& x = v[vi]; if (!x.on) continue; active++;
            x.pitch += ((float)x.note - x.pitch) * glideCoef;
            // slow analog drift: each oscillator wanders a few cents on its own
            if (--x.driftCount <= 0) { x.driftCount = (int)(sr / n * 0.5f * (0.6f + rng.f01())); for (int o = 0; o < 3; o++) x.driftTarget[o] = rng.f() * 4.f; }
            for (int o = 0; o < 3; o++) x.driftState[o] += (x.driftTarget[o] - x.driftState[o]) * (1.f - std::exp(-(float)n / (0.8f * sr)));
            float pressRaw = std::max(chanPress, x.polyPress); bloom = std::max(bloom, pressRaw); x.pressS += (pressRaw - x.pressS) * pressA; float press = x.pressS;      // pad pressure arrives in steps: smoothed, so it never clicks
            if (--x.lifeCnt <= 0) { x.lifeCnt = (int)(sr / n * (2.f + 5.f * rng.f01())); x.lifeT = rng.f(); } x.lifeW += (x.lifeT - x.lifeW) * lifeA;
            float fenv = x.fe.v, aenv = x.ae.v;
            // envelopes advance across the block; their values at the block's end drive the filter for the whole block (16 samples ~ 0.3 ms)
            const float aeRv = x.arpRel > 0.f ? std::max(aeR, expCoef(x.arpRel / 3.f, sr)) : aeR, feRv = x.arpRel > 0.f ? std::max(feR, expCoef(x.arpRel / 3.f, sr)) : feR;
            float aenvStart = aenv; for (int i = 0; i < n; i++) { fenv = x.fe.tick(feA, feD, feS, feRv); aenv = x.ae.tick(aeA, aeD, aeS, aeRv); }
            x.fenvOut = fenv; x.aenvOut = aenv;
            if (x.ae.st == Env::IDLE && !x.gate) { x.on = false; continue; }
            float velAmp = (1.f - velSens * (1.f - x.vel)) * (1.f + aftA * press * 1.5f);      // velocity sensitivity: 0 = every note equal, 1 = full range
            float velCut = velSens * (x.vel - 0.7f) * 1.5f;
            // pitch (in semitones) common to the voice
            float semiBase = x.pitch + (bend * 2.f) + tuneCents * 0.01f + x.tolPitch * 0.01f + (l1p * lfo1 + l2p * lfo2) * 0.5f + pressVib * press * lfo1 * 0.5f + life * x.lifeW * 0.03f;
            // filter cutoff for this block
            float cutOct = envOct * (fenv - 0.0f) + keyAmt * (x.pitch - 60.f) / 12.f + aftOct * press + velCut + life * (0.8f * x.lifeW + 0.5f * gw[0]) + (q[L1_FILT] * lfo1 + q[L2_FILT] * lfo2) * 2.0f;
            float cut = baseCut * x.tolCut * fastExp2(cutOct);
            cut = std::min(std::max(cut, 16.f), sr * 0.42f);
            float g = std::tan(3.14159265f * cut / sr);
            float k = res * 4.15f; LadCoef lc = ladCoef(g, k, drive, ftype); const bool stereoF = U > 1 && spread > 0.02f;
            // oscillator increments for this block
            float inc[3][MAXUNI]; float pw[3];
            for (int o = 0; o < 3; o++) {
                pw[o] = std::min(.95f, std::max(.05f, pwBase[o] + pwmMod * 0.4f));
                if (lvl[o] <= 0.001f) continue;
                for (int u = 0; u < U; u++) {
                    float off = U > 1 ? ((float)u / (U - 1) * 2.f - 1.f) * (detCents * (1.f + aftD * press * 3.f) + aftD * press * 5.f) : 0.f;
                    float semi = semiBase + octv[o] * 12.f + tune[o] * 0.01f + off * 0.01f + (x.driftState[o] * driftAmt) * 0.01f;
                    inc[o][u] = 440.f * fastExp2((semi - 69.f) * (1.f / 12.f)) / sr;
                    inc[o][u] = std::min(inc[o][u], 0.45f);
                }
            }
            float subInc = 440.f * fastExp2((semiBase - 12.f - 69.f) * (1.f / 12.f)) / sr;
            float ampStep = (aenv - aenvStart) / n; float aenvI = aenvStart; float gI = x.gain < 0.f ? velAmp : x.gain; const float gStep = (velAmp - gI) / n; x.gain = velAmp;
            float noiseTone = 0.f; (void)noiseTone; const float rampStep = 1.f / (0.005f * sr);
            for (int i = 0; i < n; i++) {
                float sL = 0, sR = 0;
                for (int o = 0; o < 3; o++) {
                    if (lvl[o] <= 0.001f) continue; float lv = lvl[o] * uniGain * x.tolLvl * 0.15f;
                    for (int u = 0; u < U; u++) {
                        float& ph = x.phase[o][u]; ph += inc[o][u]; if (ph >= 1.f) ph -= 1.f;
                        float s = oscSample(wave[o], ph, inc[o][u], pw[o]) * lv; sL += s * panL[u]; sR += s * panR[u];
                    }
                }
                if (subLvl > 0.001f) { x.subPhase += subInc; if (x.subPhase >= 1.f) x.subPhase -= 1.f; float s = sinTab(x.subPhase) * subLvl; sL += s * .7071f; sR += s * .7071f; }
                if (noiseLvl > 0.001f) { float w = rng.f(); x.pink[0] = 0.99765f * x.pink[0] + w * 0.0990460f; x.pink[1] = 0.96300f * x.pink[1] + w * 0.2965164f; x.pink[2] = 0.57000f * x.pink[2] + w * 1.0526913f; float pk = (x.pink[0] + x.pink[1] + x.pink[2] + w * 0.1848f) * 0.25f; sL += pk * noiseLvl; sR += pk * noiseLvl * 0.93f; }
                { const float rr = 0.99869f; float yl0 = sL - x.dcX[0] + rr * x.dcY[0]; x.dcX[0] = sL; x.dcY[0] = yl0; sL = yl0; float yr0 = sR - x.dcX[1] + rr * x.dcY[1]; x.dcX[1] = sR; x.dcY[1] = yr0; sR = yr0; }
                sL += 1e-9f; sR -= 1e-9f;
                float yl = x.lad[0].run(sL, lc), yr = stereoF ? x.lad[1].run(sR, lc) : yl;
                aenvI += ampStep; gI += gStep; float amp = aenvI * gI * x.ramp; if (x.ramp < 1.f) x.ramp = std::min(1.f, x.ramp + rampStep);
                bufL[i] += yl * amp; bufR[i] += yr * amp;
            }
        }
        // ---- master chain: auto-pan, ensemble chorus, delay, reverb, ceiling
        const float master = q[M_LEVEL] * q[M_LEVEL] * 3.0f;
        const float chMix = q[CH_MIX], chRate = mapParam(CH_RATE, q[CH_RATE]), chDepthMs = 0.4f + q[CH_DEPTH] * 5.5f;
        const float dlMix = q[DL_MIX], dlTimeT = (stepOf(DL_DIV, p[DL_DIV]) > 0) ? std::max(20.f, std::min(1900.f, DIVBEATS[stepOf(DL_DIV, p[DL_DIV])] * 1000.f / bps)) : mapParam(DL_TIME, q[DL_TIME]), dlFb = mapParam(DL_FB, q[DL_FB]) * 0.01f, dlTone = mapParam(DL_TONE, q[DL_TONE]), dlWow = q[DL_WOW];
        bloomS += (bloom - bloomS) * 0.004f;
        if (dlTimeS <= 0.f) dlTimeS = dlTimeT; dlTimeS += (dlTimeT - dlTimeS) * (1.f - std::exp(-(float)n / (0.06f * sr))); const float dlTime = dlTimeS; const int dlMode = stepOf(DL_MODE, p[DL_MODE]);
        const float rvMix = std::min(1.f, q[RV_MIX] * (1.f + 0.3f * life * gw[4]) + q[T_AFTR] * bloomS * 0.5f), rvSize = q[RV_SIZE], rvDecay = mapParam(RV_DECAY, q[RV_DECAY]), rvTone = mapParam(RV_TONE, q[RV_TONE]), rvPre = mapParam(RV_PRE, q[RV_PRE]);
        float panAmt = q[L2_PAN] * lfo2 * 0.6f;
        chorus.prepare(sr); delay.prepare(dlTone, sr); rev.prepare(rvSize, rvDecay, rvTone, rvPre, stepOf(RV_TYPE, p[RV_TYPE]));
        for (int i = 0; i < n; i++) {
            float l = bufL[i] * ampMod, r = bufR[i] * ampMod;
            if (panAmt != 0.f) { float th = (panAmt * .5f + .5f) * 1.5707963f; float ml = std::cos(th) * 1.41421f, mr = std::sin(th) * 1.41421f; float m = (l + r) * .5f; l = l + (m * ml - l) * std::fabs(panAmt); r = r + (m * mr - r) * std::fabs(panAmt); }
#ifndef LP_NOCHO
            if (chMix > 0.001f) { float cl, cr; chorus.run(l, r, chRate, chDepthMs, sr, cl, cr); l = l * (1.f - chMix * 0.45f) + cl * chMix * 0.9f; r = r * (1.f - chMix * 0.45f) + cr * chMix * 0.9f; }
#endif
#ifndef LP_NODLY
            if (dlMix > 0.001f) { float dl, dr; delay.run(l, r, dlTime, dlFb, dlTone, dlWow, sr, dlMode, dl, dr); l += dl * dlMix; r += dr * dlMix; }
#endif
#ifndef LP_NOREV
            if (rvMix > 0.001f) { float rl, rr; rev.run(l, r, rl, rr); l = l * (1.f - rvMix * 0.25f) + rl * rvMix * 0.8f; r = r * (1.f - rvMix * 0.25f) + rr * rvMix * 0.8f; }
#endif
            l *= master; r *= master; { float pk = std::max(std::fabs(l), std::fabs(r)); float need = pk > 0.9f ? 0.9f / pk : 1.f; if (need < limGain) limGain = need; else limGain += (need - limGain) * 0.00012f; l *= limGain; r *= limGain; }      // a gentle limiter first: dense chords duck a little instead of distorting
            if (swapPhase == 1) { swapGain -= 1.f / (0.010f * sr); if (swapGain < 0.f) swapGain = 0.f; }
            else if (swapPhase == 2) { swapGain += 1.f / (0.025f * sr); if (swapGain >= 1.f) { swapGain = 1.f; swapPhase = 0; } }
            if (swapPhase) { float g = swapGain * swapGain * (3.f - 2.f * swapGain); l *= g; r *= g; }
            l = softClip(l); r = softClip(r);
            outL[i] = l; outR[i] = r; meterL = std::max(meterL * 0.9995f, std::fabs(l)); meterR = std::max(meterR * 0.9995f, std::fabs(r));
        }
    }
};

}  // namespace sy
