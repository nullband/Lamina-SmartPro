// PXS+ engine: a live Paulstretch-style spectral drone (multi-band, multi-pitch layers, chord lock), a soft granular cloud and a ghost of the motif,
// then warmth: smear, tape curve, wow and flutter. Header only. The audio thread never blocks; a worker thread computes the big FFT frames ahead of time.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>
namespace pxs {
constexpr int kLayers = 7, kBands = 6, kMaxGrains = 48, kCaptureLog2 = 21;
static const float kRatios[kLayers] = {.25f, .5f, 1.f, 1.5f, 2.f, 3.f, 4.f};
static const int kBandLog2[kBands] = {17, 16, 15, 14, 13, 12};
static const float kEdges[kBands - 1] = {120.f, 400.f, 1200.f, 3500.f, 8000.f};
// response profiles: 0 = Instant (short windows, ~60 ms behind the music), 1 = Quick (~0.4 s), 2 = Deep (the long classic drone, ~2.8 s)
static const int kProfLog2[3][kBands] = {{10, 10, 10, 9, 9, 9}, {14, 13, 13, 12, 12, 11}, {17, 16, 15, 14, 13, 12}};
static const int kProfMin[3] = {8, 9, 9};
static const double kProfSpan[3] = {2048.0 + 512.0, 16384.0 + 2048.0, 131072.0 + 4096.0};
static const double kProfMemCap[3] = {.06, .3, 1e9};
static const double kProfJump[3] = {.02, .08, .5};          // how far behind the newest sound the playhead re-enters (seconds)
static const float kProfGrain[3] = {.12f, .45f, 1.f};
static const double kProfLook[3] = {.035, .2, .5};           // how far ahead the worker keeps frames computed (more = safer against stalls, less = quicker to answer)
static const float kProfAgcRel[3] = {.6f, 1.2f, 2.5f};      // how slowly the auto level lets go (seconds)
static const float kProfEntry[3] = {.05f, .2f, .5f};        // how long a new sound takes to swell in after silence (seconds)
inline float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
inline uint32_t xs(uint32_t& r) { r ^= r << 13; r ^= r >> 17; r ^= r << 5; return r; }
inline float uni(uint32_t& r) { return (xs(r) & 0xFFFFFF) / 16777216.f; }
inline float gauss(uint32_t& r) { float s = 0; for (int i = 0; i < 4; i++) s += uni(r); return (s - 2.f) * 1.7320508f; }

struct RealFFT {      // a portable real FFT (the Accelerate one is Apple-only): a half-size complex FFT plus the real-signal split. The layout is the same packed one: re[k], im[k] for 0 < k < N/2, DC in re[0] and Nyquist in im[0].
    int n = 0, log2n = 0; std::vector<float> re, im; float rt = 1.f;
    int m = 0; std::vector<float> sc, ss, wc, ws, zr, zi; std::vector<uint32_t> rev;
    void init(int N) {
        n = N; m = N / 2; log2n = (int)std::lround(std::log2((double)N)); re.assign(m, 0.f); im.assign(m, 0.f); zr.assign(m, 0.f); zi.assign(m, 0.f);
        sc.assign(std::max(2, m), 0.f); ss.assign(sc.size(), 0.f); for (int half = 2; half < m; half <<= 1) for (int k = 0; k < half; k++) { double a = -2.0 * M_PI * k / (2 * half); sc[half + k] = (float)std::cos(a); ss[half + k] = (float)std::sin(a); }
        wc.resize(m + 1); ws.resize(m + 1); for (int k = 0; k <= m; k++) { double a = -2.0 * M_PI * k / N; wc[k] = (float)std::cos(a); ws[k] = (float)std::sin(a); }
        rev.resize(m); int lg = log2n - 1; for (int i = 0; i < m; i++) { uint32_t r = 0; for (int b = 0; b < lg; b++) if (i & (1 << b)) r |= 1u << (lg - 1 - b); rev[i] = r; }
        std::vector<float> x(N, 0.f), y(N); x[0] = 1.f; forward(x.data()); inverse(y.data()); rt = 1.f / std::max(1e-9f, y[0]); }
    void cfft(bool inv) {      // in place on zr, zi (size m); unnormalised. Twiddles are stored per stage (stage with half-length h lives at index h..2h-1) so the inner loop runs over contiguous memory and the compiler can use NEON.
        float* __restrict R = zr.data(); float* __restrict I = zi.data();
        for (int i = 0; i < m; i++) { uint32_t j = rev[i]; if ((int)j > i) { std::swap(R[i], R[j]); std::swap(I[i], I[j]); } }
        if (m >= 2) for (int i = 0; i < m; i += 2) { float ar = R[i], ai = I[i], br = R[i + 1], bi = I[i + 1]; R[i] = ar + br; I[i] = ai + bi; R[i + 1] = ar - br; I[i + 1] = ai - bi; }
        const float sg = inv ? -1.f : 1.f;
        for (int len = 4; len <= m; len <<= 1) { const int half = len >> 1; const float* __restrict c = sc.data() + half; const float* __restrict s = ss.data() + half;
            for (int i = 0; i < m; i += len) { float* __restrict ar = R + i; float* __restrict ai = I + i; float* __restrict br = R + i + half; float* __restrict bi = I + i + half;
                for (int k = 0; k < half; k++) { float tr = br[k] * c[k] - bi[k] * (sg * s[k]), ti = br[k] * (sg * s[k]) + bi[k] * c[k]; br[k] = ar[k] - tr; bi[k] = ai[k] - ti; ar[k] += tr; ai[k] += ti; } } } }
    void forward(const float* in) {
        for (int j = 0; j < m; j++) { zr[j] = in[2 * j]; zi[j] = in[2 * j + 1]; } cfft(false);
        for (int k = 1; k < m; k++) {
            float ar = zr[k], ai = zi[k], br = zr[m - k], bi = -zi[m - k];      // Z[k] and conj(Z[m-k])
            float er = .5f * (ar + br), ei = .5f * (ai + bi);                  // even part
            float dr = ar - br, di = ai - bi; float orr = .5f * di, oi = -.5f * dr;      // odd part = (Z - conj)/(2j)
            re[k] = er + orr * wc[k] - oi * ws[k]; im[k] = ei + orr * ws[k] + oi * wc[k]; }
        re[0] = zr[0] + zi[0]; im[0] = zr[0] - zi[0]; }
    void inverse(float* out) {
        float x0 = re[0], xm = im[0]; zr[0] = .5f * (x0 + xm); zi[0] = .5f * (x0 - xm);
        for (int k = 1; k < m; k++) {
            float ar = re[k], ai = im[k], br = re[m - k], bi = -im[m - k];      // X[k] and conj(X[m-k])
            float er = .5f * (ar + br), ei = .5f * (ai + bi), dr = .5f * (ar - br), di = .5f * (ai - bi);
            float orr = dr * wc[k] + di * ws[k], oi = di * wc[k] - dr * ws[k];      // times e^{+2 pi i k / N}
            zr[k] = er - oi; zi[k] = ei + orr; }
        cfft(true); for (int j = 0; j < m; j++) { out[2 * j] = 2.f * zr[j]; out[2 * j + 1] = 2.f * zi[j]; } }
};

struct Capture {      // a long ring of the last seconds of input
    std::vector<float> l, r; size_t mask = 0; std::atomic<uint64_t> head{0};
    void init() { size_t n = (size_t)1 << kCaptureLog2; l.assign(n, 0.f); r.assign(n, 0.f); mask = n - 1; head = 0; }
    inline float read(int ch, double pos) const {             // linear interpolation; positions before the start are silence
        if (pos < 0) return 0.f; const uint64_t h = head.load(std::memory_order_acquire); if (pos >= (double)h - 1) return 0.f;
        const uint64_t i = (uint64_t)pos; const float fr = (float)(pos - (double)i); const auto& b = ch ? r : l; return b[i & mask] * (1.f - fr) + b[(i + 1) & mask] * fr; }
};

struct Params {
    float speed = 1.f / 6.f;          // playhead speed through the captured memory (1 = real time, small = very slow)
    float memory = 12.f;              // seconds of past the playhead may wander over
    float layer[kLayers] = {0, 0, 1, 0, 0, 0, 0};
    float lockDepth = .65f;           // how strongly the drone is pulled onto the chord
    float gMix = .5f, gDensity = 7.f, gSizeLo = .8f, gSizeHi = 2.8f, gDetune = 14.f, gRev = .1f, gRatio[6] = {1, 1, 1, .5f, 2, 1}; int gNumRatios = 5;
    float ghost = .22f;               // the motif's ghost
    float drive = 1.f, tone = 6500.f, smear = .3f;
    float wowCt = 9.f, wowHz = .35f, flutterCt = 3.f;
    float pulseHz = 0.f, pulseDepth = 0.f;
    float mix = 1.f, out = 1.f; bool freeze = false;
};

struct Work {         // the window, scratch buffer and FFT for one window size; one worker thread runs every stream, so streams of the same size share one
    std::vector<float> win, tmp; RealFFT fft;
    void init(int log2w) { const int W = 1 << log2w; win.resize(W); for (int i = 0; i < W; i++) { float x = -1.f + 2.f * (i + .5f) / W; win[i] = std::pow(1.f - x * x, 1.25f); } tmp.assign(W, 0.f); fft.init(W); }
};

struct Stream {       // one band of one layer for one channel
    int W = 0, hop = 0, ch = 0, band = 0, layer = 0; uint32_t bandMask = 0; float ratio = 1.f; uint32_t rng = 1; uint64_t la = 0;
    std::vector<float> ring; Work* w = nullptr; uint64_t X = 0; size_t rmask = 0; std::atomic<uint64_t> rpos{0}, frontier{0}; uint64_t nextStart = 0; double P = 0; bool primed = false; uint32_t seenGen = 0;
    const std::vector<float>* mask = nullptr;
    void init(int log2w, float rat, int c, int b, int l, uint32_t seed, size_t lookahead, Work* work) {
        W = 1 << log2w; hop = W / 2; ratio = rat; ch = c; band = b; layer = l; rng = seed | 1; la = lookahead; w = work; X = std::max((uint64_t)hop * 2, (uint64_t)lookahead); size_t rs = 1; while (rs < (size_t)X + (size_t)W) rs <<= 1; ring.assign(rs, 0.f); rmask = rs - 1; }      // the ring only has to hold what is computed ahead plus one more frame
};

class Engine {
public:
    Params prm; double sr = 44100;
    int profile = 2; double span = 131072.0 + 4096.0, memCap = 1e9, jump = .5; float gScale = 1.f;
    void prepare(double sampleRate, int prof = 2) {
        stop(); works.clear(); sr = sampleRate; profile = std::min(2, std::max(0, prof)); span = kProfSpan[profile]; memCap = kProfMemCap[profile]; jump = kProfJump[profile]; gScale = kProfGrain[profile]; cap.init(); streams.clear(); phasor.resize(4096); for (int i = 0; i < 4096; i++) { phasor[i] = {std::cos(2 * 3.14159265f * i / 4096), std::sin(2 * 3.14159265f * i / 4096)}; }
        for (int l = 0; l < kLayers; l++) layerIdx[l].clear();
        for (int l = 0; l < kLayers; l++) for (int c = 0; c < 2; c++) {      // bands that end up with the same window size share one stream (their masks add up), so a short-window response does a third of the work
            std::map<int, uint32_t> groups; for (int b = 0; b < kBands; b++) { int lg = kProfLog2[profile][b]; if (kRatios[l] > 1.f) lg -= (int)std::floor(std::log2(kRatios[l]) + .01f); lg = std::max(lg, kProfMin[profile]); groups[lg] |= 1u << b; }
            for (auto& g : groups) { int b = 0; while (!(g.second & (1u << b))) b++;
                auto s = std::make_unique<Stream>(); s->init(g.first, kRatios[l], c, b, l, 2463534242u + (uint32_t)(l * 97 + b * 13 + c * 7 + 1), (size_t)(kProfLook[profile] * sr), getWork(g.first)); s->bandMask = g.second;
                layerIdx[l].push_back((int)streams.size()); streams.push_back(std::move(s)); } }
        for (int i = 0; i < kLayers * 2; i++) layerAgc[i] = .02f; for (auto& a : gAgc) a = .02f; delayL.assign((size_t)(1.2 * sr) + 8, 0.f); delayR.assign(delayL.size(), 0.f);
        wow.assign((size_t)(.12 * sr), 0.f); wowR.assign(wow.size(), 0.f); P = 0; head = 0; tones = {110.f, 130.81f, 164.81f, 246.94f, 220.f}; tonesVer = 1; lpState[0] = lpState[1] = lpState2[0] = lpState2[1] = 0; agc = .02f; pdry = .01f; pwet = .01f; matchG = 1.f; levEnv = 0; levG = 1.f; entryEnv = 0; entryG = 1.f; agcRel = kProfAgcRel[profile]; entTau = kProfEntry[profile]; started = true; }
    void setTones(const std::vector<float>& t) { std::lock_guard<std::mutex> l(tm); tones = t; tonesVer++; }
    void setPlayhead(double p) { P = p; }
    void setPulseTime(double seconds) { pulseT = seconds; }      // lock the pulse to the host's position (audio thread)
    double playhead() const { return P; }
    uint64_t captured() const { return cap.head.load(); }
    /// the last n captured samples as mono (for analysis threads); returns 0 until n samples exist
    size_t copyRecentMono(float* dst, size_t n) const {
        const uint64_t h = cap.head.load(std::memory_order_acquire); if (h < n + 8) return 0;
        for (size_t i = 0; i < n; i++) { const uint64_t p = h - n - 4 + i; dst[i] = .5f * (cap.l[p & cap.mask] + cap.r[p & cap.mask]); }
        return n; }
    // ---- audio thread
    void process(const float* inL, const float* inR, float* outL, float* outR, int n) {
        const Params p = prm; const float srf = (float)sr; const float hsRate = 1.f / (.3f * srf), levAtt = 1.f - std::exp(-1.f / (.004f * srf)), levRel = 1.f - std::exp(-1.f / (.35f * srf)), mAvg = 1.f - std::exp(-1.f / (1.2f * srf)), mSlew = 1.f - std::exp(-1.f / (.4f * srf)), entAtt = 1.f - std::exp(-1.f / (entTau * srf)), entRel = 1.f - std::exp(-1.f / (4.f * srf));
        for (int i = 0; i < n; i++) {
            const float xl = inL[i], xr = inR[i];
            if (!p.freeze) { uint64_t h = cap.head.load(std::memory_order_relaxed); cap.l[h & cap.mask] = xl; cap.r[h & cap.mask] = xr; cap.head.store(h + 1, std::memory_order_release); head = h + 1; }
            // the playhead crawls through the past; if it falls too far behind the present, or hits the end of a frozen memory, it jumps (the overlapping frames smooth the join)
            const double limit = (double)head - span, memEff = std::min((double)p.memory, memCap);
            if (p.freeze != wasFrozen) { wasFrozen = p.freeze; if (p.freeze) { P = std::max(0.0, limit - 1024.0); freezeGen.fetch_add(1, std::memory_order_release); } }      // Hold: take the newest sound, then stop moving
            hs += ((p.freeze ? 0.f : 1.f) - hs) * hsRate; holdScale.store(hs, std::memory_order_relaxed);      // freeze: the playhead eases to a stop, so the drone sustains in place instead of crawling on
            P = std::min(P + p.speed * hs, std::max(0.0, limit)); const double lag = limit - P;
            if (lag > memEff * sr || (p.freeze && P >= limit - 1.0)) P = std::max(0.0, limit - (p.freeze ? memEff * sr : std::min(jump * sr, .8 * memEff * sr)));
            Pshared.store(P, std::memory_order_relaxed);
            // layers
            float bl = 0, br = 0;
            for (int l = 0; l < kLayers; l++) { if (p.layer[l] < .003f) continue; float sl = 0, sr_ = 0;
                for (int si : layerIdx[l]) { Stream& s = *streams[si]; float v = readStream(s); (s.ch ? sr_ : sl) += v; }
                float& ag = layerAgc[l * 2]; { const float pw = (sl * sl + sr_ * sr_) * .5f; if (pw > 1e-8f) ag += (pw - ag) * (pw > ag ? 1.f / (.04f * srf) : 1.f / (agcRel * srf)); } float g = .2f / std::sqrt(ag + 1e-7f); g = std::min(g, 10.f); bl += sl * g * p.layer[l]; br += sr_ * g * p.layer[l]; }
            float gl = 0, gr = 0, hl = 0, hr = 0; grainStep(gcloud, p.gDensity / std::sqrt(gScale), p.gSizeLo * gScale, p.gSizeHi * gScale, p.gRatio, p.gNumRatios, p.gDetune, p.gRev, 1.f, .35f, gl, gr);
            if (p.ghost > .003f) { static const float gr3[3] = {.5f, .5f, 1.f}; grainStep(ghostCloud, 1.2f, 1.5f, 3.5f, gr3, 3, 6.f, 0.f, .6f, .12f, hl, hr); }
            { float& a = gAgc[0]; { const float pw = (gl * gl + gr * gr) * .5f; if (pw > 1e-8f) a += (pw - a) * (pw > a ? 1.f / (.04f * srf) : 1.f / (agcRel * srf)); } float g = std::min(10.f, .2f / std::sqrt(a + 1e-7f)); bl += gl * g * p.gMix; br += gr * g * p.gMix; }
            { float& a = gAgc[1]; { const float pw = (hl * hl + hr * hr) * .5f; if (pw > 1e-8f) a += (pw - a) * (pw > a ? 1.f / (.04f * srf) : 1.f / (agcRel * srf)); } float g = std::min(10.f, .2f / std::sqrt(a + 1e-7f)); bl += hl * g * p.ghost; br += hr * g * p.ghost; }
            // smear (a long soft room), warmth, tape curve, wow and flutter
            float sl2 = bl, sr2 = br;
            if (p.smear > .001f) { static const float dd[5] = {.211f, .337f, .529f, .761f, 1.07f}, gg[5] = {.55f, .5f, .45f, .4f, .35f}; const size_t N = delayL.size(); delayL[dpos] = bl; delayR[dpos] = br;
                for (int t = 0; t < 5; t++) { size_t k = (size_t)(dd[t] * srf); size_t ix = (dpos + N - k) % N; smL[t] += (delayL[ix] - smL[t]) * .35f; smR[t] += (delayR[ix] - smR[t]) * .35f; sl2 += smL[t] * gg[t] * p.smear; sr2 += smR[t] * gg[t] * p.smear; } dpos = (dpos + 1) % N; }
            const float a1 = 1.f - std::exp(-6.2831853f * p.tone / srf);
            lpState[0] += a1 * (sl2 - lpState[0]); lpState2[0] += a1 * (lpState[0] - lpState2[0]); lpState[1] += a1 * (sr2 - lpState[1]); lpState2[1] += a1 * (lpState[1] - lpState2[1]);
            float yl = lpState2[0], yr = lpState2[1];
            { const float pw = (yl * yl + yr * yr) * .5f; if (pw > 1e-8f) agc += (pw - agc) * (pw > agc ? 1.f / (.08f * srf) : 1.f / (agcRel * 1.2f * srf)); } const float ag = std::min(12.f, .2f * p.drive / std::sqrt(agc + 1e-7f)); yl *= ag; yr *= ag;
            const float bias = .12f, tb = std::tanh(bias); yl = (std::tanh(yl * 1.8f + bias) - tb) * kOutTrim; yr = (std::tanh(yr * 1.8f + bias) - tb) * kOutTrim;      // same saturation as before, then set well below full scale
            // wow and flutter: a modulated delay
            { const float t = (float)wowT; wowT += 1.0 / sr; const float epsW = p.wowCt * 5.78e-4f, A = epsW / (6.2831853f * std::max(.05f, p.wowHz)); float d = A * (std::sin(6.2831853f * p.wowHz * t) + .5f * std::sin(6.2831853f * p.wowHz * 1.7f * t + 1.3f) / 1.7f);
              d += (p.flutterCt * 5.78e-4f) / (6.2831853f * 6.5f) * std::sin(6.2831853f * 6.5f * t + .7f); const size_t N = wow.size(); wow[wpos] = yl; wowR[wpos] = yr; float dly = (float)(.04 + d) * srf; float rp = (float)wpos - dly; while (rp < 0) rp += (float)N;
              size_t i0 = (size_t)rp, i1 = (i0 + 1) % N; float fr = rp - (float)i0; yl = wow[i0] * (1 - fr) + wow[i1] * fr; yr = wowR[i0] * (1 - fr) + wowR[i1] * fr; wpos = (wpos + 1) % N; }
            if (p.pulseDepth > .001f) { float s = std::sin(3.14159265f * p.pulseHz * (float)pulseT); pulseT += 1.0 / sr; float e = (1.f - p.pulseDepth) + p.pulseDepth * s * s; yl *= e; yr *= e; }
            { const float pd = (xl * xl + xr * xr) * .5f, pwv = (yl * yl + yr * yr) * .5f;      // loudness match: the drone follows the loudness of the sound coming in (it holds the last level through silence)
              if (pd > 1e-8f) pdry += (pd - pdry) * mAvg; if (pwv > 1e-9f) pwet += (pwv - pwet) * mAvg;
              const float tg = std::min(6.f, std::max(.25f, std::sqrt(pdry / (pwet + 1e-12f)))); matchG += (tg - matchG) * mSlew; yl *= matchG; yr *= matchG; }
            { const float pk = std::max(std::fabs(yl), std::fabs(yr)); levEnv += (pk > levEnv ? levAtt : levRel) * (pk - levEnv); const float lg = std::min(1.f, kLevCeil / (levEnv + 1e-6f)); levG += (lg - levG) * (lg < levG ? .02f : .0004f);
              entryEnv += (levEnv > entryEnv ? entAtt : entRel) * (levEnv - entryEnv); const float ge = std::min(1.f, (entryEnv * 1.3f + .003f) / (levEnv + 1e-6f)); entryG += (ge - entryG) * (ge < entryG ? .004f : .002f);      // a sound arriving after a long silence swells in over a moment instead of slamming in
              yl *= levG * entryG; yr *= levG * entryG; }      // the drone's own ceiling: quick to catch a swell, slow to let go
            { const float gd = std::cos(1.5707963f * p.mix), gw = std::sin(1.5707963f * p.mix);      // equal-power crossfade: no dip in the middle
              outL[i] = (xl * gd + yl * gw) * p.out; outR[i] = (xr * gd + yr * gw) * p.out; }
        }
        (void)srf;
    }
    // ---- worker: computes spectral frames ahead of time. Call it in a loop (a thread does this live; the offline test calls it directly).
    void pump() {
        const Params p = prm; refreshTones();
        for (auto& sp : streams) { Stream& s = *sp; if (p.layer[s.layer] < .003f) { s.primed = false; continue; }
            if (!s.primed) { s.P = Pshared.load(); uint64_t cur = s.rpos.load(); s.nextStart = std::max<uint64_t>(s.nextStart, cur); s.frontier.store(std::max(s.frontier.load(), cur)); s.primed = true; }
            int guard = 0; while (s.nextStart + s.X / 64 < s.rpos.load() + s.X && guard++ < 64) computeFrame(s, p); }
    }
    void start() { if (running) return; running = true; worker = std::thread([this] { while (running) { pump(); std::this_thread::sleep_for(std::chrono::milliseconds(2)); } }); }
    void stop() { running = false; if (worker.joinable()) worker.join(); }
    ~Engine() { stop(); }
    uint64_t underruns = 0;
private:
    float hs = 1.f; std::atomic<float> holdScale{1.f}; bool wasFrozen = false; std::atomic<uint32_t> freezeGen{0}; float pdry = .01f, pwet = .01f, matchG = 1.f; float levEnv = 0, levG = 1.f, entryEnv = 0, entryG = 1.f, agcRel = 2.5f, entTau = .5f; static constexpr float kOutTrim = .38f, kLevCeil = .8f;
    Capture cap; std::vector<std::unique_ptr<Stream>> streams; std::vector<int> layerIdx[kLayers]; std::vector<std::pair<float, float>> phasor; std::atomic<double> Pshared{0}; double P = 0; uint64_t head = 0;
    std::vector<float> tones; std::mutex tm; uint64_t tonesVer = 1, builtVer = 0; std::vector<float> allTones; std::map<std::pair<int, int>, std::vector<float>> masks; uint64_t maskVer = 0;
    float layerAgc[kLayers * 2]; float gAgc[2] = {0, 0}; float agc = 0, lpState[2], lpState2[2]; std::vector<float> delayL, delayR, wow, wowR; size_t dpos = 0, wpos = 0; float smL[5] = {0}, smR[5] = {0}; double wowT = 0, pulseT = 0; bool started = false;
    std::atomic<bool> running{false}; std::thread worker;
    struct Grain { bool on = false; double pos = 0; double inc = 1; int age = 0, len = 0; bool rev = false; float l = 0, r = 0; float amp = 1; int kind = 0; };
    struct Cloud { Grain g[kMaxGrains]; double next = 0; uint32_t rng = 0x9E3779B9u; } gcloud, ghostCloud;
    std::map<int, std::unique_ptr<Work>> works;
    Work* getWork(int lg) { auto& p = works[lg]; if (!p) { p = std::make_unique<Work>(); p->init(lg); } return p.get(); }
    float readStream(Stream& s) {
        const uint64_t rp = s.rpos.load(std::memory_order_relaxed), f = s.frontier.load(std::memory_order_acquire); if (!s.primed) return 0.f; if (rp >= f) { underruns++; return 0.f; }
        float v = s.ring[rp & s.rmask]; s.ring[rp & s.rmask] = 0.f; s.rpos.store(rp + 1, std::memory_order_release); return v; }
    void refreshTones() {
        std::lock_guard<std::mutex> l(tm); if (tonesVer == builtVer) return; builtVer = tonesVer; allTones.clear();
        for (float t : tones) for (int o = -3; o < 8; o++) { float f = t * std::pow(2.f, (float)o); if (f > 20.f && f < (float)sr / 2) allTones.push_back(f); }
        masks.clear(); }
    const std::vector<float>& maskFor(int W, uint32_t bands, float depth) {
        auto key = std::make_pair(W, (int)bands); auto it = masks.find(key); if (it != masks.end()) return it->second;
        std::vector<float> m(W / 2 + 1); for (int k = 0; k <= W / 2; k++) { float f = std::max(1.f, (float)(k * sr / W)); float w = 0.f;
            for (int band = 0; band < kBands; band++) if (bands & (1u << band)) { float wb = 1.f; if (band > 0) wb *= clampf(std::log2(f / kEdges[band - 1]) / .5f + .5f, 0.f, 1.f); if (band < kBands - 1) wb *= 1.f - clampf(std::log2(f / kEdges[band]) / .5f + .5f, 0.f, 1.f); w += wb; }
            if (w > 0 && depth > .001f && f > 25.f) { float d = 1e9f; for (float t : allTones) d = std::min(d, std::fabs(1200.f * std::log2(f / t))); w *= (1.f - depth) + depth * std::exp(-(d / 38.f) * (d / 38.f)); }
            m[k] = w; }
        return masks.emplace(key, std::move(m)).first->second; }
    void computeFrame(Stream& s, const Params& p) {
        if (maskDepthBuilt != p.lockDepth) { masks.clear(); maskDepthBuilt = p.lockDepth; }
        { const uint32_t g = freezeGen.load(std::memory_order_acquire); if (s.seenGen != g) { s.seenGen = g; s.P = std::max(0.0, (double)cap.head.load(std::memory_order_acquire) - span - 1024.0); } }      // Hold was pressed: this stream reads the newest sound too
        if (!p.freeze) { const double lim = (double)cap.head.load(std::memory_order_acquire) - span, memEff = std::min((double)p.memory, memCap); if (s.P > lim) s.P = std::max(0.0, lim); else if (lim - s.P > memEff * sr) s.P = std::max(0.0, lim - std::min(jump * sr, .8 * memEff * sr)); }
        const auto& m = maskFor(s.W, s.bandMask, p.lockDepth); const int W = s.W; const double step = s.ratio;
        Work& wk = *s.w; for (int i = 0; i < W; i++) wk.tmp[i] = cap.read(s.ch, s.P + i * step) * wk.win[i];
        wk.fft.forward(wk.tmp.data()); float* re = wk.fft.re.data(); float* im = wk.fft.im.data();
        for (int k = 1; k < W / 2; k++) { float mag = std::sqrt(re[k] * re[k] + im[k] * im[k]) * m[k]; auto ph = phasor[xs(s.rng) & 4095]; re[k] = mag * ph.first; im[k] = mag * ph.second; }
        re[0] = 0; im[0] = 0;                                                       // DC and Nyquist are packed together in Accelerate's layout; drop both
        wk.fft.inverse(wk.tmp.data()); const float sc = wk.fft.rt * (1.f / 1.f);
        for (int i = 0; i < W; i++) s.ring[(s.nextStart + i) & s.rmask] += wk.tmp[i] * sc * wk.win[i];
        s.nextStart += s.hop; s.frontier.store(s.nextStart, std::memory_order_release);              // everything before the next frame's start is now final
        s.P += (double)s.hop * p.speed * (double)holdScale.load(std::memory_order_relaxed);
    }
    float maskDepthBuilt = -1.f;
    void grainStep(Cloud& c, float density, float sLo, float sHi, const float* ratios, int nr, float detCt, float revP, float panW, float scrub, float& oL, float& oR) {
        const float srf = (float)sr; c.next -= 1.0; if (c.next <= 0) {
            c.next += -std::log(std::max(1e-6f, uni(c.rng))) / std::max(.1f, density) * srf;
            for (auto& g : c.g) if (!g.on) {
                g.len = (int)(std::exp(std::log(sLo) + uni(c.rng) * (std::log(sHi) - std::log(sLo))) * srf); float r = ratios[xs(c.rng) % (uint32_t)nr] * std::pow(2.f, gauss(c.rng) * detCt / 1200.f);
                g.rev = uni(c.rng) < revP; double base = Pshared.load() + gauss(c.rng) * scrub * srf; double h = (double)head; double need = (double)g.len * r + 8; base = std::min(base, h - need); base = std::max(base, 0.0);
                g.inc = r; g.pos = g.rev ? base + need - 8 : base; g.age = 0; g.on = true; float pan = .5f + (uni(c.rng) - .5f) * panW; g.l = std::cos(pan * 1.5707963f); g.r = std::sin(pan * 1.5707963f); g.amp = std::exp(gauss(c.rng) * .25f); break; } }
        float l = 0, r = 0;
        for (auto& g : c.g) if (g.on) { float u = (float)g.age / (float)g.len; float w = g.rev ? (u * u * (1.f - clampf((u - .9f) / .1f, 0.f, 1.f))) : (.5f - .5f * std::cos(6.2831853f * u));
            double pos = g.rev ? g.pos - g.age * g.inc : g.pos + g.age * g.inc; float a = cap.read(0, pos), b = cap.read(1, pos); l += a * w * g.l * g.amp; r += b * w * g.r * g.amp; if (++g.age >= g.len) g.on = false; }
        oL = l; oR = r; }
};

// ---- the six sounds, as presets (the same numbers the prototype used), and a morph between any two
constexpr int kFlavours = 6;
static const char* kFlavourNames[kFlavours] = {"Warm drone", "Choir cloud", "Tape bloom", "Deep sub", "Glass shimmer", "Pulse bloom"};
inline Params flavour(int i) {
    Params p; for (int l = 0; l < kLayers; l++) p.layer[l] = 0; p.speed = 1.f / 6.f; p.memory = 12.f; p.pulseHz = 0; p.pulseDepth = 0;
    auto G = [&](std::initializer_list<float> r) { int k = 0; for (float x : r) if (k < 6) p.gRatio[k++] = x; p.gNumRatios = k; };
    // layer indices: 0 = x.25, 1 = x.5, 2 = x1, 3 = x1.5, 4 = x2, 5 = x3, 6 = x4
    switch (i) {
    case 0: p.layer[1] = .55f; p.layer[2] = 1.f; p.layer[4] = .22f; p.lockDepth = .65f; p.gMix = .5f; p.gDensity = 7; p.gSizeLo = .8f; p.gSizeHi = 2.8f; p.gDetune = 14; p.gRev = .10f; G({1, 1, 1, .5f, 2}); p.ghost = .22f; p.drive = 1.f; p.tone = 6500; p.wowCt = 9; p.wowHz = .35f; p.flutterCt = 3; break;
    case 1: p.layer[2] = .8f; p.layer[4] = .45f; p.layer[3] = .18f; p.lockDepth = .55f; p.gMix = .9f; p.gDensity = 14; p.gSizeLo = .45f; p.gSizeHi = 1.8f; p.gDetune = 22; p.gRev = .15f; G({1, 1, 2, 2, .5f, 1.5f}); p.ghost = .3f; p.drive = 1.1f; p.tone = 7500; p.wowCt = 12; p.wowHz = .5f; p.flutterCt = 5; break;
    case 2: p.layer[2] = 1.f; p.layer[1] = .7f; p.lockDepth = .5f; p.gMix = .6f; p.gDensity = 9; p.gSizeLo = 1.f; p.gSizeHi = 3.2f; p.gDetune = 18; p.gRev = .30f; G({1, 1, .5f, .5f, .75f}); p.ghost = .35f; p.drive = 1.6f; p.tone = 5200; p.wowCt = 16; p.wowHz = .28f; p.flutterCt = 7; break;
    case 3: p.layer[1] = 1.f; p.layer[2] = .5f; p.layer[0] = .6f; p.lockDepth = .75f; p.gMix = .4f; p.gDensity = 6; p.gSizeLo = 1.2f; p.gSizeHi = 3.5f; p.gDetune = 10; p.gRev = .12f; G({.5f, .5f, 1, .25f, 1}); p.ghost = .2f; p.drive = 1.4f; p.tone = 3800; p.wowCt = 7; p.wowHz = .22f; p.flutterCt = 2; break;
    case 4: p.layer[4] = 1.f; p.layer[5] = .5f; p.layer[2] = .45f; p.layer[6] = .18f; p.lockDepth = .7f; p.gMix = .8f; p.gDensity = 18; p.gSizeLo = .4f; p.gSizeHi = 1.4f; p.gDetune = 9; p.gRev = .2f; G({2, 2, 3, 1, 4, 1.5f}); p.ghost = .2f; p.drive = .8f; p.tone = 12000; p.wowCt = 6; p.wowHz = .3f; p.flutterCt = 1.5f; break;
    default: p.layer[2] = 1.f; p.layer[1] = .6f; p.lockDepth = .6f; p.gMix = .6f; p.gDensity = 10; p.gSizeLo = .6f; p.gSizeHi = 2.2f; p.gDetune = 25; p.gRev = .12f; G({1, 1, .5f, 2}); p.ghost = .25f; p.drive = 1.3f; p.tone = 5600; p.wowCt = 32; p.wowHz = .9f; p.flutterCt = 9; p.pulseHz = .7f; p.pulseDepth = .5f; break; }
    return p; }
inline Params morph(const Params& a, const Params& b, float t) {
    auto L = [&](float x, float y) { return x + (y - x) * t; }; Params p = t < .5f ? a : b;
    for (int l = 0; l < kLayers; l++) p.layer[l] = L(a.layer[l], b.layer[l]); p.speed = L(a.speed, b.speed); p.memory = L(a.memory, b.memory); p.lockDepth = L(a.lockDepth, b.lockDepth); p.gMix = L(a.gMix, b.gMix); p.gDensity = L(a.gDensity, b.gDensity);
    p.gSizeLo = L(a.gSizeLo, b.gSizeLo); p.gSizeHi = L(a.gSizeHi, b.gSizeHi); p.gDetune = L(a.gDetune, b.gDetune); p.gRev = L(a.gRev, b.gRev); p.ghost = L(a.ghost, b.ghost); p.drive = L(a.drive, b.drive); p.tone = std::exp(L(std::log(a.tone), std::log(b.tone)));
    p.smear = L(a.smear, b.smear); p.wowCt = L(a.wowCt, b.wowCt); p.wowHz = L(a.wowHz, b.wowHz); p.flutterCt = L(a.flutterCt, b.flutterCt); p.pulseHz = L(a.pulseHz, b.pulseHz); p.pulseDepth = L(a.pulseDepth, b.pulseDepth); p.mix = L(a.mix, b.mix); p.out = L(a.out, b.out); return p; }
}  // namespace pxs
