// factory patches. Values are written in real units (Hz, ms, ct, %) and converted to the panel's 0..1 range.
#pragma once
#include "engine.hpp"
namespace sy {

#include "presets_levels.hpp"

inline float unmap(int i, float real) {
    const ParamInfo& p = kParam[i];
    switch (p.kind) {
        case K_LIN: case K_BIP: case K_PCT: return (real - p.lo) / (p.hi - p.lo);
        case K_EXP: return std::log(real / p.lo) / std::log(p.hi / p.lo);
        case K_TIME: { if (p.lo <= 0.f) return std::cbrt(std::max(0.f, real) / p.hi); float a = std::max(p.lo, 0.0005f); return std::log(std::max(real, a) / a) / std::log(p.hi / a); }
        case K_STEP: return p.steps > 1 ? (real - p.lo) / (float)(p.steps - 1) : 0.f;
    }
    return 0.f;
}

enum Category { C_PADS, C_STRINGS, C_KEYS, C_PLUCKS, C_BASS, C_LEADS, C_DRONES, C_TEXTURES, N_CAT };
static const char* kCatName[N_CAT] = {"PADS", "STRINGS", "KEYS", "PLUCKS", "BASS", "LEADS", "DRONES", "TEXTURES"};
struct Patch { char name[24]; float v[NP]; uint8_t cc[NP]; uint8_t cat; uint8_t pad_[3]; };      // cat: which category it lives in      // v: panel values 0..1; cc: the controller learned for each knob (255 = none)

struct PatchBuilder {
    Patch p;
    explicit PatchBuilder(const char* name) { memset(&p, 0, sizeof p); snprintf(p.name, sizeof p.name, "%s", name); for (int i = 0; i < NP; i++) { p.v[i] = kParam[i].def; p.cc[i] = 255; } }
    PatchBuilder& s(int i, float real) { p.v[i] = std::min(1.f, std::max(0.f, unmap(i, real))); return *this; }
    PatchBuilder& n(int i, float norm) { p.v[i] = norm; return *this; }
    PatchBuilder& c(int cat) { p.cat = (uint8_t)cat; return *this; }
    Patch done() const { return p; }
};

inline Patch initPatch(const char* name, int cat) { PatchBuilder b(name); b.c(cat); b.s(O1_WAVE, 0).s(O1_LVL, 80).s(F_CUT, 3500).s(F_RES, 10).s(F_ENV, 0.f).s(AE_A, 0.01f).s(AE_D, 0.4f).s(AE_S, 100).s(AE_R, 0.3f).s(M_LEVEL, 60); return b.done(); }      // a clean start: one saw, filter mostly open, no effects

// waves: 0 saw 1 square 2 triangle 3 sine.  octaves: -2..2.  times in seconds.
inline std::vector<Patch> factoryPatches() {
    std::vector<Patch> v;
    using B = PatchBuilder;
    // 1. a warm Moog-ish brass-less pad: three saws, a sub, slow filter swell
    v.push_back(B("WARM PAD").s(O1_WAVE, 0).s(O1_LVL, 80).s(O2_WAVE, 0).s(O2_LVL, 80).s(O2_TUNE, 7).s(O3_WAVE, 1).s(O3_OCT, -1).s(O3_LVL, 55).s(O3_PW, 35)
        .s(SUBLVL, 40).s(UNI, 3).s(DETUNE, 9).s(SPREAD, 85).s(DRIFT, 55).s(F_CUT, 900).s(F_RES, 18).s(F_DRV, 25).s(F_ENV, 2.2f).s(F_KEY, 45)
        .s(FE_A, 1.4f).s(FE_D, 2.5f).s(FE_S, 45).s(FE_R, 2.0f).s(AE_A, 0.9f).s(AE_D, 1.5f).s(AE_S, 85).s(AE_R, 2.4f)
        .s(L1_RATE, 0.18f).s(L1_SHAPE, 1).s(L1_FILT, 14).s(L2_RATE, 0.35f).s(L2_PAN, 30).s(CH_MIX, 45).s(CH_RATE, 0.45f).s(CH_DEPTH, 55).s(DL_TIME, 420).s(DL_FB, 38).s(DL_TONE, 2600).s(DL_MIX, 18)
        .s(RV_SIZE, 70).s(RV_DECAY, 5.5f).s(RV_TONE, 5500).s(RV_PRE, 30).s(RV_MIX, 38).s(M_LEVEL, 43).c(C_PADS).done());
    // 2. warm analog Moog bass: saw + square an octave down, short punchy filter envelope
    v.push_back(B("MOOG BASS").s(O1_WAVE, 0).s(O1_OCT, -1).s(O1_LVL, 90).s(O2_WAVE, 1).s(O2_OCT, -1).s(O2_TUNE, -6).s(O2_LVL, 70).s(O2_PW, 42).s(SUBLVL, 55).s(UNI, 1).s(DRIFT, 30)
        .s(F_CUT, 260).s(F_RES, 38).s(F_DRV, 45).s(F_ENV, 3.2f).s(F_KEY, 35).s(FE_A, 0.003f).s(FE_D, 0.28f).s(FE_S, 12).s(FE_R, 0.25f).s(AE_A, 0.004f).s(AE_D, 0.5f).s(AE_S, 78).s(AE_R, 0.22f)
        .s(CH_MIX, 0).s(RV_MIX, 10).s(RV_DECAY, 1.2f).s(M_LEVEL, 89).c(C_BASS).done());
    // 3. felt-soft pluck for Frahm-style arpeggios: tri + saw, fast decay, a little echo
    v.push_back(B("SOFT PLUCK").s(O1_WAVE, 2).s(O1_LVL, 85).s(O2_WAVE, 0).s(O2_OCT, 1).s(O2_LVL, 28).s(O2_TUNE, 4).s(UNI, 2).s(DETUNE, 5).s(SPREAD, 50).s(DRIFT, 25)
        .s(F_CUT, 700).s(F_RES, 12).s(F_DRV, 15).s(F_ENV, 3.6f).s(F_KEY, 70).s(FE_A, 0.002f).s(FE_D, 0.32f).s(FE_S, 6).s(FE_R, 0.4f).s(AE_A, 0.002f).s(AE_D, 0.55f).s(AE_S, 0).s(AE_R, 0.45f)
        .s(T_VEL, 70).s(CH_MIX, 22).s(CH_DEPTH, 40).s(DL_TIME, 375).s(DL_FB, 42).s(DL_TONE, 3200).s(DL_MIX, 30).s(RV_SIZE, 55).s(RV_DECAY, 3.2f).s(RV_TONE, 6500).s(RV_MIX, 26).s(M_LEVEL, 100).c(C_PLUCKS).done());
    // 4. huge ambient swell: slow attack, wide, long reverb, resonance shimmer in the filter
    v.push_back(B("SLOW TIDE").s(O1_WAVE, 0).s(O1_LVL, 70).s(O2_WAVE, 0).s(O2_OCT, 1).s(O2_LVL, 45).s(O2_TUNE, -9).s(O3_WAVE, 3).s(O3_OCT, 1).s(O3_LVL, 40).s(UNI, 4).s(DETUNE, 14).s(SPREAD, 100).s(DRIFT, 70)
        .s(F_CUT, 520).s(F_RES, 26).s(F_DRV, 20).s(F_ENV, 3.0f).s(F_KEY, 55).s(FE_A, 3.8f).s(FE_D, 5.f).s(FE_S, 55).s(FE_R, 4.f).s(AE_A, 2.6f).s(AE_D, 3.f).s(AE_S, 90).s(AE_R, 5.5f)
        .s(L1_RATE, 0.09f).s(L1_SHAPE, 0).s(L1_FILT, 22).s(L2_RATE, 0.13f).s(L2_PAN, 45).s(CH_MIX, 55).s(CH_RATE, 0.3f).s(CH_DEPTH, 70).s(DL_TIME, 640).s(DL_FB, 52).s(DL_TONE, 2300).s(DL_WOW, 40).s(DL_MIX, 24)
        .s(RV_SIZE, 100).s(RV_DECAY, 13.f).s(RV_TONE, 5000).s(RV_PRE, 45).s(RV_MIX, 52).s(M_LEVEL, 53).c(C_PADS).done());
    // 5. glassy keys: sine + tri at 2x, bell-like, with a touch of chorus
    v.push_back(B("GLASS KEYS").s(O1_WAVE, 3).s(O1_LVL, 80).s(O2_WAVE, 2).s(O2_OCT, 1).s(O2_LVL, 35).s(O2_TUNE, 3).s(O3_WAVE, 3).s(O3_OCT, 2).s(O3_LVL, 22).s(UNI, 2).s(DETUNE, 4).s(SPREAD, 60)
        .s(F_CUT, 3800).s(F_RES, 8).s(F_ENV, 1.2f).s(F_KEY, 60).s(FE_A, 0.002f).s(FE_D, 0.6f).s(FE_S, 20).s(FE_R, 0.8f).s(AE_A, 0.003f).s(AE_D, 1.6f).s(AE_S, 25).s(AE_R, 0.9f).s(T_VEL, 75)
        .s(CH_MIX, 30).s(DL_TIME, 500).s(DL_FB, 36).s(DL_MIX, 20).s(RV_SIZE, 75).s(RV_DECAY, 4.2f).s(RV_MIX, 34).s(M_LEVEL, 80).c(C_KEYS).done());
    // 6. dark brass-ish lead: two saws, detuned, filter bite on attack, glide
    v.push_back(B("DARK LEAD").s(O1_WAVE, 0).s(O1_LVL, 85).s(O2_WAVE, 0).s(O2_LVL, 85).s(O2_TUNE, 11).s(O3_WAVE, 1).s(O3_OCT, -1).s(O3_LVL, 40).s(O3_PW, 30).s(UNI, 2).s(DETUNE, 6).s(SPREAD, 55).s(DRIFT, 40).s(GLIDE, 0.07f)
        .s(F_CUT, 500).s(F_RES, 30).s(F_DRV, 40).s(F_ENV, 3.4f).s(F_KEY, 50).s(FE_A, 0.012f).s(FE_D, 0.45f).s(FE_S, 35).s(FE_R, 0.35f).s(AE_A, 0.01f).s(AE_D, 0.4f).s(AE_S, 85).s(AE_R, 0.35f)
        .s(L1_RATE, 5.2f).s(L1_SHAPE, 0).s(L1_PITCH, 0).s(T_AFTV, 40).s(T_AFTF, 1.8f).s(CH_MIX, 20).s(DL_TIME, 330).s(DL_FB, 32).s(DL_MIX, 22).s(RV_SIZE, 55).s(RV_DECAY, 2.6f).s(RV_MIX, 24).s(M_LEVEL, 75).c(C_LEADS).done());
    // 7. string-machine: PWM pulses with ensemble chorus
    v.push_back(B("ENSEMBLE").s(O1_WAVE, 1).s(O1_PW, 38).s(O1_LVL, 80).s(O2_WAVE, 0).s(O2_LVL, 60).s(O2_TUNE, -8).s(UNI, 3).s(DETUNE, 7).s(SPREAD, 80).s(DRIFT, 45)
        .s(F_CUT, 3000).s(F_RES, 6).s(F_ENV, 0.6f).s(F_KEY, 60).s(FE_A, 0.5f).s(FE_D, 1.f).s(FE_S, 80).s(FE_R, 1.f).s(AE_A, 0.55f).s(AE_D, 1.2f).s(AE_S, 88).s(AE_R, 1.4f)
        .s(L1_RATE, 0.45f).s(L1_SHAPE, 1).s(L1_PWM, 35).s(CH_MIX, 75).s(CH_RATE, 0.6f).s(CH_DEPTH, 60).s(RV_SIZE, 65).s(RV_DECAY, 3.8f).s(RV_MIX, 30).s(M_LEVEL, 43).c(C_STRINGS).done());
    // 8. sub drone: a very slow, dark bed
    v.push_back(B("SUB DRONE").s(O1_WAVE, 2).s(O1_OCT, -1).s(O1_LVL, 90).s(O2_WAVE, 0).s(O2_OCT, -2).s(O2_LVL, 50).s(O2_TUNE, 5).s(SUBLVL, 60).s(UNI, 2).s(DETUNE, 6).s(SPREAD, 70).s(DRIFT, 80)
        .s(F_CUT, 380).s(F_RES, 20).s(F_DRV, 30).s(F_ENV, 1.2f).s(F_KEY, 30).s(FE_A, 4.f).s(FE_D, 4.f).s(FE_S, 60).s(FE_R, 5.f).s(AE_A, 3.f).s(AE_D, 2.f).s(AE_S, 100).s(AE_R, 6.f)
        .s(L1_RATE, 0.07f).s(L1_FILT, 25).s(CH_MIX, 35).s(RV_SIZE, 90).s(RV_DECAY, 11.f).s(RV_TONE, 3500).s(RV_MIX, 40).s(M_LEVEL, 41).c(C_DRONES).done());

    // ---- PADS
    v.push_back(B("VELVET").c(C_PADS).s(O1_WAVE, 0).s(O1_LVL, 80).s(O2_WAVE, 0).s(O2_LVL, 70).s(O2_TUNE, 9).s(O3_WAVE, 2).s(O3_OCT, -1).s(O3_LVL, 60).s(SUBLVL, 25).s(UNI, 3).s(DETUNE, 8).s(SPREAD, 90).s(DRIFT, 50)
        .s(F_CUT, 1100).s(F_RES, 14).s(F_DRV, 18).s(F_ENV, 1.6f).s(F_KEY, 50).s(FE_A, 2.2f).s(FE_D, 3.f).s(FE_S, 55).s(FE_R, 2.5f).s(AE_A, 1.4f).s(AE_D, 2.f).s(AE_S, 90).s(AE_R, 3.f)
        .s(L1_RATE, 0.12f).s(L1_SHAPE, 1).s(L1_FILT, 12).s(CH_MIX, 40).s(CH_RATE, 0.4f).s(CH_DEPTH, 60).s(DL_TIME, 480).s(DL_FB, 34).s(DL_TONE, 2400).s(DL_MIX, 14).s(RV_SIZE, 80).s(RV_DECAY, 6.5f).s(RV_TONE, 5200).s(RV_PRE, 35).s(RV_MIX, 40).s(M_LEVEL, 50).done());
    v.push_back(B("NORTHERN LIGHTS").c(C_PADS).s(O1_WAVE, 0).s(O1_OCT, 1).s(O1_LVL, 60).s(O2_WAVE, 0).s(O2_LVL, 50).s(O2_TUNE, 6).s(O3_WAVE, 3).s(O3_OCT, 2).s(O3_LVL, 30).s(UNI, 3).s(DETUNE, 12).s(SPREAD, 100).s(DRIFT, 65)
        .s(F_CUT, 2400).s(F_RES, 22).s(F_DRV, 10).s(F_ENV, 2.5f).s(F_KEY, 80).s(FE_A, 3.5f).s(FE_D, 4.f).s(FE_S, 60).s(FE_R, 4.f).s(AE_A, 2.2f).s(AE_D, 3.f).s(AE_S, 88).s(AE_R, 5.f)
        .s(L1_RATE, 0.08f).s(L1_SHAPE, 0).s(L1_FILT, 30).s(L2_RATE, 0.21f).s(L2_SHAPE, 1).s(L2_PAN, 40).s(CH_MIX, 55).s(DL_TIME, 750).s(DL_FB, 55).s(DL_TONE, 3500).s(DL_WOW, 40).s(DL_MIX, 28).s(RV_SIZE, 100).s(RV_DECAY, 12.f).s(RV_TONE, 7000).s(RV_PRE, 55).s(RV_MIX, 52).s(M_LEVEL, 50).done());
    v.push_back(B("DUSTY TAPE").c(C_PADS).s(O1_WAVE, 2).s(O1_LVL, 80).s(O2_WAVE, 0).s(O2_LVL, 45).s(O2_TUNE, -5).s(SUBLVL, 20).s(NOISE, 6).s(UNI, 2).s(DETUNE, 5).s(SPREAD, 60).s(DRIFT, 80)
        .s(F_CUT, 1300).s(F_RES, 8).s(F_DRV, 30).s(F_ENV, 1.0f).s(F_KEY, 40).s(AE_A, 0.6f).s(AE_D, 1.f).s(AE_S, 85).s(AE_R, 2.f).s(L1_RATE, 0.35f).s(L1_SHAPE, 0).s(L1_PITCH, 6)
        .s(CH_MIX, 25).s(DL_TIME, 380).s(DL_FB, 40).s(DL_TONE, 1800).s(DL_WOW, 60).s(DL_MIX, 24).s(RV_SIZE, 60).s(RV_DECAY, 3.8f).s(RV_TONE, 3500).s(RV_MIX, 28).s(M_LEVEL, 50).done());
    v.push_back(B("SOFT FOCUS").c(C_PADS).s(O1_WAVE, 2).s(O1_LVL, 80).s(O2_WAVE, 3).s(O2_OCT, 1).s(O2_LVL, 30).s(O3_WAVE, 0).s(O3_LVL, 40).s(O3_TUNE, 4).s(UNI, 2).s(DETUNE, 6).s(SPREAD, 80).s(DRIFT, 45)
        .s(F_CUT, 700).s(F_RES, 6).s(F_ENV, 0.8f).s(F_KEY, 45).s(FE_A, 2.f).s(FE_D, 3.f).s(FE_S, 70).s(AE_A, 1.8f).s(AE_D, 2.5f).s(AE_S, 92).s(AE_R, 4.f).s(CH_MIX, 35).s(DL_TIME, 560).s(DL_FB, 40).s(DL_MIX, 18)
        .s(RV_SIZE, 95).s(RV_DECAY, 9.f).s(RV_TONE, 3800).s(RV_PRE, 40).s(RV_MIX, 55).s(M_LEVEL, 50).done());
    v.push_back(B("MOLTEN").c(C_PADS).s(O1_WAVE, 0).s(O1_LVL, 80).s(O2_WAVE, 0).s(O2_OCT, 1).s(O2_LVL, 70).s(O2_TUNE, 7).s(O3_WAVE, 1).s(O3_OCT, -1).s(O3_LVL, 40).s(O3_PW, 30).s(UNI, 3).s(DETUNE, 10).s(SPREAD, 85).s(DRIFT, 55)
        .s(F_CUT, 650).s(F_RES, 34).s(F_DRV, 40).s(F_ENV, 3.4f).s(F_KEY, 40).s(FE_A, 0.9f).s(FE_D, 2.2f).s(FE_S, 40).s(FE_R, 2.f).s(AE_A, 0.5f).s(AE_D, 1.5f).s(AE_S, 85).s(AE_R, 2.2f)
        .s(L1_RATE, 0.18f).s(L1_SHAPE, 1).s(L1_FILT, 18).s(CH_MIX, 30).s(DL_TIME, 420).s(DL_FB, 36).s(DL_TONE, 2600).s(DL_MIX, 16).s(RV_SIZE, 70).s(RV_DECAY, 5.5f).s(RV_MIX, 36).s(M_LEVEL, 50).done());
    v.push_back(B("GLASS CHOIR").c(C_PADS).s(O1_WAVE, 3).s(O1_LVL, 70).s(O2_WAVE, 2).s(O2_OCT, 1).s(O2_LVL, 50).s(O2_TUNE, 3).s(O3_WAVE, 0).s(O3_LVL, 30).s(UNI, 3).s(DETUNE, 6).s(SPREAD, 80).s(DRIFT, 40)
        .s(F_TYPE, 2).s(F_CUT, 1400).s(F_RES, 30).s(F_ENV, 0.5f).s(F_KEY, 70).s(AE_A, 1.2f).s(AE_D, 2.f).s(AE_S, 90).s(AE_R, 3.f).s(L1_RATE, 5.2f).s(L1_SHAPE, 0).s(L1_PITCH, 4).s(T_AFTV, 40).s(CH_MIX, 45)
        .s(RV_SIZE, 85).s(RV_DECAY, 8.f).s(RV_TONE, 6000).s(RV_MIX, 48).s(M_LEVEL, 50).done());
    // ---- STRINGS
    v.push_back(B("TAPE STRINGS").c(C_STRINGS).s(O1_WAVE, 0).s(O1_LVL, 80).s(O2_WAVE, 0).s(O2_LVL, 70).s(O2_TUNE, 8).s(O3_WAVE, 1).s(O3_OCT, 1).s(O3_LVL, 35).s(O3_PW, 40).s(UNI, 3).s(DETUNE, 9).s(SPREAD, 90).s(DRIFT, 45)
        .s(F_CUT, 2800).s(F_RES, 5).s(F_ENV, 0.8f).s(F_KEY, 70).s(FE_A, 0.5f).s(FE_D, 1.f).s(FE_S, 80).s(AE_A, 0.35f).s(AE_D, 1.f).s(AE_S, 90).s(AE_R, 1.2f).s(L1_RATE, 5.4f).s(L1_SHAPE, 0).s(L1_PITCH, 6).s(T_AFTV, 40)
        .s(CH_MIX, 70).s(CH_RATE, 0.55f).s(CH_DEPTH, 65).s(RV_SIZE, 60).s(RV_DECAY, 3.2f).s(RV_MIX, 30).s(M_LEVEL, 50).done());
    v.push_back(B("CELLO SWELL").c(C_STRINGS).s(O1_WAVE, 0).s(O1_OCT, -1).s(O1_LVL, 85).s(O2_WAVE, 2).s(O2_OCT, -1).s(O2_LVL, 50).s(O2_TUNE, 4).s(O3_WAVE, 0).s(O3_LVL, 35).s(O3_TUNE, -6).s(UNI, 2).s(DETUNE, 5).s(SPREAD, 60).s(DRIFT, 40)
        .s(F_CUT, 450).s(F_RES, 28).s(F_DRV, 25).s(F_ENV, 3.6f).s(F_KEY, 55).s(FE_A, 1.6f).s(FE_D, 2.5f).s(FE_S, 45).s(FE_R, 1.8f).s(AE_A, 1.1f).s(AE_D, 1.5f).s(AE_S, 90).s(AE_R, 1.6f).s(T_AFTV, 30).s(T_AFTF, 1.5f)
        .s(CH_MIX, 22).s(RV_SIZE, 70).s(RV_DECAY, 4.5f).s(RV_MIX, 32).s(M_LEVEL, 50).done());
    v.push_back(B("VIOLA DREAM").c(C_STRINGS).s(O1_WAVE, 1).s(O1_PW, 35).s(O1_LVL, 60).s(O2_WAVE, 0).s(O2_LVL, 70).s(O2_TUNE, 7).s(O3_WAVE, 2).s(O3_OCT, 1).s(O3_LVL, 40).s(UNI, 3).s(DETUNE, 10).s(SPREAD, 85).s(DRIFT, 50)
        .s(F_CUT, 1800).s(F_RES, 12).s(F_ENV, 1.4f).s(F_KEY, 60).s(AE_A, 0.7f).s(AE_D, 1.2f).s(AE_S, 88).s(AE_R, 1.8f).s(L1_RATE, 0.3f).s(L1_SHAPE, 1).s(L1_PWM, 40).s(CH_MIX, 60).s(CH_DEPTH, 55)
        .s(DL_TIME, 400).s(DL_FB, 30).s(DL_MIX, 14).s(RV_SIZE, 65).s(RV_DECAY, 4.2f).s(RV_MIX, 34).s(M_LEVEL, 50).done());
    v.push_back(B("SOLINA").c(C_STRINGS).s(O1_WAVE, 1).s(O1_PW, 25).s(O1_LVL, 70).s(O2_WAVE, 1).s(O2_PW, 70).s(O2_LVL, 70).s(O2_TUNE, 6).s(O3_WAVE, 0).s(O3_OCT, 1).s(O3_LVL, 35).s(UNI, 2).s(DETUNE, 6).s(SPREAD, 100).s(DRIFT, 35)
        .s(F_CUT, 3200).s(F_RES, 4).s(F_ENV, 0.3f).s(AE_A, 0.2f).s(AE_D, 0.6f).s(AE_S, 95).s(AE_R, 1.f).s(L1_RATE, 0.35f).s(L1_SHAPE, 0).s(L1_PWM, 60).s(L2_RATE, 0.22f).s(L2_SHAPE, 1).s(L2_PWM, 40)
        .s(CH_MIX, 85).s(CH_RATE, 0.5f).s(CH_DEPTH, 70).s(RV_SIZE, 40).s(RV_DECAY, 2.4f).s(RV_MIX, 22).s(M_LEVEL, 50).done());
    v.push_back(B("ORCHESTRA").c(C_STRINGS).s(O1_WAVE, 0).s(O1_LVL, 70).s(O2_WAVE, 0).s(O2_OCT, 1).s(O2_LVL, 50).s(O2_TUNE, -6).s(O3_WAVE, 0).s(O3_OCT, -1).s(O3_LVL, 55).s(O3_TUNE, 5).s(SUBLVL, 20).s(UNI, 3).s(DETUNE, 14).s(SPREAD, 100).s(DRIFT, 45)
        .s(F_CUT, 1500).s(F_RES, 10).s(F_ENV, 1.8f).s(F_KEY, 60).s(AE_A, 0.8f).s(AE_D, 1.4f).s(AE_S, 88).s(AE_R, 2.f).s(CH_MIX, 50).s(DL_TIME, 500).s(DL_MIX, 12).s(RV_SIZE, 80).s(RV_DECAY, 6.f).s(RV_MIX, 38).s(M_LEVEL, 50).done());
    // ---- KEYS
    v.push_back(B("FELT KEYS").c(C_KEYS).s(O1_WAVE, 2).s(O1_LVL, 80).s(O2_WAVE, 3).s(O2_OCT, 1).s(O2_LVL, 25).s(O3_WAVE, 3).s(O3_LVL, 40).s(O3_TUNE, -2).s(UNI, 2).s(DETUNE, 3).s(SPREAD, 50)
        .s(F_CUT, 900).s(F_RES, 4).s(F_ENV, 2.4f).s(F_KEY, 80).s(FE_A, 0.002f).s(FE_D, 0.5f).s(FE_S, 5).s(FE_R, 0.4f).s(AE_A, 0.003f).s(AE_D, 1.8f).s(AE_S, 20).s(AE_R, 1.1f).s(T_VEL, 85)
        .s(CH_MIX, 12).s(DL_TIME, 340).s(DL_FB, 26).s(DL_TONE, 3000).s(DL_MIX, 12).s(RV_SIZE, 70).s(RV_DECAY, 3.5f).s(RV_MIX, 28).s(M_LEVEL, 50).done());
    v.push_back(B("RHODES-ISH").c(C_KEYS).s(O1_WAVE, 3).s(O1_LVL, 80).s(O2_WAVE, 2).s(O2_OCT, 1).s(O2_LVL, 30).s(O2_TUNE, 2).s(O3_WAVE, 3).s(O3_OCT, 2).s(O3_LVL, 12).s(UNI, 2).s(DETUNE, 3).s(SPREAD, 55)
        .s(F_CUT, 3200).s(F_RES, 6).s(F_ENV, 1.5f).s(F_KEY, 60).s(FE_A, 0.001f).s(FE_D, 0.45f).s(FE_S, 25).s(FE_R, 0.5f).s(AE_A, 0.002f).s(AE_D, 2.2f).s(AE_S, 30).s(AE_R, 1.2f).s(T_VEL, 80).s(L2_RATE, 0.3f).s(L2_SHAPE, 0).s(L2_PAN, 35)
        .s(CH_MIX, 45).s(CH_RATE, 0.7f).s(CH_DEPTH, 35).s(DL_TIME, 375).s(DL_FB, 30).s(DL_MIX, 16).s(RV_SIZE, 65).s(RV_DECAY, 3.4f).s(RV_MIX, 26).s(M_LEVEL, 50).done());
    v.push_back(B("MUSIC BOX").c(C_KEYS).s(O1_WAVE, 3).s(O1_OCT, 1).s(O1_LVL, 70).s(O2_WAVE, 3).s(O2_OCT, 2).s(O2_LVL, 40).s(O2_TUNE, 4).s(O3_WAVE, 2).s(O3_LVL, 25).s(UNI, 2).s(DETUNE, 2).s(SPREAD, 40)
        .s(F_CUT, 6000).s(F_RES, 4).s(AE_A, 0.001f).s(AE_D, 1.4f).s(AE_S, 0).s(AE_R, 1.4f).s(T_VEL, 70).s(DL_TIME, 320).s(DL_FB, 45).s(DL_TONE, 5000).s(DL_MIX, 28).s(RV_SIZE, 80).s(RV_DECAY, 5.f).s(RV_TONE, 8000).s(RV_MIX, 40).s(M_LEVEL, 50).done());
    v.push_back(B("CLAVI").c(C_KEYS).s(O1_WAVE, 1).s(O1_PW, 20).s(O1_LVL, 80).s(O2_WAVE, 1).s(O2_PW, 70).s(O2_OCT, 1).s(O2_LVL, 40).s(UNI, 1)
        .s(F_TYPE, 2).s(F_CUT, 2200).s(F_RES, 24).s(F_ENV, 1.8f).s(F_KEY, 70).s(FE_A, 0.001f).s(FE_D, 0.18f).s(FE_S, 8).s(FE_R, 0.15f).s(AE_A, 0.001f).s(AE_D, 0.22f).s(AE_S, 20).s(AE_R, 0.15f).s(T_VEL, 90)
        .s(CH_MIX, 10).s(RV_SIZE, 35).s(RV_DECAY, 1.2f).s(RV_MIX, 12).s(M_LEVEL, 50).done());
    v.push_back(B("SOFT ORGAN").c(C_KEYS).s(O1_WAVE, 3).s(O1_LVL, 70).s(O2_WAVE, 3).s(O2_OCT, 1).s(O2_LVL, 55).s(O3_WAVE, 2).s(O3_OCT, -1).s(O3_LVL, 40).s(SUBLVL, 30).s(UNI, 1)
        .s(F_CUT, 5000).s(F_RES, 4).s(AE_A, 0.02f).s(AE_D, 0.1f).s(AE_S, 100).s(AE_R, 0.12f).s(L1_RATE, 6.f).s(L1_SHAPE, 0).s(L1_AMP, 8).s(CH_MIX, 55).s(CH_RATE, 1.2f).s(CH_DEPTH, 40).s(RV_SIZE, 50).s(RV_DECAY, 2.6f).s(RV_MIX, 22).s(M_LEVEL, 50).done());
    v.push_back(B("TINE BELLS").c(C_KEYS).s(O1_WAVE, 2).s(O1_LVL, 60).s(O2_WAVE, 3).s(O2_OCT, 2).s(O2_LVL, 50).s(O2_TUNE, 9).s(O3_WAVE, 3).s(O3_OCT, 1).s(O3_LVL, 40).s(O3_TUNE, 3).s(UNI, 2).s(DETUNE, 3).s(SPREAD, 60)
        .s(F_CUT, 8000).s(AE_A, 0.001f).s(AE_D, 2.8f).s(AE_S, 0).s(AE_R, 2.f).s(T_VEL, 75).s(DL_TIME, 480).s(DL_FB, 40).s(DL_MIX, 22).s(RV_SIZE, 85).s(RV_DECAY, 7.f).s(RV_MIX, 45).s(M_LEVEL, 50).done());
    // ---- PLUCKS
    v.push_back(B("NILS PLUCK").c(C_PLUCKS).s(O1_WAVE, 2).s(O1_LVL, 70).s(O2_WAVE, 0).s(O2_LVL, 55).s(O3_WAVE, 3).s(O3_OCT, 1).s(O3_LVL, 25).s(UNI, 2).s(DETUNE, 5).s(SPREAD, 60).s(DRIFT, 25)
        .s(F_CUT, 800).s(F_RES, 16).s(F_DRV, 25).s(F_ENV, 3.4f).s(F_KEY, 70).s(FE_A, 0.001f).s(FE_D, 0.28f).s(FE_S, 5).s(FE_R, 0.3f).s(AE_A, 0.001f).s(AE_D, 0.5f).s(AE_S, 0).s(AE_R, 0.35f).s(T_VEL, 70)
        .s(CH_MIX, 18).s(DL_TIME, 375).s(DL_FB, 44).s(DL_TONE, 3200).s(DL_MIX, 30).s(RV_SIZE, 60).s(RV_DECAY, 3.4f).s(RV_MIX, 26).s(M_LEVEL, 50).done());
    v.push_back(B("KOTO-ISH").c(C_PLUCKS).s(O1_WAVE, 0).s(O1_LVL, 70).s(O2_WAVE, 1).s(O2_PW, 20).s(O2_OCT, 1).s(O2_LVL, 40).s(UNI, 1)
        .s(F_TYPE, 2).s(F_CUT, 1600).s(F_RES, 30).s(F_ENV, 2.5f).s(F_KEY, 70).s(FE_A, 0.001f).s(FE_D, 0.15f).s(FE_S, 0).s(AE_A, 0.001f).s(AE_D, 0.8f).s(AE_S, 0).s(AE_R, 0.6f).s(T_VEL, 80)
        .s(DL_TIME, 300).s(DL_FB, 32).s(DL_MIX, 18).s(RV_SIZE, 55).s(RV_DECAY, 2.8f).s(RV_MIX, 20).s(M_LEVEL, 50).done());
    v.push_back(B("MARIMBA-ISH").c(C_PLUCKS).s(O1_WAVE, 3).s(O1_LVL, 80).s(O2_WAVE, 2).s(O2_OCT, 2).s(O2_LVL, 35).s(O2_TUNE, 1).s(NOISE, 3).s(UNI, 1)
        .s(F_CUT, 1800).s(F_RES, 10).s(F_ENV, 2.f).s(F_KEY, 70).s(FE_A, 0.001f).s(FE_D, 0.12f).s(FE_S, 0).s(AE_A, 0.001f).s(AE_D, 0.38f).s(AE_S, 0).s(AE_R, 0.3f).s(T_VEL, 80)
        .s(DL_TIME, 250).s(DL_FB, 20).s(DL_MIX, 8).s(RV_SIZE, 50).s(RV_DECAY, 2.f).s(RV_MIX, 18).s(M_LEVEL, 50).done());
    v.push_back(B("HARP GLASS").c(C_PLUCKS).s(O1_WAVE, 3).s(O1_LVL, 60).s(O2_WAVE, 2).s(O2_OCT, 1).s(O2_LVL, 55).s(O2_TUNE, 5).s(O3_WAVE, 3).s(O3_OCT, 2).s(O3_LVL, 30).s(UNI, 2).s(DETUNE, 4).s(SPREAD, 70)
        .s(F_CUT, 5200).s(F_ENV, 1.2f).s(AE_A, 0.001f).s(AE_D, 1.6f).s(AE_S, 0).s(AE_R, 1.3f).s(T_VEL, 75).s(CH_MIX, 25).s(CH_DEPTH, 40).s(DL_TIME, 480).s(DL_FB, 40).s(DL_MIX, 24).s(RV_SIZE, 85).s(RV_DECAY, 6.5f).s(RV_MIX, 40).s(M_LEVEL, 50).done());
    v.push_back(B("STAC PLUCK").c(C_PLUCKS).s(O1_WAVE, 1).s(O1_PW, 30).s(O1_LVL, 70).s(O2_WAVE, 0).s(O2_LVL, 45).s(O2_TUNE, -4).s(UNI, 2).s(DETUNE, 6).s(SPREAD, 55)
        .s(F_CUT, 600).s(F_RES, 22).s(F_ENV, 3.8f).s(F_KEY, 60).s(FE_A, 0.001f).s(FE_D, 0.12f).s(FE_S, 0).s(AE_A, 0.001f).s(AE_D, 0.22f).s(AE_S, 0).s(AE_R, 0.18f).s(T_VEL, 75)
        .s(DL_TIME, 190).s(DL_FB, 30).s(DL_MIX, 16).s(RV_SIZE, 40).s(RV_DECAY, 1.6f).s(RV_MIX, 16).s(M_LEVEL, 50).done());
    // ---- BASS
    v.push_back(B("SUB WARM").c(C_BASS).s(O1_WAVE, 3).s(O1_OCT, -1).s(O1_LVL, 90).s(O2_WAVE, 2).s(O2_OCT, -1).s(O2_LVL, 50).s(SUBLVL, 50).s(UNI, 1)
        .s(F_CUT, 300).s(F_RES, 12).s(F_ENV, 1.5f).s(F_KEY, 40).s(FE_A, 0.003f).s(FE_D, 0.3f).s(FE_S, 30).s(AE_A, 0.005f).s(AE_D, 0.5f).s(AE_S, 80).s(AE_R, 0.25f).s(RV_MIX, 6).s(RV_DECAY, 1.f).s(M_LEVEL, 50).done());
    v.push_back(B("ACID-ISH").c(C_BASS).s(O1_WAVE, 0).s(O1_OCT, -1).s(O1_LVL, 90).s(O2_WAVE, 1).s(O2_OCT, -1).s(O2_LVL, 35).s(UNI, 1).s(GLIDE, 0.05f)
        .s(F_CUT, 380).s(F_RES, 62).s(F_DRV, 55).s(F_ENV, 3.8f).s(F_KEY, 30).s(FE_A, 0.001f).s(FE_D, 0.22f).s(FE_S, 5).s(FE_R, 0.15f).s(AE_A, 0.002f).s(AE_D, 0.3f).s(AE_S, 70).s(AE_R, 0.12f)
        .s(DL_TIME, 187).s(DL_FB, 35).s(DL_MIX, 14).s(M_LEVEL, 50).done());
    v.push_back(B("FAT SAW BASS").c(C_BASS).s(O1_WAVE, 0).s(O1_OCT, -1).s(O1_LVL, 85).s(O2_WAVE, 0).s(O2_OCT, -1).s(O2_LVL, 70).s(O2_TUNE, -9).s(O3_WAVE, 0).s(O3_OCT, -2).s(O3_LVL, 60).s(O3_TUNE, 11).s(UNI, 2).s(DETUNE, 6).s(SPREAD, 30)
        .s(F_CUT, 450).s(F_RES, 20).s(F_DRV, 40).s(F_ENV, 3.f).s(F_KEY, 40).s(FE_A, 0.002f).s(FE_D, 0.35f).s(FE_S, 18).s(AE_A, 0.004f).s(AE_D, 0.6f).s(AE_S, 80).s(AE_R, 0.22f).s(CH_MIX, 10).s(M_LEVEL, 50).done());
    v.push_back(B("HOLLOW BASS").c(C_BASS).s(O1_WAVE, 1).s(O1_OCT, -1).s(O1_LVL, 80).s(O2_WAVE, 2).s(O2_OCT, -2).s(O2_LVL, 55).s(UNI, 1)
        .s(F_CUT, 340).s(F_RES, 30).s(F_DRV, 20).s(F_ENV, 2.4f).s(F_KEY, 40).s(FE_A, 0.003f).s(FE_D, 0.4f).s(FE_S, 25).s(AE_A, 0.004f).s(AE_D, 0.5f).s(AE_S, 75).s(AE_R, 0.2f).s(M_LEVEL, 50).done());
    v.push_back(B("DEEP SINE BASS").c(C_BASS).s(O1_WAVE, 3).s(O1_OCT, -1).s(O1_LVL, 95).s(O2_WAVE, 3).s(O2_OCT, -2).s(O2_LVL, 50).s(SUBLVL, 40).s(UNI, 1)
        .s(F_CUT, 600).s(F_RES, 4).s(F_ENV, 0.4f).s(AE_A, 0.01f).s(AE_D, 0.3f).s(AE_S, 90).s(AE_R, 0.3f).s(M_LEVEL, 50).done());
    // ---- LEADS
    v.push_back(B("SOFT LEAD").c(C_LEADS).s(O1_WAVE, 2).s(O1_LVL, 80).s(O2_WAVE, 0).s(O2_LVL, 45).s(O2_TUNE, 6).s(UNI, 2).s(DETUNE, 6).s(SPREAD, 55).s(GLIDE, 0.06f)
        .s(F_CUT, 2400).s(F_RES, 14).s(F_ENV, 1.2f).s(F_KEY, 60).s(AE_A, 0.02f).s(AE_D, 0.3f).s(AE_S, 85).s(AE_R, 0.35f).s(L1_RATE, 5.4f).s(L1_SHAPE, 0).s(L1_PITCH, 8).s(T_AFTV, 40).s(T_AFTF, 1.5f)
        .s(DL_TIME, 375).s(DL_FB, 34).s(DL_MIX, 22).s(RV_SIZE, 55).s(RV_DECAY, 3.f).s(RV_MIX, 22).s(M_LEVEL, 50).done());
    v.push_back(B("CRY LEAD").c(C_LEADS).s(O1_WAVE, 1).s(O1_PW, 35).s(O1_LVL, 70).s(O2_WAVE, 0).s(O2_LVL, 50).s(O2_TUNE, 8).s(UNI, 2).s(DETUNE, 6).s(SPREAD, 50).s(GLIDE, 0.08f)
        .s(F_CUT, 1300).s(F_RES, 28).s(F_DRV, 30).s(F_ENV, 2.2f).s(F_KEY, 60).s(FE_A, 0.01f).s(FE_D, 0.5f).s(FE_S, 45).s(AE_A, 0.015f).s(AE_D, 0.4f).s(AE_S, 85).s(AE_R, 0.4f)
        .s(L1_RATE, 5.f).s(L1_SHAPE, 0).s(L1_PITCH, 12).s(L1_FILT, 8).s(T_AFTV, 50).s(CH_MIX, 22).s(DL_TIME, 320).s(DL_FB, 30).s(DL_MIX, 18).s(RV_SIZE, 50).s(RV_DECAY, 2.8f).s(RV_MIX, 22).s(M_LEVEL, 50).done());
    v.push_back(B("WARM SAW LEAD").c(C_LEADS).s(O1_WAVE, 0).s(O1_LVL, 80).s(O2_WAVE, 0).s(O2_LVL, 70).s(O2_TUNE, 9).s(SUBLVL, 20).s(UNI, 3).s(DETUNE, 8).s(SPREAD, 60).s(GLIDE, 0.05f)
        .s(F_CUT, 1800).s(F_RES, 20).s(F_DRV, 35).s(F_ENV, 2.f).s(F_KEY, 60).s(FE_A, 0.005f).s(FE_D, 0.6f).s(FE_S, 40).s(AE_A, 0.01f).s(AE_D, 0.3f).s(AE_S, 85).s(AE_R, 0.3f)
        .s(CH_MIX, 25).s(DL_TIME, 375).s(DL_MIX, 20).s(RV_SIZE, 50).s(RV_MIX, 22).s(M_LEVEL, 50).done());
    v.push_back(B("FLUTE-ISH").c(C_LEADS).s(O1_WAVE, 3).s(O1_LVL, 70).s(O2_WAVE, 2).s(O2_OCT, 1).s(O2_LVL, 35).s(NOISE, 5).s(UNI, 1).s(GLIDE, 0.03f)
        .s(F_CUT, 3000).s(F_RES, 6).s(AE_A, 0.08f).s(AE_D, 0.2f).s(AE_S, 90).s(AE_R, 0.25f).s(L1_RATE, 5.f).s(L1_SHAPE, 0).s(L1_PITCH, 10).s(L1_AMP, 6).s(T_AFTV, 40).s(RV_SIZE, 55).s(RV_DECAY, 2.5f).s(RV_MIX, 26).s(M_LEVEL, 50).done());
    v.push_back(B("RAZOR").c(C_LEADS).s(O1_WAVE, 0).s(O1_LVL, 75).s(O2_WAVE, 0).s(O2_OCT, 1).s(O2_LVL, 60).s(O2_TUNE, 14).s(UNI, 2).s(DETUNE, 7).s(SPREAD, 50).s(GLIDE, 0.04f)
        .s(F_CUT, 3000).s(F_RES, 30).s(F_DRV, 50).s(F_ENV, 2.5f).s(F_KEY, 60).s(FE_A, 0.003f).s(FE_D, 0.35f).s(FE_S, 30).s(AE_A, 0.005f).s(AE_D, 0.3f).s(AE_S, 80).s(AE_R, 0.25f)
        .s(L1_RATE, 6.f).s(L1_SHAPE, 0).s(L1_PITCH, 6).s(DL_TIME, 250).s(DL_FB, 28).s(DL_MIX, 16).s(M_LEVEL, 50).done());
    // ---- DRONES
    v.push_back(B("DEEP HAZE").c(C_DRONES).s(O1_WAVE, 0).s(O1_OCT, -1).s(O1_LVL, 70).s(O2_WAVE, 0).s(O2_LVL, 50).s(O2_TUNE, 5).s(O3_WAVE, 3).s(O3_OCT, -2).s(O3_LVL, 50).s(NOISE, 6).s(UNI, 3).s(DETUNE, 7).s(SPREAD, 85).s(DRIFT, 75)
        .s(F_CUT, 380).s(F_RES, 20).s(F_ENV, 0.8f).s(F_KEY, 30).s(FE_A, 5.f).s(FE_D, 5.f).s(FE_S, 60).s(FE_R, 6.f).s(AE_A, 4.f).s(AE_D, 3.f).s(AE_S, 100).s(AE_R, 7.f)
        .s(L1_RATE, 0.06f).s(L1_SHAPE, 0).s(L1_FILT, 35).s(L2_RATE, 0.09f).s(L2_SHAPE, 1).s(L2_PAN, 50).s(CH_MIX, 40).s(RV_SIZE, 95).s(RV_DECAY, 14.f).s(RV_TONE, 3200).s(RV_PRE, 50).s(RV_MIX, 55).s(M_LEVEL, 50).done());
    v.push_back(B("FIFTHS CLOUD").c(C_DRONES).s(O1_WAVE, 0).s(O1_OCT, -1).s(O1_LVL, 60).s(O2_WAVE, 0).s(O2_LVL, 55).s(O2_TUNE, -7).s(O3_WAVE, 0).s(O3_OCT, 1).s(O3_LVL, 45).s(O3_TUNE, 7).s(UNI, 3).s(DETUNE, 9).s(SPREAD, 100).s(DRIFT, 70)
        .s(F_CUT, 900).s(F_RES, 16).s(F_ENV, 1.5f).s(F_KEY, 60).s(FE_A, 4.f).s(FE_D, 4.f).s(FE_S, 60).s(AE_A, 3.f).s(AE_D, 2.f).s(AE_S, 100).s(AE_R, 6.f).s(L1_RATE, 0.08f).s(L1_SHAPE, 1).s(L1_FILT, 28)
        .s(CH_MIX, 50).s(DL_TIME, 640).s(DL_FB, 50).s(DL_TONE, 2600).s(DL_WOW, 40).s(DL_MIX, 22).s(RV_SIZE, 100).s(RV_DECAY, 12.f).s(RV_MIX, 50).s(M_LEVEL, 50).done());
    v.push_back(B("ORGAN DRONE").c(C_DRONES).s(O1_WAVE, 3).s(O1_OCT, -1).s(O1_LVL, 70).s(O2_WAVE, 3).s(O2_LVL, 60).s(O3_WAVE, 3).s(O3_OCT, 1).s(O3_LVL, 45).s(SUBLVL, 30).s(UNI, 2).s(DETUNE, 4).s(SPREAD, 70).s(DRIFT, 60)
        .s(F_CUT, 6000).s(AE_A, 1.5f).s(AE_D, 1.f).s(AE_S, 100).s(AE_R, 4.f).s(L1_RATE, 0.1f).s(L1_SHAPE, 0).s(L1_AMP, 10).s(CH_MIX, 60).s(RV_SIZE, 85).s(RV_DECAY, 9.f).s(RV_MIX, 45).s(M_LEVEL, 50).done());
    v.push_back(B("TIDAL").c(C_DRONES).s(O1_WAVE, 0).s(O1_OCT, -2).s(O1_LVL, 80).s(O2_WAVE, 0).s(O2_OCT, -1).s(O2_LVL, 60).s(O2_TUNE, 5).s(O3_WAVE, 1).s(O3_OCT, -1).s(O3_LVL, 30).s(SUBLVL, 50).s(UNI, 2).s(DETUNE, 6).s(SPREAD, 70).s(DRIFT, 60)
        .s(F_CUT, 220).s(F_RES, 30).s(F_DRV, 30).s(F_ENV, 1.2f).s(F_KEY, 30).s(AE_A, 3.f).s(AE_D, 2.f).s(AE_S, 100).s(AE_R, 6.f).s(L1_RATE, 0.07f).s(L1_SHAPE, 1).s(L1_FILT, 50).s(RV_SIZE, 80).s(RV_DECAY, 10.f).s(RV_MIX, 42).s(M_LEVEL, 50).done());
    // ---- TEXTURES
    v.push_back(B("WIND").c(C_TEXTURES).s(O1_LVL, 0).s(NOISE, 70).s(UNI, 1).s(F_TYPE, 2).s(F_CUT, 900).s(F_RES, 45).s(F_DRV, 0).s(F_ENV, 0.f).s(F_KEY, 0).s(AE_A, 3.f).s(AE_D, 2.f).s(AE_S, 100).s(AE_R, 5.f)
        .s(L1_RATE, 0.12f).s(L1_SHAPE, 0).s(L1_FILT, 60).s(L2_RATE, 0.17f).s(L2_SHAPE, 1).s(L2_PAN, 50).s(DL_TIME, 700).s(DL_FB, 50).s(DL_MIX, 24).s(RV_SIZE, 90).s(RV_DECAY, 9.f).s(RV_MIX, 50).s(M_LEVEL, 50).done());
    v.push_back(B("BREATH").c(C_TEXTURES).s(O1_LVL, 0).s(O2_WAVE, 3).s(O2_OCT, 1).s(O2_LVL, 20).s(NOISE, 60).s(UNI, 1).s(F_TYPE, 2).s(F_CUT, 1800).s(F_RES, 35).s(F_ENV, 2.f).s(F_KEY, 60).s(FE_A, 1.5f).s(FE_D, 2.f).s(FE_S, 40).s(AE_A, 1.2f).s(AE_D, 1.5f).s(AE_S, 90).s(AE_R, 2.5f)
        .s(L1_RATE, 0.2f).s(L1_SHAPE, 1).s(L1_FILT, 25).s(CH_MIX, 30).s(RV_SIZE, 80).s(RV_DECAY, 6.f).s(RV_MIX, 40).s(M_LEVEL, 50).done());
    v.push_back(B("SHIMMER MIST").c(C_TEXTURES).s(O1_WAVE, 3).s(O1_OCT, 2).s(O1_LVL, 70).s(O2_WAVE, 2).s(O2_OCT, 1).s(O2_LVL, 40).s(O2_TUNE, 8).s(O3_WAVE, 3).s(O3_OCT, 1).s(O3_LVL, 30).s(O3_TUNE, -6).s(UNI, 3).s(DETUNE, 14).s(SPREAD, 100).s(DRIFT, 70)
        .s(F_CUT, 7000).s(AE_A, 2.5f).s(AE_D, 2.f).s(AE_S, 90).s(AE_R, 5.f).s(L1_RATE, 0.2f).s(L1_SHAPE, 0).s(L1_PITCH, 6).s(CH_MIX, 70).s(DL_TIME, 900).s(DL_FB, 62).s(DL_TONE, 4500).s(DL_WOW, 50).s(DL_MIX, 35)
        .s(RV_SIZE, 100).s(RV_DECAY, 15.f).s(RV_TONE, 8000).s(RV_PRE, 80).s(RV_MIX, 60).s(M_LEVEL, 50).done());
    v.push_back(B("RAIN ON GLASS").c(C_TEXTURES).s(O1_LVL, 0).s(O2_WAVE, 3).s(O2_OCT, 2).s(O2_LVL, 30).s(NOISE, 35).s(UNI, 1).s(F_TYPE, 2).s(F_CUT, 4000).s(F_RES, 40).s(AE_A, 0.6f).s(AE_D, 1.f).s(AE_S, 80).s(AE_R, 2.f)
        .s(L1_RATE, 7.f).s(L1_SHAPE, 4).s(L1_FILT, 40).s(DL_TIME, 187).s(DL_FB, 50).s(DL_MIX, 30).s(RV_SIZE, 85).s(RV_DECAY, 6.f).s(RV_MIX, 45).s(M_LEVEL, 50).done());
    v.push_back(B("GLITTER").c(C_TEXTURES).s(O1_WAVE, 2).s(O1_OCT, 2).s(O1_LVL, 50).s(O2_WAVE, 3).s(O2_OCT, 1).s(O2_LVL, 30).s(UNI, 2).s(DETUNE, 8).s(SPREAD, 90)
        .s(F_CUT, 6000).s(AE_A, 0.3f).s(AE_D, 1.f).s(AE_S, 80).s(AE_R, 2.f).s(L1_RATE, 11.f).s(L1_SHAPE, 4).s(L1_PITCH, 30).s(L2_RATE, 9.f).s(L2_SHAPE, 4).s(L2_PAN, 60).s(DL_TIME, 250).s(DL_FB, 55).s(DL_MIX, 35).s(RV_SIZE, 85).s(RV_DECAY, 6.f).s(RV_MIX, 45).s(M_LEVEL, 50).done());
    // levels: measured once per patch by tools (autolevel) so every sound sits at about the same loudness
    { static const float lifeBy[8] = {0.55f, 0.5f, 0.15f, 0.15f, 0.12f, 0.25f, 0.8f, 0.7f}; for (auto& p : v) p.v[LIFE] = lifeBy[p.cat < 8 ? p.cat : 0]; }      // how much each kind of sound wanders by itself
    for (auto& p : v) { float L = autoLevel(p.name); if (L > 0) { p.v[M_LEVEL] = std::min(1.f, unmap(M_LEVEL, L)); } }
    return v;
}

}  // namespace sy
