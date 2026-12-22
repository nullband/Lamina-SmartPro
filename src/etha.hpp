// ETHA for the handheld: the PXS drone/grain engine from the ETHA plugin (etha_engine.hpp, FFT ported off Accelerate) as one effect.
// To fit the handheld's CPU it runs at HALF the sample rate (a drone has nothing to say above 10 kHz) and bands that share a window size share a stream.
// Only Orca channel 8 goes through it.
#pragma once
#include "etha_engine.hpp"
#include <cmath>
#include <vector>
#include <algorithm>

namespace etha {

struct Ctl {      // the same controls as the plugin, in their own units
    bool on = true; int flavour = 0; float mix = 0.5f; bool freeze = false; float stretch = 0.6095f, memory = 3.f; int response = 0;
    float drive = 1.f, tone = 1.f, wobble = 1.f, smear = 0.f, grains = 1.f, level = 0.f, keyLock = 1.f, pulse = 0.f, pulseRate = 2.f; int keyRoot = 0, scale = 1;
    bool dirtyKey = true;
};
static const int kScales[8][8] = {{0, 2, 4, 5, 7, 9, 11, -1}, {0, 2, 3, 5, 7, 8, 10, -1}, {0, 2, 3, 5, 7, 9, 10, -1}, {0, 1, 3, 5, 7, 8, 10, -1}, {0, 2, 4, 6, 7, 9, 11, -1}, {0, 2, 4, 5, 7, 9, 10, -1}, {0, 2, 4, 7, 9, -1, -1, -1}, {0, 3, 5, 7, 10, -1, -1, -1}};
static const char* kScaleName[8] = {"MAJOR", "MINOR", "DORIAN", "PHRYGIAN", "LYDIAN", "MIXOLYDIAN", "MAJ PENT", "MIN PENT"};
static const char* kRespName[3] = {"INSTANT", "QUICK", "DEEP"};
static const char* kKeyName[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};

struct Fx {
    Ctl c; double hostSr = 48000, sr = 24000; pxs::Engine* eng = nullptr; pxs::Params sm; bool smInit = false; bool ready = false; int curResp = -1;
    // 2:1 conversion filters (a 31-tap windowed sinc, cutoff about 10 kHz at the host rate)
    static constexpr int NT = 31; float h[NT]; float dh[NT * 2]; std::vector<float> inL, inR;      // inL/inR: the host-rate history for decimation
    float hist[2][2 * NT] = {}; int hpos[2] = {0, 0}; int phase = 0;      // decimator (the history is kept twice so a window is always contiguous)
    float ihist[2][32] = {}; int ipos[2] = {0, 0}; float rp[2][16] = {};   // interpolator, and its two filter phases (taps reversed to match the window)
    std::vector<float> fifo[2]; size_t fh = 0;                        // output FIFO at the host rate
    std::vector<float> dL, dR, oL, oR;
    void initFilter() {
        double fc = 0.205; float sum = 0; for (int i = 0; i < NT; i++) { double x = i - (NT - 1) / 2.0; double s = x == 0 ? 2 * fc : std::sin(2 * M_PI * fc * x) / (M_PI * x); double w = 0.42 - 0.5 * std::cos(2 * M_PI * i / (NT - 1)) + 0.08 * std::cos(4 * M_PI * i / (NT - 1)); h[i] = (float)(s * w); sum += h[i]; }
        for (int i = 0; i < NT; i++) h[i] /= sum;
        for (int ph = 0; ph < 2; ph++) for (int t = 0; t < 16; t++) { int idx = ph + 2 * (15 - t); rp[ph][t] = idx < NT ? h[idx] : 0.f; }
    }
    void setup(double hostRate) {
        hostSr = hostRate; sr = hostRate * 0.5; initFilter(); ready = false; if (eng) { eng->stop(); delete eng; eng = nullptr; }
        eng = new pxs::Engine(); eng->prepare(sr, std::min(2, std::max(0, c.response))); curResp = c.response; eng->start(); smInit = false; c.dirtyKey = true;
        for (int k = 0; k < 2; k++) { std::fill(hist[k], hist[k] + 2 * NT, 0.f); std::fill(ihist[k], ihist[k] + 32, 0.f); hpos[k] = ipos[k] = 0; fifo[k].assign(1 << 16, 0.f); }
        fh = 0; fcount = 2; phase = 0; ready = true;      // two samples of silence in hand so an odd-length block always has enough
    }
    size_t fcount = 0;
    void shutdown() { ready = false; if (eng) { eng->stop(); delete eng; eng = nullptr; } curResp = -1; }
    ~Fx() { if (eng) { eng->stop(); delete eng; } }
    pxs::Params target() const {
        pxs::Params t = pxs::flavour(std::min(5, std::max(0, c.flavour)));
        t.speed = .01f * std::pow(100.f, std::min(1.f, std::max(0.f, c.stretch)));
        const float tmax = (float)(((double)(1 << pxs::kCaptureLog2) - 140000.0) / sr) - .5f; t.memory = std::min(std::max(c.memory, .3f), std::max(2.f, tmax));
        t.drive *= c.drive; t.tone = std::min(std::max(t.tone * c.tone, 700.f), (float)(.45 * sr)); t.wowCt *= c.wobble; t.flutterCt *= c.wobble;
        t.smear = c.smear; t.gMix *= c.grains; t.lockDepth = std::min(1.f, t.lockDepth * c.keyLock); t.freeze = c.freeze;
        t.mix = 1.f; t.out = 1.f;      // dry/wet and level are done outside, at the full rate, so the dry sound stays full-bandwidth
        if (c.pulse > t.pulseDepth) t.pulseDepth = c.pulse; if (c.pulse > .001f) t.pulseHz = std::min(8.f, std::max(.1f, c.pulseRate));
        return t;
    }
    void smooth(const pxs::Params& t, int n) {
        if (!smInit) { sm = t; smInit = true; return; }
        const float a = 1.f - std::exp(-(float)n / (float)hostSr / .08f); auto L = [&](float& s, float x) { s += (x - s) * a; };
        L(sm.speed, t.speed); L(sm.memory, t.memory); for (int l = 0; l < pxs::kLayers; l++) L(sm.layer[l], t.layer[l]); L(sm.lockDepth, t.lockDepth); L(sm.gMix, t.gMix); L(sm.gDensity, t.gDensity);
        L(sm.gSizeLo, t.gSizeLo); L(sm.gSizeHi, t.gSizeHi); L(sm.gDetune, t.gDetune); L(sm.gRev, t.gRev); L(sm.ghost, t.ghost); L(sm.drive, t.drive); sm.tone = std::exp(std::log(sm.tone) + (std::log(t.tone) - std::log(sm.tone)) * a);
        L(sm.smear, t.smear); L(sm.wowCt, t.wowCt); L(sm.wowHz, t.wowHz); L(sm.flutterCt, t.flutterCt); L(sm.pulseHz, t.pulseHz); L(sm.pulseDepth, t.pulseDepth); L(sm.mix, t.mix); L(sm.out, t.out);
        for (int i = 0; i < 6; i++) sm.gRatio[i] = t.gRatio[i]; sm.gNumRatios = t.gNumRatios; sm.freeze = t.freeze;
    }
    void applyKey() {
        std::vector<float> tones; const int* s = kScales[std::min(7, std::max(0, c.scale))];
        for (int i = 0; i < 8 && s[i] >= 0; i++) tones.push_back(130.8128f * std::pow(2.f, ((c.keyRoot + s[i]) % 12) / 12.f)); if (eng) eng->setTones(tones); c.dirtyKey = false;
    }
    void process(float* L, float* R, int n) {      // in place, at the host rate
        if (!ready || !c.on || n <= 0) return;
        if (c.dirtyKey) applyKey();
        pxs::Params t = target(); smooth(t, n); eng->prm = sm;
        const int half = NT / 2;
        // decimate: every second input sample produces one engine sample
        dL.resize(n); dR.resize(n); int m = 0; float* in[2] = {L, R};
        for (int i = 0; i < n; i++) {
            for (int k = 0; k < 2; k++) { hist[k][hpos[k]] = in[k][i]; hist[k][hpos[k] + NT] = in[k][i]; hpos[k] = hpos[k] + 1 == NT ? 0 : hpos[k] + 1; }
            if (phase == 0) { for (int k = 0; k < 2; k++) { const float* w = hist[k] + hpos[k]; float acc = 0; for (int j = 0; j < NT; j++) acc += h[j] * w[j]; (k ? dR : dL)[m] = acc; } m++; }
            phase ^= 1;
        }
        oL.resize(std::max(1, m)); oR.resize(std::max(1, m));
        if (m > 0) eng->process(dL.data(), dR.data(), oL.data(), oR.data(), m);
        // interpolate each engine sample into two host samples (zero-stuff and filter, as a polyphase pair)
        for (int i = 0; i < m; i++) for (int k = 0; k < 2; k++) {
            float* hs = ihist[k]; ipos[k] = (ipos[k] + 1) & 15; const float x = (k ? oR : oL)[i]; hs[ipos[k]] = x; hs[ipos[k] + 16] = x; const float* w = hs + ipos[k] + 1;
            for (int ph = 0; ph < 2; ph++) { float acc = 0; for (int t = 0; t < 16; t++) acc += rp[ph][t] * w[t]; fifo[k][(fh + fcount + ph) & 0xFFFF] = 2.f * acc; }
            if (k == 1) fcount += 2;
        }
        (void)half;
        const float gd = std::cos(1.5707963f * c.mix), gw = std::sin(1.5707963f * c.mix), og = std::pow(10.f, c.level / 20.f);
        for (int i = 0; i < n; i++) {
            float wl = 0, wr = 0; if (fcount > 0) { wl = fifo[0][fh & 0xFFFF]; wr = fifo[1][fh & 0xFFFF]; fh++; fcount--; }
            float yl = (L[i] * gd + wl * gw) * og, yr = (R[i] * gd + wr * gw) * og;
            for (float* x : {&yl, &yr}) { const float v = std::fabs(*x); if (v > .9f) *x = std::copysign(.9f + .1f * std::tanh((v - .9f) / .1f), *x); }      // a soft ceiling just under full scale
            L[i] = yl; R[i] = yr;
        }
    }
    void setResponse(int r) { r = std::min(2, std::max(0, r)); if (r == c.response && eng) return; c.response = r; }
    pxs::Engine* build(int resp) { auto* e = new pxs::Engine(); e->prepare(sr, resp); e->start(); return e; }
};

}  // namespace etha
