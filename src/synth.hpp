// The sound behind Orca on the handheld: 16 voices (Lamina's engines), each listening on one Orca/MIDI channel, mixed per channel.
// Orca's own MIDI messages (':' notes, '!' controllers) are the only way in, so a patch is played exactly as Orca writes it.
// Channel 8 is routed onto its own bus (floor 1 of the engine) so the ETHA effect can live there and nowhere else.
#pragma once
#include "lamina/engine.hpp"
#include "etha.hpp"
#include "lpsynth/presets.hpp"      // the LP SYNTH polysynth and its factory patches
#include <cstdio>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <functional>
#include <map>
#include <cstring>

// a tiny worker pool: run(count, fn) calls fn(0..count-1) spread over the audio thread and the workers (the LP SYNTH instances are independent, so they render side by side on the other cores)
// jobs are handed out through one atomic ticket (generation in the high bits), so a late worker can never touch a job from a run that already finished
struct Pool {
    std::vector<std::thread> th; std::mutex m; std::condition_variable cv; std::atomic<uint64_t> ticket{0}; std::atomic<int> done{0}; std::atomic<bool> quit{false}; const std::function<void(int)>* job = nullptr; int count = 0; uint32_t gen = 0;
    bool take(uint32_t g, int cnt, int& idx) { for (;;) { uint64_t t = ticket.load(); if ((uint32_t)(t >> 32) != g) return false; int i = (int)(t & 0xffffffffu); if (i >= cnt) return false; if (ticket.compare_exchange_weak(t, t + 1)) { idx = i; return true; } } }
    void start(int workers) { for (int w = 0; w < workers; w++) th.emplace_back([this] { uint32_t seen = 0; for (;;) { const std::function<void(int)>* j; int cnt; uint32_t g;
        { std::unique_lock<std::mutex> lk(m); cv.wait(lk, [&] { return quit.load() || gen != seen; }); if (quit) return; seen = g = gen; j = job; cnt = count; }
        int i; while (take(g, cnt, i)) { (*j)(i); done.fetch_add(1); } } }); }
    void run(int cnt, const std::function<void(int)>& fn) {
        if (th.empty() || cnt < 2) { for (int i = 0; i < cnt; i++) fn(i); return; }
        uint32_t g; { std::lock_guard<std::mutex> lk(m); job = &fn; count = cnt; done = 0; g = ++gen; ticket.store((uint64_t)g << 32); } cv.notify_all();
        int i; while (take(g, cnt, i)) { fn(i); done.fetch_add(1); }
        while (done.load() < cnt) { }      // the workers' last jobs take a fraction of a block
    }
    ~Pool() { quit = true; cv.notify_all(); for (auto& t : th) t.join(); }
};
namespace rack {

constexpr int NV = 16;                 // voices
constexpr int ETHA_CH = 8;             // the one channel that carries the ETHA effect
enum { PG_NONE = 0, PG_VOICE, PG_MIX, PG_ETHA, PG_TRIM, PG_BROWSE };

struct Rack {
    lam::Engine e;
    bool ready = false;
    int vch[NV];                       // the Orca channel each voice listens on (-1 = off); several voices on one channel play together
    float vlevel[NV];                  // each voice's own level; the channel fader multiplies it
    float chLevel[NV]; bool chMute[NV], chSolo[NV]; float chAct[NV];
    int held[NV][128]; uint32_t heldAge[NV][128];
    etha::Fx fx;                       // the ETHA effect, on channel 8 only
    // ---- LP SYNTH voices: the factory patches of the LP SYNTH polysynth. A channel that uses one gets a whole instance (8 notes, its own filter, chorus, delay and reverb), mixed in with the channel fader.
    static constexpr int E_LP = 100;
    std::vector<sy::Patch> lpPatches; sy::Synth* lp[NV] = {}; int lpIdx[NV]; int lpWake[NV] = {}; std::vector<float> lpL, lpR; std::vector<float> lpBL[NV], lpBR[NV]; Pool pool; int lpq0 = 0;
    float lpGain = 1.0f;               // how loud an LP patch sits against the other voices (set by measuring)
    void lpInit() {
        lpPatches = sy::factoryPatches(); std::stable_sort(lpPatches.begin(), lpPatches.end(), [](const sy::Patch& a, const sy::Patch& b) { return a.cat < b.cat; });
        for (int v = 0; v < NV; v++) lpIdx[v] = -1; lpL.assign(4096, 0.f); lpR.assign(4096, 0.f); for (int v = 0; v < NV; v++) { lpBL[v].assign(4096, 0.f); lpBR[v].assign(4096, 0.f); } { unsigned hc = std::thread::hardware_concurrency(); pool.start(hc >= 4 ? 3 : hc >= 3 ? 2 : 0); }
    }
    bool isLP(int v) const { return lpIdx[v] >= 0 && lp[v] != nullptr; }
    int lpq = 0;      // LP SYNTH quality: 0 FULL (8 voices, 4 unison), 1 BALANCED (6, 3), 2 LITE (4, 2) - the voices are what costs CPU
    void setLpq(int q) { lpq = std::max(0, std::min(2, q)); static const int vc[3] = {8, 6, 4}, uc[3] = {4, 3, 2}; for (int c = 0; c < NV; c++) if (lp[c]) { lp[c]->voiceCap = vc[lpq]; lp[c]->uniCap = uc[lpq]; } }
    void giveLP(int c, int idx, bool restore = false) {      // a channel's voice becomes LP patch idx (restore: a saved rack coming back, so keep its levels)
        if (!restore) killNotes(c);
        int N = (int)lpPatches.size(); if (N == 0) return; idx = std::max(0, std::min(N - 1, idx));
        if (!lp[c]) { lp[c] = new sy::Synth(); lp[c]->init(e.sr); }
        setLpq(lpq); sy::Synth& S = *lp[c]; S.allOff(); S.panic(); S.chorus.init(); S.delay.init(); S.rev.init(e.sr); S.limGain = 1.f; S.dlTimeS = 0.f; S.monoN = 0;
        const sy::Patch& pt = lpPatches[idx]; for (int i = 0; i < sy::NP; i++) S.p[i] = S.ps[i] = pt.v[i];
        S.p[sy::ARP_ON] = S.ps[sy::ARP_ON] = 0.f; S.p[sy::V_MODE] = S.ps[sy::V_MODE] = pt.v[sy::V_MODE]; S.bpm = e.bpm; S.snap();      // (the arpeggiator is Orca's own, per channel)
        for (int m = 0; m < 128; m++) held[c][m] = -1; lpIdx[c] = idx; lpWake[c] = (int)(e.sr * 20);
        if (restore) return;
        lam::Instrument& in = e.bank[c]; in = lam::Instrument(); in.engine = lam::E_MACRO; in.used = 1; in.tmpl = 0; in.preset = 1; in.pan = 0.f; snprintf(in.name, sizeof in.name, "%s", pt.name);
        vlevel[c] = 0.7f; vch[c] = c; applyMix();
    }
    void lpKnob(int v, int k, float f) {      // Orca's knobs 2..I on an LP voice
        static const int map[17] = {sy::F_CUT, sy::F_RES, sy::RV_MIX, sy::DL_MIX, sy::CH_MIX, sy::AE_A, sy::AE_D, sy::AE_S, sy::AE_R, sy::LIFE, sy::F_ENV, sy::DETUNE, sy::SPREAD, sy::DRIFT, sy::F_DRV, sy::SUBLVL, sy::GLIDE};
        if (k < 2 || k > 18 || !lp[v]) return; lp[v]->setParam(map[k - 2], f);
    }
    void lpRender(float* out, int n) {      // add every LP voice (stereo, with its own effects) to the engine's output; the instances render side by side on the pool
        int act[NV], na = 0; for (int v = 0; v < NV; v++) { if (!isLP(v) || vch[v] < 0 || lpWake[v] <= 0) continue; if (e.bank[v].level * lpGain <= 0.0001f) continue; act[na++] = v; }
        if (na == 0) return;
        for (int off = 0; off < n; off += 4096) {
            int m = std::min(4096, n - off);
            auto job = [&](int k) { int v = act[k]; sy::Synth& S = *lp[v]; S.bpm = e.bpm; S.render(lpBL[v].data(), lpBR[v].data(), m); };
            if (na >= 2 && m >= 192) pool.run(na, job); else for (int k = 0; k < na; k++) job(k);      // (tiny segments between events are not worth waking the workers)
            for (int k = 0; k < na; k++) { int v = act[k]; float g = e.bank[v].level * lpGain, pan = e.bank[v].pan, gl = g * (pan > 0 ? 1.f - pan : 1.f), gr = g * (pan < 0 ? 1.f + pan : 1.f);
                const float* L = lpBL[v].data(); const float* R = lpBR[v].data(); for (int i = 0; i < m; i++) { out[2 * (off + i)] += L[i] * gl; out[2 * (off + i) + 1] += R[i] * gr; } }
        }
        for (int k = 0; k < na; k++) { int v = act[k]; sy::Synth& S = *lp[v]; lpWake[v] -= n; if (S.active > 0) lpWake[v] = std::max(lpWake[v], (int)(e.sr * 4)); else if (S.meterL < 2e-5f && S.meterR < 2e-5f) lpWake[v] = 0; }      // (asleep again once the tail is inaudible)
    }
    // ---- arpeggiator (per channel; settings live in the voice: arp mode, arpRate, arpOct, arpGate, chord, num = steps) ----
    struct Arp { std::vector<int> held; std::vector<int> pool; float vel = 0.8f; double nextOn = 0, offAt = -1; int step = 0, sounding = -1, stepsLeft = 0; uint32_t rng = 12345u; bool active = false; };
    Arp arp[NV]; double nowS = 0;
    static float gateOf(const lam::Instrument& in) { return std::min(1.f, 0.1f * (in.arpGate + 1)); }
    double arpPeriod(const lam::Instrument& in) const { return lam::kDivBeats[std::min<int>(lam::N_DIV - 1, in.arpRate)] * 60.0 / std::max(20.f, e.bpm) * e.sr; }
    void arpRebuild(int v) {      // the notes the arp walks through: every held note, with its chord and octaves
        const lam::Instrument& in = e.bank[v]; Arp& a = arp[v]; a.pool.clear(); int ch = std::min<int>(lam::N_HCH - 1, in.chord), octs = 1 + std::min(3, (int)in.arpOct);
        std::vector<int> all; for (int o = 0; o < octs; o++) for (int n : a.held) for (int k = 0; k < lam::kHChN[ch]; k++) { int m = n + lam::kHCh[ch][k] + 12 * o; if (m <= 127) all.push_back(m); }
        if (in.arp == 7) a.pool = all; else { std::sort(all.begin(), all.end()); all.erase(std::unique(all.begin(), all.end()), all.end()); a.pool = all; }      // 7 = in the order played
    }
    int arpPick(int v) {
        const lam::Instrument& in = e.bank[v]; Arp& a = arp[v]; int n = (int)a.pool.size(); if (n == 0) return -1; int mode = in.arp, idx;
        switch (mode) {
            case 2: idx = n - 1 - (a.step % n); break;                                                  // DOWN
            case 3: { int c = std::max(1, 2 * (n - 1)); int k = a.step % c; idx = k < n ? k : c - k; } break;      // UP-DOWN
            case 4: { int c = std::max(1, 2 * (n - 1)); int k = a.step % c; idx = k < n ? n - 1 - k : n - 1 - (c - k); } break;      // DOWN-UP
            case 5: { a.rng ^= a.rng << 13; a.rng ^= a.rng >> 17; a.rng ^= a.rng << 5; idx = a.rng % n; } break;      // RANDOM
            default: idx = a.step % n; break;                                                           // UP, ORDER
        }
        a.step++; return a.pool[std::max(0, std::min(n - 1, idx))];
    }
    void arpFire(int v) {
        const lam::Instrument& in = e.bank[v]; Arp& a = arp[v]; double per = arpPeriod(in);
        if (a.sounding >= 0) { release(v, a.sounding); a.sounding = -1; }
        if (in.num > 0 && a.stepsLeft <= 0) { a.active = false; return; }
        int m = arpPick(v); if (m < 0) { a.active = false; return; }
        if (vch[v] >= 0 && audible(vch[v])) { start(v, vch[v], m, a.vel); a.sounding = m; }
        if (in.num > 0) a.stepsLeft--;
        a.offAt = nowS + per * gateOf(in); a.nextOn += per;
    }
    void render(float* out, int n) {      // the engine's audio, cut at every arpeggiator step so each one lands on its exact sample
        while (n > 0) {
            int seg = n;
            for (int v = 0; v < NV; v++) { Arp& a = arp[v]; if (!a.active && a.sounding < 0) continue;
                double nxt = a.active ? a.nextOn : 1e18; if (a.sounding >= 0 && a.offAt >= 0) nxt = std::min(nxt, a.offAt); seg = std::min(seg, (int)std::max(1.0, std::ceil(nxt - nowS))); }
            for (auto& x : evq) seg = std::min(seg, (int)std::max(1.0, std::ceil(x.at - nowS)));
            if (clockRun) seg = std::min(seg, (int)std::max(1.0, std::ceil(clockNext - nowS)));
            e.render(out, seg); lpRender(out, seg); if (recTap) for (int i = 0; i < seg; i++) recTap->push_back(0.5f * (out[2 * i] + out[2 * i + 1]));
            nowS += seg; out += 2 * seg; n -= seg;
            { const float dec = 1.6f * seg / e.sr; for (int c = 0; c < NV; c++) chAct[c] = std::max(0.f, chAct[c] - dec); }      // the mixer meters fall back
            if (!evq.empty()) { size_t w = 0; for (size_t r = 0; r < evq.size(); r++) { if (evq[r].at <= nowS) { uint8_t b[3] = {evq[r].b[0], evq[r].b[1], evq[r].b[2]}; send(b); } else evq[w++] = evq[r]; } evq.resize(w); }
            while (clockRun && nowS >= clockNext) { uint64_t t = tickCount.load(std::memory_order_relaxed); tickAt[t & 63] = clockNext; tickCount.store(t + 1, std::memory_order_release); clockNext += std::max(500.0, 60.0 / std::max(20.f, e.bpm) / 4.0 * e.sr); }
            for (int v = 0; v < NV; v++) { Arp& a = arp[v];
                if (a.sounding >= 0 && a.offAt >= 0 && nowS >= a.offAt) { release(v, a.sounding); a.sounding = -1; a.offAt = -1; }
                if (a.active && nowS >= a.nextOn) arpFire(v); }
        }
    }
    // ---- the sample library (the sampler picks a folder, then a file in it) ----
    std::vector<std::string> folders; std::vector<std::vector<int>> filesIn; bool haveSamples = false;
    std::string sampleDir;
    void rebuildFolders() {
        folders.clear(); filesIn.clear(); haveSamples = !e.samples.empty(); std::map<std::string, std::vector<int>> m;
        for (int i = 0; i < (int)e.samples.size(); i++) { const std::string& n = e.samples[i].name; size_t p = n.rfind('/'); m[p == std::string::npos ? std::string() : n.substr(0, p)].push_back(i); }
        for (auto& kv : m) { auto v = kv.second; std::sort(v.begin(), v.end(), [&](int a, int b) { return e.samples[a].name < e.samples[b].name; }); folders.push_back(kv.first); filesIn.push_back(v); }
        buildTree();
    }
    // the library as a folder tree, for the browser: every folder knows its sub-folders and its own files, and how many files are inside it in all
    struct DirNode { std::vector<std::string> dirs; std::vector<int> files; int total = 0; };
    std::map<std::string, DirNode> tree;
    void buildTree() {
        tree.clear(); tree[""] = DirNode();
        for (int i = 0; i < (int)e.samples.size(); i++) {
            const std::string& n = e.samples[i].name; std::string parent; size_t pos = 0; tree[""].total++;
            while (true) { size_t sl = n.find('/', pos); if (sl == std::string::npos) break; std::string comp = n.substr(pos, sl - pos), child = parent.empty() ? comp : parent + "/" + comp;
                auto& pn = tree[parent]; if (std::find(pn.dirs.begin(), pn.dirs.end(), comp) == pn.dirs.end()) pn.dirs.push_back(comp); tree[child].total++; parent = child; pos = sl + 1; }
            tree[parent].files.push_back(i);
        }
        auto low = [](std::string x) { for (auto& c : x) c = (char)tolower((unsigned char)c); return x; };
        for (auto& kv : tree) { std::sort(kv.second.dirs.begin(), kv.second.dirs.end(), [&](const std::string& a, const std::string& b) { return low(a) < low(b); });
            std::sort(kv.second.files.begin(), kv.second.files.end(), [&](int a, int b) { return low(e.samples[a].name) < low(e.samples[b].name); }); }
    }
    void initSamples(const std::string& dir) { e.loadSamples(dir); e.startLoader(); sampleDir = dir; rebuildFolders(); }
    int addRecording(const std::string& rel) { int i = e.addSample(rel); if (i >= 0) rebuildFolders(); return i; }      // a file made while running joins the library
    int folderOf(int v) const {      // which folder this channel's chosen sample is in (0 if none)
        int si = e.sampleIndex(e.bank[v]); if (si < 0) return 0; for (int f = 0; f < (int)filesIn.size(); f++) for (int i : filesIn[f]) if (i == si) return f; return 0; }
    void chooseSample(int v, int idx) { if (idx < 0 || idx >= (int)e.samples.size()) return; snprintf(e.bank[v].sample, sizeof e.bank[v].sample, "%s", e.samples[idx].name.c_str()); }
    // ---- the clock, kept in the audio thread so every Orca frame (and every note it plays) lands on an exact sample ----
    struct Ev { double at; uint8_t b[3]; };
    std::vector<Ev> evq;                       // notes and controllers waiting for their sample (touched only while the audio device is locked)
    bool clockRun = false; double clockNext = 0; std::atomic<uint64_t> tickCount{0}; double tickAt[64] = {};
    void schedule(const uint8_t* b, double at) { Ev x; x.at = at; x.b[0] = b[0]; x.b[1] = b[1]; x.b[2] = b[2]; evq.push_back(x); }
    void startClock() { clockRun = true; clockNext = nowS; }
    void stopClockAndClear() { clockRun = false; evq.clear(); }
    bool pendingResp = false;      // the ETHA response was changed: the engine is rebuilt from the main thread
    bool auditioning = false; int audV = -1, audNote = 60;

    void init(float sr) {
        octInit();
        e.init(sr); e.nFloors = 2; e.playing = false; e.fxTarget.store(1);      // floor 1 = channel 8's bus
        e.resetPhase = true; e.masterLevel = 0.45f; e.glue = 0.25f;
        for (int v = 0; v < NV; v++) { chLevel[v] = 0.8f; chMute[v] = chSolo[v] = false; chAct[v] = 0.f; for (int m = 0; m < 128; m++) { held[v][m] = -1; heldAge[v][m] = 0; } }
        fx.hostSr = sr; e.busFx = [this](float* l, float* r, int n) { fx.process(l, r, n); };      // (the ETHA engine itself is only built while channel 8 has a voice)
        lpInit(); defaults(); ready = true;
    }
    int engIndexOfPreset(int eng, const char* nm) const { int n = 0; for (auto& p : e.presets) if (p.engine == eng) { if (!strcmp(p.name, nm)) return n; n++; } return 0; }
    void setPreset(int v, int eng, int k) {
        killNotes(v);
        dropLP(v);
        const auto* pd = e.presetAt(eng, k); e.applyPreset(e.bank[v], eng, k); e.bank[v].used = 1; e.bank[v].choSend = 0.f; e.bank[v].tmpl = 0; if (eng == lam::E_HYPER) { hyperFill(e.bank[v], std::min(lam::N_HCH - 1, (int)(e.bank[v].p[0] * (float)lam::N_HCH))); e.bank[v].hyScale = 0; e.bank[v].hyKey = 0; }
        { lam::Instrument& bi = e.bank[v]; lam::Mod a = bi.mod[0], b = bi.mod[1], o[2]; for (const lam::Mod& mm : {a, b}) { if (mm.src == 1) o[0] = mm; else if (mm.src == 2) o[1] = mm; } bi.mod[0] = o[0]; bi.mod[1] = o[1]; }
        // (a preset's LFO 1 goes in slot 1 and LFO 2 in slot 2; its other modulators are dropped)
        e.bank[v].arp = 0; e.bank[v].chord = 0; e.bank[v].num = 0; e.bank[v].arpRate = 4; e.bank[v].arpOct = 0; e.bank[v].arpGate = 4; if (pd) snprintf(e.bank[v].name, sizeof e.bank[v].name, "%s", pd->name);
        vlevel[v] = e.bank[v].level; applyMix();
    }
    // ---- the basic sounds of each synth (like the M8: run through these first, then presets) ----
    struct Basic { const char* name; int model; float timbre, colour; bool setsTimbre = false; };
    // every basic macro sound: the plain waves first, then the M8's list in its order, then ours
    static constexpr int N_MB = 48;
    static const Basic* macroBasics() { static const Basic b[N_MB] = {
        {"SINE", 8, 1.f, 0.f, true}, {"TRIANGLE", 8, 0.f, 0.f, true}, {"SAW", 0, .5f, .5f}, {"SQUARE", 1, .5f, .5f, true}, {"PULSE 25", 1, .2f, .5f, true}, {"PULSE 12", 1, .05f, .5f, true}, {"PWM", 14, .5f, .5f}, {"SUPERSAW", 15, .5f, .5f},
        {"CSAW", 16, .5f, .8f}, {"MORPH", 7, .5f, .5f}, {"SAW SQUARE", 17, .5f, .5f}, {"SINE TRIANGLE", 8, .5f, .5f}, {"BUZZ", 18, .5f, .3f}, {"SQUARE SUB", 19, .5f, .3f}, {"SAW SUB", 20, .5f, .3f},
        {"SQUARE SYNC", 21, .4f, .5f}, {"SAW SYNC", 10, .4f, .5f}, {"TRIPLE SAW", 22, .5f, .6f}, {"TRIPLE SQUARE", 23, .5f, .6f}, {"TRIPLE TRIANGLE", 24, .5f, .6f}, {"TRIPLE SINE", 25, .5f, .6f}, {"TRIPLE RING", 26, .4f, .4f},
        {"SAW SWARM", 27, .4f, .2f}, {"SAW COMB", 28, .5f, .7f}, {"TOY", 29, .3f, 0.f}, {"DIGITAL LP", 30, .5f, .2f}, {"DIGITAL PK", 31, .5f, .2f}, {"DIGITAL BP", 32, .5f, .2f}, {"DIGITAL HP", 33, .5f, .2f},
        {"VOSIM", 34, .4f, .5f}, {"VOWEL", 35, .0f, .5f}, {"VOWEL FOF", 36, .0f, .5f}, {"HARMONICS", 37, .3f, .4f}, {"FM", 38, .4f, .3f}, {"FEEDBACK FM", 39, .4f, .3f}, {"CHAOTIC FM", 40, .4f, .3f},
        {"PLUCKED", 41, .6f, .8f}, {"BOWED", 42, .5f, .3f}, {"BLOWN", 43, .5f, .4f}, {"FLUTED", 44, .4f, .3f}, {"STRUCK BELL", 6, .5f, .5f}, {"FILTERED NOISE", 45, .4f, .7f}, {"TWIN PEAKS", 46, .4f, .7f},
        {"CLOCKED NOISE", 47, .4f, .3f}, {"PARTICLE NOISE", 48, .4f, .7f}, {"GRANULAR CLOUD", 49, .5f, .3f}, {"FOLD", 2, .4f, .5f}, {"ORGAN", 9, .5f, .5f}}; return b; }
    int basicCount(int eng) const { return eng == lam::E_MACRO ? N_MB : eng == lam::E_FM ? 12 : eng == lam::E_SAMPLER ? 6 : lam::N_HCH; }
    std::string basicName(int eng, int i) const {
        if (eng == lam::E_SAMPLER) { static const char* sn[6] = {"ONE SHOT", "LOOP", "REVERSE", "4 SLICES", "8 SLICES", "16 SLICES"}; return sn[std::max(0, std::min(5, i))]; }
        if (eng == lam::E_MACRO) return macroBasics()[std::max(0, std::min(N_MB - 1, i))].name;
        if (eng == lam::E_FM) { static const char* an[12] = {"A>B>C>D", "[A+B]>C>D", "[A>B+C]>D", "[A>B+A>C]>D", "[A+B+C]>D", "[A>B>C]+D", "[A>B>C]+[A>B>D]", "[A>B]+[C>D]", "[A>B]+[A>C]+[A>D]", "[A>B]+[A>C]+D", "[A>B]+C+D", "A+B+C+D"}; return an[std::max(0, std::min(11, i))]; }
        return lam::kChordName[std::max(0, std::min(lam::N_HCH - 1, i))]; }
    int basicNear(int c) const {      // which basic sound a voice is closest to (for a preset: its model / algorithm / chord)
        const lam::Instrument& in = e.bank[c]; if (in.tmpl > 0) return in.tmpl - 1; float p0 = in.p[0];
        if (in.engine == lam::E_MACRO) { int m = std::min(lam::N_MACRO - 1, (int)(p0 * (float)lam::N_MACRO)); for (int i = 0; i < N_MB; i++) if (macroBasics()[i].model == m && (m != 8 || (in.p[1] > .75f) == (macroBasics()[i].timbre > .75f) || (in.p[1] > .25f && in.p[1] <= .75f && macroBasics()[i].timbre == .5f))) return i; return 0; }
        if (in.engine == lam::E_SAMPLER) { int sl = (int)(in.p[5] * 15.f + 0.5f) + 1; if (in.p[6] > .5f) return 2; if (sl >= 14) return 5; if (sl >= 7) return 4; if (sl >= 3) return 3; return in.p[4] > .25f ? 1 : 0; }
        if (in.engine == lam::E_FM) return std::min(11, (int)(p0 * 12.f)); return std::min(lam::N_HCH - 1, (int)(p0 * (float)lam::N_HCH)); }
    static void fmAlgorithm(lam::Instrument& in, int i) {      // routing only: which operators modulate which, and which ones you hear. Ratios, levels, shapes and envelopes are left alone.
        static const char* edges[12] = {"AB BC CD|D", "AC BC CD|D", "AB BD CD|D", "AB AC BD CD|D", "AD BD CD|D", "AB BC|CD", "AB BC BD|CD", "AB CD|BD", "AB AC AD|BCD", "AB AC|BCD", "AB|BCD", "|ABCD"};
        std::memset(in.fm.route, 0, sizeof in.fm.route); std::fill(in.fm.output, in.fm.output + 4, 0.f); in.fm.custom = 1;
        auto idx = [](char c) { return 3 - (c - 'A'); };
        std::string e = edges[std::max(0, std::min(11, i))]; size_t bar = e.find('|'); std::string mod = e.substr(0, bar), outs = e.substr(bar + 1);
        for (size_t k = 0; k + 1 < mod.size(); k += 3) in.fm.route[idx(mod[k + 1])][idx(mod[k])] = 4.f;
        int nOut = (int)outs.size(); for (char c : outs) in.fm.output[idx(c)] = 1.f / std::sqrt((float)std::max(1, nOut));
    }
    static void hyperFill(lam::Instrument& in, int chord) {      // the chord's notes into the six note slots
        chord = std::max(0, std::min(lam::N_HCH - 1, chord)); for (int k = 0; k < 6; k++) in.hyNote[k] = k < lam::kHChN[chord] ? (int8_t)lam::kHCh[chord][k] : (int8_t)99; in.hyNote[0] = 0; }
    void setBasic(int v, int eng, int i) {      // step to another basic sound of the same synth: only the shape changes, everything you set stays
        lam::Instrument& in = e.bank[v]; i = std::max(0, std::min(basicCount(eng) - 1, i));
        if (in.engine != eng) { initSound(v, eng, i); return; }
        if (eng == lam::E_MACRO) { const Basic& b = macroBasics()[i]; in.p[0] = (b.model + .5f) / (float)lam::N_MACRO; if (b.setsTimbre) { in.p[1] = b.timbre; in.p[2] = b.colour; } }
        else if (eng == lam::E_FM) { lam::fmToOperators(in); fmAlgorithm(in, i); in.p[0] = (i + .5f) / 12.f; }
        else if (eng == lam::E_SAMPLER) { if (i == 1) in.ownY |= 1; else in.ownY &= ~1; static const float sl[6] = {0, 0, 0, 3, 7, 15}; in.p[4] = i == 1 ? .5f : 0.f; in.p[6] = i == 2 ? 1.f : 0.f; in.p[5] = i >= 3 ? (sl[i] - 1) / 15.f : 0.f; }
        else { in.p[0] = (i + .5f) / (float)lam::N_HCH; hyperFill(in, i); }
        in.tmpl = (uint8_t)(i + 1); in.preset = 0; snprintf(in.name, sizeof in.name, "%s", basicName(eng, i).c_str());
    }
    // A synth change must never leave a note held: whatever this channel is sounding is released (and its arp, held-note bookkeeping and any LP instance cleared) before the new sound takes over.
    void killNotes(int v) {
        for (auto& vo : e.voices) if (vo.on && vo.slot == v) vo.lenT = vo.t;
        if (lp[v]) lp[v]->allOff();
        for (int m = 0; m < 128; m++) held[v][m] = -1;
        arp[v].held.clear(); arp[v].pool.clear(); arp[v].active = false; arp[v].sounding = -1; arp[v].stepsLeft = 0;
    }
    void dropLP(int v) { if (lpIdx[v] >= 0) { lpIdx[v] = -1; if (lp[v]) { lp[v]->allOff(); lp[v]->panic(); } } }
    // ---- one channel's whole voice, copied to another channel or stored in / read from a user-bank file (callers hold the audio lock)
    void copyVoice(int s, int d) {
        if (s == d || s < 0 || d < 0 || s >= NV || d >= NV || vch[s] < 0) return;
        killNotes(d); e.bank[d] = e.bank[s]; vlevel[d] = vlevel[s]; vch[d] = d;
        if (isLP(s)) { giveLP(d, lpIdx[s], true); for (int i = 0; i < sy::NP; i++) lp[d]->p[i] = lp[d]->ps[i] = lp[s]->p[i]; lp[d]->snap(); lpWake[d] = (int)(e.sr * 20); }
        else dropLP(d);
        applyMix();
    }
    bool saveVoice(const char* path, int v) {
        if (v < 0 || v >= NV || vch[v] < 0) return false; FILE* f = fopen(path, "wb"); if (!f) return false;
        uint32_t magic = 0x564F5831u, isz = (uint32_t)sizeof(lam::Instrument); int idx = isLP(v) ? lpIdx[v] : -1;
        fwrite(&magic, 4, 1, f); fwrite(&isz, 4, 1, f); fwrite(&e.bank[v], sizeof(lam::Instrument), 1, f); fwrite(&vlevel[v], 4, 1, f); fwrite(&idx, 4, 1, f);
        if (idx >= 0) fwrite(lp[v]->p, sizeof(float), sy::NP, f);
        fclose(f); return true;
    }
    bool loadVoice(const char* path, int d) {
        FILE* f = fopen(path, "rb"); if (!f) return false; uint32_t magic = 0, isz = 0; lam::Instrument in; float lv = 0.7f; int idx = -1; std::vector<float> q(sy::NP);
        bool ok = fread(&magic, 4, 1, f) == 1 && fread(&isz, 4, 1, f) == 1 && magic == 0x564F5831u && isz == sizeof(lam::Instrument) && fread(&in, sizeof in, 1, f) == 1 && fread(&lv, 4, 1, f) == 1 && fread(&idx, 4, 1, f) == 1;
        if (ok && idx >= 0) ok = fread(q.data(), sizeof(float), sy::NP, f) == (size_t)sy::NP; fclose(f); if (!ok) return false;
        killNotes(d); e.bank[d] = in; e.bank[d].used = 1; vlevel[d] = lv; vch[d] = d;
        if (idx >= 0) { giveLP(d, idx, true); for (int i = 0; i < sy::NP; i++) lp[d]->p[i] = lp[d]->ps[i] = q[i]; lp[d]->snap(); lpWake[d] = (int)(e.sr * 20); } else dropLP(d);
        applyMix(); return true;
    }
    static std::string peekVoice(const char* path) {      // the name stored in a bank slot, or "" when it is empty
        FILE* f = fopen(path, "rb"); if (!f) return ""; uint32_t magic = 0, isz = 0; lam::Instrument in; std::string r;
        if (fread(&magic, 4, 1, f) == 1 && fread(&isz, 4, 1, f) == 1 && magic == 0x564F5831u && isz == sizeof(lam::Instrument) && fread(&in, sizeof in, 1, f) == 1) r = in.name;
        fclose(f); return r;
    }
    void initSound(int v, int eng, int i) {
        killNotes(v); dropLP(v);      // a plain, dry starting point for one basic sound; everything else is yours to shape
        lam::Instrument in; in.engine = (uint8_t)eng; in.used = 1; i = std::max(0, std::min(basicCount(eng) - 1, i));
        float* p = in.p;
        if (eng == lam::E_MACRO) { const Basic& b = macroBasics()[i]; float q[8] = {(b.model + .5f) / (float)lam::N_MACRO, b.timbre, b.colour, 0.f, 0.f, 0.f, 0.f, 0.3f}; std::copy(q, q + 8, p); }
        else if (eng == lam::E_FM) {      // operator-by-operator FM like the M8: four operators (A..D = our operators 3..0), twelve algorithms
            float q[8] = {(i + .5f) / 12.f, (1 + .45f) / 8.99f, (1 + .45f) / 8.99f, (1 + .45f) / 8.99f, 0.f, 0.f, 0.f, 0.f}; std::copy(q, q + 8, p);
            in.fm = lam::FmPatch(); fmAlgorithm(in, i); auto idx = [](char c) { return 3 - (c - 'A'); }; std::vector<bool> isMod(4, true); for (int o = 0; o < 4; o++) isMod[o] = in.fm.output[o] == 0.f;
            static const float ratio[4] = {1.f, 2.f, 1.01f, 1.f};      // A B C D, as the M8 starts them
            for (int L = 0; L < 4; L++) { lam::FmOperator& op = in.fm.op[idx((char)('A' + L))]; op.ratio = ratio[L]; op.level = isMod[idx((char)('A' + L))] ? 0.4f : 1.f; op.attack = 0.005f; op.decay = 0.6f; op.sustain = 0.85f; op.release = 0.35f; op.shape = 0; op.feedback = 0.f; }
        }
        else if (eng == lam::E_SAMPLER) { float q[8] = {0.f, 0.f, 1.f, 0.5f, 0.f, 0.f, 0.f, 0.f}; std::copy(q, q + 8, p); static const float sl[6] = {0, 0, 0, 3, 7, 15}; p[4] = i == 1 ? .5f : 0.f; p[6] = i == 2 ? 1.f : 0.f; p[5] = i >= 3 ? (sl[i] - 1) / 15.f : 0.f; in.sample[0] = 0; }
        else { float q[8] = {(i + .5f) / (float)lam::N_HCH, .3f, .6f, .6f, 0.f, .3f, 0.f, 0.f}; std::copy(q, q + 8, p); hyperFill(in, i); in.hyScale = 0; in.hyKey = 0; }
        in.cutoff = 1.f; in.res = .1f; in.ftype = 0; in.atk = .05f; in.dec = .5f; in.sus = 1.f; in.rel = .35f; in.level = .7f; in.revSend = in.dlySend = in.choSend = 0.f; in.tmpl = (uint8_t)(i + 1); in.preset = 0; in.arp = 0; in.chord = 0; in.num = 0; in.arpRate = 4; in.arpOct = 0; in.arpGate = 4;
        if (eng == lam::E_MACRO && (macroBasics()[i].model == 1 || macroBasics()[i].model == 14)) in.level = .5f; else if (eng == lam::E_FM) in.level = .7f;      // square-ish waves and FM sit at about the same loudness as the rest
        if (eng == lam::E_SAMPLER) { in.atk = 0.f; in.sus = 1.f; in.rel = 0.2f; in.ownY = i == 1 ? 1 : 0; }
        for (auto& mm : in.mod) mm = lam::Mod{}; in.lfoSync = 3; in.lfoDiv1 = 10; in.lfoDiv2 = 13; in.lfo1 = in.lfo2 = 0.5f; in.lfoShape[0] = in.lfoShape[1] = 0;
        snprintf(in.name, sizeof in.name, "%s", basicName(eng, i).c_str());
        e.bank[v] = in; vlevel[v] = in.level; vch[v] = v; applyMix(); }
    void defaults() {      // every channel starts empty: you give each channel the voice you want
        for (int v = 0; v < NV; v++) { initSound(v, lam::E_MACRO, 0); vch[v] = -1; }
    }
    // the voices you can give a channel: one flat list through the three engines (ambient sounds first), plus "empty"
    static constexpr int NENG = 4; static constexpr int ENG_LIST[4] = {lam::E_MACRO, lam::E_FM, lam::E_HYPER, lam::E_SAMPLER};
    int flatCount() const { int n = 0; for (int i = 0; i < NENG; i++) n += e.presetCount(ENG_LIST[i]); return n + (int)lpPatches.size(); }
    bool flatAt(int idx, int& eng, int& k) const { for (int i = 0; i < NENG; i++) { int c = e.presetCount(ENG_LIST[i]); if (idx < c) { eng = ENG_LIST[i]; k = idx; return true; } idx -= c; } if (idx >= 0 && idx < (int)lpPatches.size()) { eng = E_LP; k = idx; return true; } return false; }
    int flatIndex(int c) const {      // 0 = empty, else 1 + position in the list
        if (vch[c] < 0) return 0; if (isLP(c)) { int b = 0; for (int i = 0; i < NENG; i++) b += e.presetCount(ENG_LIST[i]); return 1 + b + lpIdx[c]; } int base = 0; for (int i = 0; i < NENG; i++) { if (ENG_LIST[i] == e.bank[c].engine) return 1 + base + std::max(0, (int)e.bank[c].preset - 1); base += e.presetCount(ENG_LIST[i]); } return 1; }
    void giveVoice(int c, int pos) {      // pos 0 = empty
        if (pos <= 0) { for (int m = 0; m < 128; m++) release(c, m); vch[c] = -1; dropLP(c); applyMix(); return; }
        int eng, k; if (!flatAt(pos - 1, eng, k)) return; if (eng == E_LP) { giveLP(c, k); return; } setPreset(c, eng, k); vch[c] = c; applyMix();
    }
    bool anySolo() const { for (int c = 0; c < NV; c++) if (chSolo[c]) return true; return false; }
    bool audible(int ch) const { if (ch < 0) return false; return anySolo() ? chSolo[ch] : !chMute[ch]; }
    void applyMix() {      // a voice's loudness = its own level x its channel's fader, and silent when muted (or when something else is soloed)
        for (int v = 0; v < NV; v++) {
            int c = vch[v]; float g = (c >= 0 && audible(c)) ? chLevel[c] / 0.8f : 0.f;
            e.bank[v].used = 1; e.bank[v].level = vlevel[v] * g;
        }
    }
    int firstVoice(int ch) const { for (int v = 0; v < NV; v++) if (vch[v] == ch) return v; return -1; }
    int voiceCount(int ch) const { int n = 0; for (int v = 0; v < NV; v++) if (vch[v] == ch) n++; return n; }

    bool sampOneShot(int v) const { return e.bank[v].engine == lam::E_SAMPLER && !(e.bank[v].ownY & 1); }      // a one-shot sample plays to its end whatever happens to the note (ownY bit 0 = follow the note, bit 1 = a new note cuts the old)
    void release(int v, int midi) {
        if (isLP(v)) { lp[v]->noteOff(midi); held[v][midi] = -1; return; }
        if (sampOneShot(v)) { held[v][midi] = -1; return; }
        int i = held[v][midi]; if (i >= 0 && e.voices[i].on && e.voices[i].age == heldAge[v][midi]) e.voices[i].lenT = e.voices[i].t; held[v][midi] = -1;
    }
    void start(int v, int ch, int midi, float vel) {
        if (isLP(v)) { lp[v]->noteOn(midi, std::max(1, (int)std::lround(vel * 127.f))); held[v][midi] = 1; lpWake[v] = (int)(e.sr * 20); return; }
        if (e.bank[v].engine == lam::E_SAMPLER && (e.bank[v].ownY & 2)) for (auto& vo : e.voices) if (vo.on && vo.slot == v && !vo.rel) vo.lenT = vo.t;      // retrigger = cut: the new hit chokes the one still playing
        release(v, midi); e.lastVoiceIdx = -1; e.forceHz = sampOneShot(v) ? 523.2511f : 440.f * std::pow(2.f, (midi - 69) / 12.f);      // a one-shot sample plays at its own speed whatever the note (C5 is the sample's natural pitch); FOLLOW NOTE transposes it
       
        e.triggerVoice(ch == ETHA_CH ? 1 : 0, midi - 60, v, 0, 3, true, std::max(0.1f, vel), false, 2); e.forceHz = 0.f;
        if (e.lastVoiceIdx >= 0 && e.voices[e.lastVoiceIdx].on) { e.voices[e.lastVoiceIdx].lenT = 1e6f; held[v][midi] = e.lastVoiceIdx; heldAge[v][midi] = e.voices[e.lastVoiceIdx].age; }
    }
    void noteOn(int ch, int midi, int vel) {
        midi = std::max(0, std::min(127, midi)); chAct[ch] = std::max(chAct[ch], vel / 127.f);
        if (!audible(ch)) return;
        for (int v = 0; v < NV; v++) if (vch[v] == ch) {
            if (e.bank[v].arp == 0) { start(v, ch, midi, vel / 127.f); continue; }
            Arp& a = arp[v]; a.vel = vel / 127.f;
            if (e.bank[v].num > 0) { a.held.clear(); a.held.push_back(midi); a.stepsLeft = e.bank[v].num; }      // a counted arp: this note starts it, whatever happens to the note
            else if (std::find(a.held.begin(), a.held.end(), midi) == a.held.end()) a.held.push_back(midi);
            arpRebuild(v); if (!a.active) { a.active = true; a.step = 0; a.nextOn = nowS; } else if (e.bank[v].num > 0) { a.step = 0; a.nextOn = nowS; }
        }
    }
    void noteOff(int ch, int midi) {
        midi = std::max(0, std::min(127, midi));
        for (int v = 0; v < NV; v++) if (vch[v] == ch) {
            release(v, midi); if (e.bank[v].arp == 0 || e.bank[v].num > 0) continue;      // a counted arp ignores note-offs
            Arp& a = arp[v]; a.held.erase(std::remove(a.held.begin(), a.held.end(), midi), a.held.end()); arpRebuild(v);
            if (a.held.empty()) { a.active = false; if (a.sounding >= 0) { release(v, a.sounding); a.sounding = -1; } }
        }
    }
    void allOff() { evq.clear(); for (int v = 0; v < NV; v++) { arp[v].held.clear(); arp[v].pool.clear(); arp[v].active = false; arp[v].sounding = -1; arp[v].stepsLeft = 0; } for (auto& vo : e.voices) if (vo.on) vo.lenT = vo.t; for (int v = 0; v < NV; v++) for (int m = 0; m < 128; m++) held[v][m] = -1; for (int v = 0; v < NV; v++) if (lp[v]) lp[v]->allOff(); }
    void cc(int ch, int num, int val) {      // Orca's '!' sends controller 64 + knob (knob 0-Z), so the knobs are:
        // 0 level, 1 pan, 2 cutoff, 3 resonance, 4 reverb, 5 delay, 6 chorus, 7 attack, 8 decay, 9 sustain, A release, B-I the eight sound knobs; on channel 8: J mix, K hold, L stretch, M memory, N drive, O tone, P wobble, Q smear, R grains, S level, T key lock, U pulse, V flavour, W response, X key, Y on/off, Z all notes off
        int k = num - 64; if (k < 0 || k > 35) { if (num == 123) k = 35; else return; }
        float f = val / 127.f;
        if (k == 35 || num == 123) { for (int v = 0; v < NV; v++) if (vch[v] == ch) for (int m = 0; m < 128; m++) release(v, m); return; }
        if (ch == ETHA_CH && k >= 19 && k <= 34) {
            etha::Ctl& c = fx.c;
            switch (k) {
                case 19: c.mix = f; break; case 20: c.freeze = val >= 64; break; case 21: c.stretch = f; break; case 22: c.memory = 0.3f * std::pow(100.f, f); break;
                case 23: c.drive = 0.4f * std::pow(6.25f, f); break; case 24: c.tone = 0.5f * std::pow(4.f, f); break; case 25: c.wobble = 2.f * f; break; case 26: c.smear = f; break;
                case 27: c.grains = 1.5f * f; break; case 28: c.level = -24.f + 36.f * f; break; case 29: c.keyLock = 1.3f * f; break; case 30: c.pulse = f; break;
                case 31: c.flavour = std::min(5, (int)(f * 6.f)); break; case 32: { int r = std::min(1, (int)(f * 2.f)); if (r != c.response) { c.response = r; pendingResp = true; } } break;
                case 33: c.keyRoot = std::min(11, (int)(f * 12.f)); c.dirtyKey = true; break; case 34: c.on = val >= 64; break;
            }
            return;
        }
        for (int v = 0; v < NV; v++) if (vch[v] == ch) {
            lam::Instrument& in = e.bank[v];
            if (isLP(v) && k >= 2) { lpKnob(v, k, f); continue; }
            switch (k) {
                case 0: vlevel[v] = f; applyMix(); break; case 1: in.pan = f * 2.f - 1.f; break; case 2: in.cutoff = f; break; case 3: in.res = f; break;
                case 4: in.revSend = f; break; case 5: in.dlySend = f; break; case 6: in.choSend = f; break;
                case 7: in.atk = f; break; case 8: in.dec = f; break; case 9: in.sus = f; break; case 10: in.rel = f; break;
                default: if (k >= 11 && k <= 18) in.p[k - 11] = f; break;
            }
        }
    }
    std::vector<float>* recTap = nullptr;      // while set, everything Orca plays is also collected here (to record its own output)
    std::vector<double>* trace = nullptr;      // (tests) the sample each note-on really started on
    // ---- octave limits (Orca's own octave numbers 0..8): a note outside the range is moved by whole octaves into it, so the pitch name stays the same.
    // Applied once, to every note Orca makes (the synth and any external MIDI out alike); a note-off always gets the same note as its note-on, even if the range changed while it sounded.
    int octLo = 0, octHi = 8; int16_t foldMap[16][128];
    void octInit() { for (auto& r : foldMap) for (auto& x : r) x = -1; }
    void setOct(int lo, int hi) { octLo = std::max(0, std::min(8, lo)); octHi = std::max(octLo, std::min(8, hi)); }
    void limit(uint8_t* b) {
        int st = b[0] & 0xF0, ch = b[0] & 0x0F, n = b[1]; bool on = st == 0x90 && b[2] > 0, off = st == 0x80 || (st == 0x90 && !on); if (!(on || off) || n > 127) return;
        int lo = octLo == 0 ? 0 : 24 + 12 * octLo, hi = octHi == 8 ? 127 : 24 + 12 * octHi + 11, x = n; while (x < lo) x += 12; while (x > hi) x -= 12; x = std::max(0, std::min(127, x));
        if (on) foldMap[ch][n] = (int16_t)x; else if (foldMap[ch][n] >= 0) { x = foldMap[ch][n]; foldMap[ch][n] = -1; }
        b[1] = (uint8_t)x;
    }
    void send(const uint8_t* b) {      // a raw MIDI message from Orca
        if (trace && (b[0] & 0xF0) == 0x90 && b[2] > 0) trace->push_back(nowS);
        int st = b[0] & 0xF0, ch = b[0] & 0x0F;
        if (st == 0x90 && b[2] > 0) noteOn(ch, b[1], b[2]);
        else if (st == 0x80 || st == 0x90) noteOff(ch, b[1]);
        else if (st == 0xB0) cc(ch, b[1], b[2]);
    }
    void audition(int v, bool on) {      // hear a voice while editing it, without Orca
        if (on) { audV = v; start(v, vch[v] < 0 ? 0 : vch[v], audNote, 0.8f); auditioning = true; }
        else if (auditioning) { release(audV, audNote); auditioning = false; }
    }
    void tick(float dt) { for (int c = 0; c < NV; c++) chAct[c] = std::max(0.f, chAct[c] - dt * 1.6f); }

    // ---- keeping the rack between runs ----
    bool save(const char* path) { bool ok = saveCore(path); saveLP((std::string(path) + ".lp").c_str()); if (FILE* f = fopen((std::string(path) + ".oct").c_str(), "w")) { fprintf(f, "%d %d\n", octLo, octHi); fclose(f); } return ok; }
    bool load(const char* path) { bool ok = loadCore(path); loadLP((std::string(path) + ".lp").c_str()); if (FILE* f = fopen((std::string(path) + ".oct").c_str(), "r")) { int lo = 0, hi = 8; if (fscanf(f, "%d %d", &lo, &hi) == 2) setOct(lo, hi); fclose(f); } return ok; }
    bool saveLP(const char* path) {      // which channels are LP voices, which patch, and every knob as it was left
        FILE* f = fopen(path, "wb"); if (!f) return false; uint32_t magic = 0x4C503A32u, np = (uint32_t)sy::NP; fwrite(&magic, 4, 1, f); fwrite(&np, 4, 1, f);
        for (int v = 0; v < NV; v++) { int idx = isLP(v) ? lpIdx[v] : -1; fwrite(&idx, 4, 1, f); if (idx >= 0) fwrite(lp[v]->p, sizeof(float), sy::NP, f); }
        fclose(f); return true;
    }
    bool loadLP(const char* path) {
        FILE* f = fopen(path, "rb"); if (!f) return false; uint32_t magic = 0, np = 0; if (fread(&magic, 4, 1, f) != 1 || fread(&np, 4, 1, f) != 1 || (magic != 0x4C503A31u && magic != 0x4C503A32u) || np != (uint32_t)sy::NP) { fclose(f); return false; }
        const bool oldDivs = magic == 0x4C503A31u;      // saved before the sync lists reached 32 bars
        for (int v = 0; v < NV; v++) { int idx = -1; if (fread(&idx, 4, 1, f) != 1) break; if (idx < 0) continue; float q[sy::NP]; if (fread(q, sizeof(float), sy::NP, f) != (size_t)sy::NP) break;
            giveLP(v, idx, true); if (oldDivs) sy::migrateOldDivs(q, sy::NP); for (int i = 0; i < sy::NP; i++) lp[v]->p[i] = lp[v]->ps[i] = q[i]; lp[v]->snap(); }
        fclose(f); applyMix(); return true;
    }
    bool saveCore(const char* path) {
        FILE* f = fopen(path, "wb"); if (!f) return false;
        uint32_t magic = 0x4F52433Au, isz = (uint32_t)sizeof(lam::Instrument); fwrite(&magic, 4, 1, f); fwrite(&isz, 4, 1, f);
        for (int v = 0; v < NV; v++) { fwrite(&e.bank[v], sizeof(lam::Instrument), 1, f); fwrite(&vch[v], 4, 1, f); fwrite(&vlevel[v], 4, 1, f); }
        fwrite(chLevel, sizeof chLevel, 1, f); fwrite(chMute, sizeof chMute, 1, f); fwrite(&fx.c, sizeof fx.c, 1, f); fwrite(&e.masterLevel, 4, 1, f); fwrite(&e.retRev, 4, 1, f); fwrite(&e.retDly, 4, 1, f); fwrite(&e.retCho, 4, 1, f); fclose(f); return true;
    }
    bool loadCore(const char* path) {
        FILE* f = fopen(path, "rb"); if (!f) return false; uint32_t magic = 0, isz = 0;
        if (fread(&magic, 4, 1, f) != 1 || fread(&isz, 4, 1, f) != 1 || magic != 0x4F52433Au || isz != sizeof(lam::Instrument)) { fclose(f); return false; }
        lam::Instrument tmp[NV]; int ch[NV]; float lv[NV]; float cl[NV]; bool cm[NV]; bool ok = true;
        for (int v = 0; v < NV && ok; v++) ok = fread(&tmp[v], sizeof(lam::Instrument), 1, f) == 1 && fread(&ch[v], 4, 1, f) == 1 && fread(&lv[v], 4, 1, f) == 1;
        ok = ok && fread(cl, sizeof cl, 1, f) == 1 && fread(cm, sizeof cm, 1, f) == 1; etha::Ctl ec = fx.c; bool haveE = ok && fread(&ec, sizeof ec, 1, f) == 1; float mm[4] = {e.masterLevel, e.retRev, e.retDly, e.retCho}; bool haveM = haveE && fread(mm, 4, 4, f) == 4; fclose(f); if (!ok) return false; if (haveM) { e.masterLevel = mm[0]; e.retRev = mm[1]; e.retDly = mm[2]; e.retCho = mm[3]; } if (haveE) { fx.c = ec; fx.c.dirtyKey = true; pendingResp = true; }
        for (int v = 0; v < NV; v++) { e.bank[v] = tmp[v]; e.bank[v].used = 1; vch[v] = ch[v] >= 0 ? v : -1; vlevel[v] = lv[v]; chLevel[v] = cl[v]; chMute[v] = cm[v]; }
        applyMix(); return true;
    }
};

}  // namespace rack
