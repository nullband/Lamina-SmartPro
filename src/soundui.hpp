#include <dirent.h>
// ---- fallbacks, so a program that includes this file without ON AIR / colour themes (e.g. Lamina) still builds ----
#ifndef AIR_TAP
#define AIR_TAP(st, n) ((void)0)          // ON AIR hook: the Orca app defines this to push the synth's sound to the broadcaster
#endif
#ifndef SHADE_DEFINED
static Col shade(float t) { Uint8 v = (Uint8)(t * 255); return Col{v, v, v}; }          // panel greys (dark UI)
static Col tint(Col c, float t) { return Col{(Uint8)(c.r * t), (Uint8)(c.g * t), (Uint8)(c.b * t)}; }
#endif
// The sound pages shared by Orca and Lamina on the handheld: the audio callback, the voice rack's VOICES / MIXER / ETHA / TRIM / sample-browser pages and the recorder.
// Included textually into the host's main.cpp, which provides: Col + colours, R, gFont, fillRect/drawGlyphPx, Btn, held[], pg/pv/prow/mcur/pcol/phead/cwin, lockA/unlockA, toast, gRack, gAudio, patchesDir, openBrowse().
// ---------- sound: the voice rack, its two pages (VOICES and MIXER) and the audio device ----------
static double gCbMax = 0, gCbSum = 0; static long gCbN = 0, gCbLate = 0; static double gCbBudget = 0;      // how long each audio block took to make (a block that takes longer than it lasts is a dropout)
static void audioCb(void*, Uint8* stream, int len) {
#if defined(__aarch64__)
    { unsigned long f; asm volatile("mrs %0, fpcr" : "=r"(f)); if (!(f & (1ul << 24))) { f |= (1ul << 24); asm volatile("msr fpcr, %0" :: "r"(f)); } }      // flush denormals to zero: reverb and filter tails otherwise crawl on this CPU
#endif
    auto t0 = std::chrono::steady_clock::now(); gRack.render((float*)stream, len / 8); AIR_TAP((const float*)stream, len / 8);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); gCbMax = std::max(gCbMax, ms); gCbSum += ms; gCbN++; if (ms > gCbBudget) gCbLate++;
}
static const int ENGS[3] = {lam::E_MACRO, lam::E_FM, lam::E_HYPER};
struct Row { std::string label, val; std::function<void(int, bool)> adj; std::function<void()> act; };      // act: what pressing A on the row does (the rows with an action: TRIM, RECORD)
static std::string pct(float f) { char b[16]; snprintf(b, sizeof b, "%d", (int)std::lround(f * 99)); return b; }
#ifndef ORCA_BANK
static bool gUserMode[16] = {};
#endif
static const char* ENG_OPT[7] = {"EMPTY", "MACRO", "FM", "HYPER", "SAMPLER", "LP SYNTH", "USER"};
static std::vector<Row> chanHead0(int v) {      // synth type, then its basic sounds (saw, sine, square...), then presets: all chosen with the plain D-pad
    std::vector<Row> H; rack::Rack& K = gRack; lam::Instrument& in = K.e.bank[v];
    int ei = 0; if (K.vch[v] >= 0) for (int i = 1; i < 5; i++) if (rack::Rack::ENG_LIST[i - 1] == in.engine) ei = i;
    if (K.isLP(v)) ei = 5;
    if (gUserMode[v]) ei = 6;
    H.push_back({"SYNTH", ENG_OPT[ei], [v, ei](int d, bool) { int n = (ei + d + 7) % 7; if (n == 6) { gUserMode[v] = true; return; } gUserMode[v] = false; if (n == 0) gRack.giveVoice(v, 0); else if (n == 5) gRack.giveLP(v, 0); else gRack.initSound(v, rack::Rack::ENG_LIST[n - 1], 0); }});
    if (gUserMode[v]) return H;      // USER: the bank rows are added by chanHead()
    if (K.isLP(v)) {      // LP SYNTH: pick a category, then a patch (all 49 factory patches, in category order)
        int N = (int)K.lpPatches.size(), cur = K.lpIdx[v]; int cat = K.lpPatches[cur].cat;
        H.push_back({"CATEGORY", sy::kCatName[std::min<int>(sy::N_CAT - 1, cat)], [v, N, cur, cat](int d, bool) { int c2 = (cat + d + sy::N_CAT) % sy::N_CAT; for (int g = 0; g < sy::N_CAT; g++) { for (int i = 0; i < N; i++) if (gRack.lpPatches[i].cat == c2) { gRack.giveLP(v, i); return; } c2 = (c2 + d + sy::N_CAT) % sy::N_CAT; } }});
        H.push_back({"PATCH", K.lpPatches[cur].name, [v, N, cur](int d, bool jump) { int st = jump ? 5 : 1; gRack.giveLP(v, ((cur + d * st) % N + N) % N); }});
        return H;
    }
    if (K.vch[v] < 0) return H;
    int eng = in.engine, nb = K.basicCount(eng), cur = K.basicNear(v); bool fromPreset = in.tmpl == 0;
    if (eng != lam::E_SAMPLER) {      // a sampler has no basic sounds or presets: its sound is the sample
    H.push_back({"SOUND", fromPreset ? "(PRESET)" : K.basicName(eng, cur), [v, eng, nb, cur](int d, bool) { gRack.setBasic(v, eng, (cur + d + nb) % nb); }});
    int np = K.e.presetCount(eng), k = (in.tmpl == 0 && in.preset > 0) ? (int)in.preset - 1 : -1;
    H.push_back({"PRESET", k >= 0 ? std::string(in.name) : "-", [v, eng, np, k](int d, bool) { if (np <= 0) return; int n = k < 0 ? (d > 0 ? 0 : np - 1) : (k + d + np) % np; gRack.setPreset(v, eng, n); gRack.vch[v] = v; gRack.applyMix(); }});
    }
    if (eng == lam::E_SAMPLER) {      // pick the file: a folder, then a sample in it
        auto tail = [](std::string s, size_t n) { if (s.size() > n) s = "~" + s.substr(s.size() - n + 1); return s; };
        if (!K.haveSamples) { H.push_back({"FOLDER", "NO SAMPLES", [](int, bool) {}}); return H; }
        int nf = (int)K.folders.size(), f = K.folderOf(v); int si = K.e.sampleIndex(in);
        { int nin = (int)K.filesIn[f].size(); char cnt[24]; snprintf(cnt, sizeof cnt, " %d/%d", f + 1, nf);
          H.push_back({"FOLDER", tail(K.folders[f].empty() ? "(TOP)" : K.folders[f], 22) + cnt, [v, f, nf](int d, bool jump) { int st = jump ? 5 : 1; int nfn = ((f + d * st) % nf + nf) % nf; if (!gRack.filesIn[nfn].empty()) gRack.chooseSample(v, gRack.filesIn[nfn][0]); }, [] { openBrowse(); }}); (void)nin; }
        std::string nm = si < 0 ? "- NONE -" : K.e.samples[si].name; size_t sl = nm.rfind('/'); if (sl != std::string::npos) nm = nm.substr(sl + 1);
        { auto& L = K.filesIn[f]; int pos = -1; for (int i = 0; i < (int)L.size(); i++) if (L[i] == si) pos = i; char cnt[24]; snprintf(cnt, sizeof cnt, " %d/%d", pos + 1, (int)L.size());
          H.push_back({"SAMPLE", tail(nm, 22) + cnt, [v, f, si](int d, bool jump) { auto& L2 = gRack.filesIn[f]; if (L2.empty()) return; int n2 = (int)L2.size(), p = 0; for (int i = 0; i < n2; i++) if (L2[i] == si) p = i; int st = jump ? 10 : 1;
              int np = si < 0 ? (d > 0 ? 0 : n2 - 1) : (((p + d * st) % n2) + n2) % n2; gRack.chooseSample(v, L2[np]); }, [] { openBrowse(); }}); }
    }
    return H;
}
static const char* DLY_MODE[3] = {"MONO", "STEREO", "PING-PONG"};
// ---------- recording: the internal microphone (straight from the sound chip, as Lamina does) or Orca's own output ----------
static int recSource = 0;      // 0 = microphone, 1 = Orca's output
static bool recOn = false; static pid_t recPid = -1; static Uint32 recT0 = 0; static std::vector<float> recOut; static std::string recErr;
static std::string recPathTmp() { return "/tmp/orca_rec.wav"; }
static bool writeMono16(const std::string& path, const std::vector<int16_t>& d, int sr) {
    FILE* f = fopen(path.c_str(), "wb"); if (!f) return false; uint32_t dl = (uint32_t)(d.size() * 2), rl = 36 + dl, fmtl = 16, br = (uint32_t)sr * 2, srr = (uint32_t)sr; uint16_t fmt = 1, ch = 1, ba = 2, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&rl, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f); fwrite(&fmtl, 4, 1, f); fwrite(&fmt, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&srr, 4, 1, f); fwrite(&br, 4, 1, f); fwrite(&ba, 2, 1, f); fwrite(&bits, 2, 1, f); fwrite("data", 1, 4, f); fwrite(&dl, 4, 1, f);
    bool ok = fwrite(d.data(), 2, d.size(), f) == d.size(); fclose(f); return ok;
}
static std::string nextRecName() { for (int i = 1; i < 10000; i++) { char b[48]; snprintf(b, sizeof b, "rec/orca_%03d", i); struct stat st; if (stat((gRack.sampleDir + "/" + b + ".wav").c_str(), &st) != 0) return b; } return "rec/orca_x"; }
static void trimAndSave(std::vector<int16_t>& pcm, int sr) {      // the first and last moments hold the sound of the button, so a take longer than a second loses 0.15 s at each end
    size_t cut = pcm.size() > (size_t)(sr * 1.0) ? (size_t)(sr * 0.15) : 0; std::vector<int16_t> out(pcm.begin() + cut, pcm.end() - cut);
    int pk = 0; for (int16_t x : out) pk = std::max(pk, std::abs((int)x)); if (out.empty() || pk < 8) { toast("NOTHING WAS RECORDED"); return; }
    std::string rel = nextRecName(); mkdir((gRack.sampleDir + "/rec").c_str(), 0755);
    if (!writeMono16(gRack.sampleDir + "/" + rel + ".wav", out, sr)) { toast("COULD NOT SAVE THE RECORDING"); return; }
    int idx = gRack.addRecording(rel); if (idx < 0) { toast("SAVED " + rel + " (RESTART TO USE IT)"); return; }
    lockA(); gRack.chooseSample(pv, idx); unlockA(); toast("RECORDED " + rel);
}
static void recStart() {
    if (gRack.sampleDir.empty()) { toast("NO SAMPLE FOLDER TO SAVE INTO"); return; }
    recErr.clear();
    if (recSource == 1) { lockA(); recOut.clear(); recOut.reserve(48000 * 120); gRack.recTap = &recOut; unlockA(); recOn = true; recT0 = SDL_GetTicks(); return; }
#ifdef __linux__
    const char* ar = access("/usr/bin/arecord", X_OK) == 0 ? "/usr/bin/arecord" : access("/bin/arecord", X_OK) == 0 ? "/bin/arecord" : nullptr; if (!ar) { toast("NO MICROPHONE RECORDER ON THIS DEVICE"); return; }
    { int r = system("amixer -c 0 cset name='ADCL Input MIC1 Boost Switch' on >/dev/null 2>&1; amixer -c 0 cset name='ADCR Input MIC2 Boost Switch' on >/dev/null 2>&1"); (void)r; }
    remove(recPathTmp().c_str()); pid_t pid = fork(); if (pid < 0) { toast("COULD NOT START THE RECORDER"); return; }
    if (pid == 0) { int e = open("/dev/null", O_WRONLY); if (e >= 0) { dup2(e, 1); dup2(e, 2); } execl(ar, "arecord", "-q", "-D", "hw:0,0", "-f", "S16_LE", "-r", "48000", "-c", "2", "-t", "wav", recPathTmp().c_str(), (char*)nullptr); _exit(127); }
    recPid = pid; recOn = true; recT0 = SDL_GetTicks();
#else
    toast("MICROPHONE ONLY ON THE HANDHELD");
#endif
}
static void recStop() {
    if (!recOn) return; recOn = false;
    if (recSource == 1) { lockA(); gRack.recTap = nullptr; unlockA(); std::vector<int16_t> pcm(recOut.size()); float pk = 0; for (float x : recOut) pk = std::max(pk, std::fabs(x)); float g = pk > 0.001f ? 0.9f / pk : 1.f;
        for (size_t i = 0; i < recOut.size(); i++) pcm[i] = (int16_t)std::max(-32767.f, std::min(32767.f, recOut[i] * g * 32767.f)); recOut.clear(); recOut.shrink_to_fit(); trimAndSave(pcm, (int)gRack.e.sr); return; }
#ifdef __linux__
    if (recPid > 0) { kill(recPid, SIGINT); int st = 0; waitpid(recPid, &st, 0); recPid = -1; }
    { int r = system("amixer -c 0 cset name='ADCL Input MIC1 Boost Switch' off >/dev/null 2>&1; amixer -c 0 cset name='ADCR Input MIC2 Boost Switch' off >/dev/null 2>&1"); (void)r; }
    FILE* f = fopen(recPathTmp().c_str(), "rb"); if (!f) { toast("THE MICROPHONE GAVE NOTHING"); return; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET); std::vector<uint8_t> raw(std::max(0L, sz)); size_t got = fread(raw.data(), 1, raw.size(), f); fclose(f); raw.resize(got);
    size_t pos = 12; size_t dataAt = 0, dataLen = 0; while (pos + 8 <= raw.size()) { uint32_t cl; memcpy(&cl, &raw[pos + 4], 4); if (!memcmp(&raw[pos], "data", 4)) { dataAt = pos + 8; dataLen = std::min<size_t>(cl, raw.size() - dataAt); break; } pos += 8 + cl; }
    if (!dataAt) dataAt = 44, dataLen = raw.size() > 44 ? raw.size() - 44 : 0;
    size_t frames = dataLen / 4; std::vector<int16_t> pcm(frames); for (size_t i = 0; i < frames; i++) { int16_t l; memcpy(&l, &raw[dataAt + i * 4], 2); pcm[i] = l; }      // the left channel is the microphone
    trimAndSave(pcm, 48000);
#endif
}
static std::vector<std::string> gTitles;
static std::vector<std::vector<Row>> chanColsStd(int v) {      // a channel's page: four columns (sound, tone, fx, delay details)
    std::vector<std::vector<Row>> C(8); lam::Instrument& in = gRack.e.bank[v]; rack::Rack& K = gRack;
    auto fl = [&](int col, const char* name, float& x, float lo = 0.f, float hi = 1.f, bool mix = false) {
        C[col].push_back({name, pct((x - lo) / (hi - lo)), [&x, lo, hi, mix](int d, bool fine) { x = std::max(lo, std::min(hi, x + d * (fine ? 0.01f : 0.05f) * (hi - lo))); if (mix) gRack.applyMix(); }}); };
    if (K.vch[v] < 0) return C;      // an empty channel has nothing to set
    for (int i = 1; i < 8; i++) {      // (the first knob - model, algorithm or chord - is one of the selectors at the top)
        float& p = in.p[i];
        C[0].push_back({lam::kEngParam[in.engine][i], pct(p), [&p](int d, bool fine) { p = std::max(0.f, std::min(0.999f, p + d * (fine ? 0.01f : 0.05f))); }});
    }
    if (in.engine == lam::E_SAMPLER) {      // how a hit behaves: play to the end or follow the note; stack on the last hit or cut it
        C[0].push_back({"TRIGGER", (in.ownY & 1) ? "FOLLOW NOTE" : "ONE SHOT", [&in](int, bool) { in.ownY ^= 1; }});
        C[0].push_back({"RETRIGGER", (in.ownY & 2) ? "CUT" : "OVERLAP", [&in](int, bool) { in.ownY ^= 2; }});
    }
    fl(0, "LEVEL", K.vlevel[v], 0.f, 1.f, true);
    { char b[16]; int pp = (int)std::lround(in.pan * 100); if (std::abs(pp) < 3) snprintf(b, sizeof b, "CENTRE"); else snprintf(b, sizeof b, "%c %d", pp < 0 ? 'L' : 'R', std::abs(pp));
      C[0].push_back({"PAN", b, [&in](int d, bool fine) { in.pan = std::max(-1.f, std::min(1.f, in.pan + d * (fine ? 0.02f : 0.1f))); if (std::fabs(in.pan) < 0.05f) in.pan = 0.f; }}); }
    fl(1, "CUTOFF", in.cutoff); fl(1, "RESONANCE", in.res);
    C[1].push_back({"FILTER", in.ftype == 0 ? "LOWPASS" : in.ftype == 1 ? "HIGHPASS" : "BANDPASS", [&in](int d, bool) { in.ftype = (uint8_t)((in.ftype + d + 3) % 3); }});
    fl(1, "FILTER ENV", in.filterEnv); fl(1, "ATTACK", in.atk); fl(1, "DECAY", in.dec); fl(1, "SUSTAIN", in.sus); fl(1, "RELEASE", in.rel);
    static const char* RT[4] = {"ROOM", "HALL", "PLATE", "SPACE"};
    fl(2, "REVERB", in.revSend);
    C[2].push_back({"REVERB TYPE", RT[std::min<int>(3, in.revType)], [&in](int d, bool) { in.revType = (uint8_t)((in.revType + d + 4) % 4); }});
    fl(2, "REVERB SIZE", in.revSize); fl(2, "REVERB DECAY", in.revDecay);
    fl(2, "CHORUS", in.choSend);
    fl(3, "SEND", in.dlySend);
    C[3].push_back({"TIME", lam::kDivName[std::min<int>(lam::N_DIV - 1, in.dlyDiv)], [&in](int d, bool) { in.dlyFree = 0; in.dlyDiv = (uint8_t)std::max(0, std::min(lam::N_DIV - 1, (int)in.dlyDiv + d)); }});
    C[3].push_back({"MODE", DLY_MODE[std::min<int>(2, in.delay.mode)], [&in](int d, bool) { in.delay.mode = (uint8_t)((in.delay.mode + d + 3) % 3); }});
    fl(3, "FEEDBACK", in.dlyFb, 0.f, 0.9f);
    C[3].push_back({"RIGHT TIME", lam::kDivName[std::min<int>(lam::N_DIV - 1, in.delay.rightDiv)], [&in](int d, bool) { in.delay.rightFree = 0; in.delay.rightDiv = (uint8_t)std::max(0, std::min(lam::N_DIV - 1, (int)in.delay.rightDiv + d)); }});
    C[3].push_back({"TAPE", in.delay.tape ? "ON" : "OFF", [&in](int, bool) { in.delay.tape = in.delay.tape ? 0 : 1; }});
    fl(6, "WIDTH", in.delay.width); fl(6, "LOW CUT", in.delay.lowCut); fl(6, "HIGH CUT", in.delay.highCut); fl(6, "MODULATION", in.delay.modulation); fl(6, "MOD RATE", in.delay.modRate); fl(6, "DUCK", in.delay.duck);
    static const char* ARPN[8] = {"OFF", "UP", "DOWN", "UP-DOWN", "DOWN-UP", "RANDOM", "RANDOM", "AS PLAYED"};
    C[4].push_back({"MODE", ARPN[std::min<int>(7, in.arp)], [&in](int d, bool) { int a = in.arp; if (a == 6) a = 5; static const int seq[7] = {0, 1, 2, 3, 4, 5, 7}; int k = 0; for (int i = 0; i < 7; i++) if (seq[i] == a) k = i; in.arp = (uint8_t)seq[(k + d + 7) % 7]; }});
    C[4].push_back({"RATE", lam::kDivName[std::min<int>(lam::N_DIV - 1, in.arpRate)], [&in](int d, bool) { in.arpRate = (uint8_t)std::max(0, std::min(lam::N_DIV - 1, (int)in.arpRate + d)); }});
    C[4].push_back({"OCTAVES", std::to_string(1 + std::min(3, (int)in.arpOct)), [&in](int d, bool) { in.arpOct = (uint8_t)std::max(0, std::min(3, (int)in.arpOct + d)); }});
    C[4].push_back({"GATE", std::to_string(std::min(10, (int)in.arpGate + 1) * 10) + "%", [&in](int d, bool) { in.arpGate = (uint8_t)std::max(0, std::min(9, (int)in.arpGate + d)); }});
    C[4].push_back({"CHORD", lam::kChordName[std::min<int>(lam::N_HCH - 1, in.chord)], [&in](int d, bool) { in.chord = (uint8_t)((in.chord + d + lam::N_HCH) % lam::N_HCH); }});
    C[4].push_back({"STEPS", in.num == 0 ? "NOTE LENGTH" : std::to_string((int)in.num), [&in](int d, bool) { in.num = (uint8_t)std::max(0, std::min(32, (int)in.num + d)); }});
    {   // two LFOs: each aims at one thing, with its own wave, depth and speed (locked to the tempo, or free)
        static const char* LS[7] = {"SINE", "TRIANGLE", "RAMP UP", "RAMP DOWN", "SQUARE", "RANDOM", "SMOOTH RANDOM"};
        for (int k = 0; k < 2; k++) {
            lam::Mod& md = in.mod[k]; std::string pre = std::to_string(k + 1) + " ";
            if (md.src != 0 && md.src != k + 1) md.src = 0;      // (a preset's other modulators are not shown here)
            int di = md.src == 0 ? 0 : 1 + std::min<int>(6, md.dst);
            std::string dname = di == 0 ? "OFF" : di == 1 ? "CUTOFF" : di == 2 ? "PITCH" : di == 3 ? lam::kEngParam[in.engine][1] : di == 4 ? lam::kEngParam[in.engine][2] : di == 5 ? "LEVEL" : di == 6 ? "PAN" : "RESONANCE";
            C[5].push_back({pre + "DEST", dname, [&md, k](int d, bool) { int n = ((md.src == 0 ? 0 : 1 + std::min<int>(6, md.dst)) + d + 8) % 8; if (n == 0) md.src = 0; else { md.src = (uint8_t)(k + 1); md.dst = (uint8_t)(n - 1); if (md.amt == 0.f) md.amt = 0.5f; } md.mix = 1.f; }});
            C[5].push_back({pre + "WAVE", LS[std::min<int>(6, in.lfoShape[k])], [&in, k](int d, bool) { in.lfoShape[k] = (uint8_t)((in.lfoShape[k] + d + 7) % 7); }});
            { char b[16]; snprintf(b, sizeof b, "%+d", (int)std::lround(md.amt * 100)); C[5].push_back({pre + "DEPTH", b, [&md](int d, bool fine) { md.amt = std::max(-1.f, std::min(1.f, md.amt + d * (fine ? 0.01f : 0.05f))); if (std::fabs(md.amt) < 0.001f) md.amt = 0.f; }}); }
            bool sync = in.lfoSync & (1 << k); uint8_t& div = k ? in.lfoDiv2 : in.lfoDiv1; float& fr = k ? in.lfo2 : in.lfo1;
            C[5].push_back({pre + "SPEED", sync ? std::string(lam::kDivName[std::min<int>(lam::N_DIV - 1, div)]) : ([&] { char b[16]; snprintf(b, sizeof b, "%.2f HZ", lam::Engine::lfoRate(fr)); return std::string(b); })(),
                [&in, k, &div, &fr](int d, bool fine) { if (in.lfoSync & (1 << k)) div = (uint8_t)std::max(1, std::min(lam::N_DIV - 1, (int)div + d)); else fr = std::max(0.f, std::min(1.f, fr + d * (fine ? 0.005f : 0.03f))); }});
            C[5].push_back({pre + "LOCK", sync ? "TEMPO" : "FREE", [&in, k](int, bool) { in.lfoSync ^= (uint8_t)(1 << k); }});
        }
    }
    if (in.engine == lam::E_SAMPLER) {      // the sample: trim it, or record a new one
        C[7].push_back({"TRIM", "OPEN", [](int, bool) {}, [] { pg = rack::PG_TRIM; prow = 0; }});
        C[7].push_back({"SOURCE", recSource ? "OUTPUT" : "MIC", [](int, bool) { if (!recOn) recSource ^= 1; }});
        { std::string st = "READY"; if (recOn) { Uint32 s = (SDL_GetTicks() - recT0) / 1000; char b[24]; snprintf(b, sizeof b, "REC %u:%02u", s / 60, s % 60); st = b; }
          C[7].push_back({"RECORD", st, [](int, bool) {}, [] { if (recOn) recStop(); else recStart(); }}); }
    }
    if (in.engine == lam::E_HYPER) {      // the chord: which scale it bends into, and its six notes
        static const char* KN[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
        C[7].push_back({"SCALE", lam::kHScaleName[std::min<int>(lam::N_HSCALE - 1, in.hyScale)], [&in](int d, bool) { in.hyScale = (uint8_t)((in.hyScale + d + lam::N_HSCALE) % lam::N_HSCALE); }});
        C[7].push_back({"KEY", in.hyScale == 0 ? "-" : KN[in.hyKey % 12], [&in](int d, bool) { in.hyKey = (uint8_t)((in.hyKey + d + 12) % 12); }});
        for (int k = 0; k < 6; k++) { int8_t& nt = in.hyNote[k]; std::string val = nt == 99 ? "--" : (k == 0 && nt == 0 ? "ROOT" : "+" + std::to_string((int)nt));
            C[7].push_back({"NOTE " + std::to_string(k + 1), val, [&nt, k](int d, bool) { int cur = nt == 99 ? -1 : (int)nt; cur = std::max(k == 0 ? 0 : -1, std::min(36, cur + d)); nt = cur < 0 ? (int8_t)99 : (int8_t)cur; }}); }
    }
    std::rotate(C.begin() + 4, C.begin() + 6, C.begin() + 7);      // order: sound, tone, fx, delay, delay 2, arp, lfo
    if (in.engine == lam::E_HYPER || in.engine == lam::E_SAMPLER) std::rotate(C.begin() + 1, C.begin() + 7, C.begin() + 8); else C.pop_back();      // (hyper: the chord column goes right after the sound)
    return C;
}
static std::vector<std::vector<Row>> lpCols(int v) {      // an LP SYNTH voice: every knob of the polysynth, one column per section, then Orca's own level, pan and arpeggiator
    rack::Rack& K = gRack; sy::Synth& S = *K.lp[v]; auto std8 = chanColsStd(v);      // (only its LEVEL, PAN and ARP are used)
    std::vector<std::vector<Row>> C; gTitles.clear();
    auto run = [](int f, int n) { std::vector<int> r; for (int i = 0; i < n; i++) r.push_back(f + i); return r; };
    auto cat = [](std::vector<int> a, std::vector<int> b) { a.insert(a.end(), b.begin(), b.end()); return a; };
    auto add = [&](const char* title, std::vector<int> ps) {
        std::vector<Row> R;
        for (int q : ps) { const sy::ParamInfo& pi = sy::kParam[q];
            R.push_back({pi.name, sy::display(q, S.p[q]), [q, &S](int d, bool fine) { const sy::ParamInfo& pj = sy::kParam[q]; float& x = S.p[q];
                if (pj.kind == sy::K_STEP) { int st = std::max(0, std::min(pj.steps - 1, sy::stepOf(q, x) + d)); x = pj.steps > 1 ? (float)st / (pj.steps - 1) : 0.f; }
                else x = std::max(0.f, std::min(1.f, x + d * (fine ? 0.01f : 0.04f))); }}); }
        C.push_back(R); gTitles.push_back(title); };
    add("OSC 1", run(sy::O1_WAVE, 4)); add("OSC 2", run(sy::O2_WAVE, 4)); add("OSC 3", run(sy::O3_WAVE, 4)); add("VOICE", cat({sy::V_MODE}, run(sy::UNI, 5)));
    add("FILTER", run(sy::F_CUT, 6)); add("FILTER ENV", run(sy::FE_A, 4)); add("AMP ENV", run(sy::AE_A, 4));
    add("LIFE + TOUCH", cat({sy::LIFE}, cat(run(sy::T_VEL, 3), run(sy::T_AFTD, 3))));
    add("LFO 1", cat({sy::L1_RATE, sy::L1_DIV}, run(sy::L1_SHAPE, 5))); add("LFO 2", cat({sy::L2_RATE, sy::L2_DIV}, run(sy::L2_SHAPE, 5)));
    add("CHORUS", {sy::CH_MIX, sy::CH_RATE, sy::CH_DEPTH}); add("DELAY", {sy::DL_MIX, sy::DL_MODE, sy::DL_TIME, sy::DL_DIV, sy::DL_FB, sy::DL_TONE, sy::DL_WOW}); add("REVERB", cat({sy::RV_MIX, sy::RV_TYPE}, cat(run(sy::RV_SIZE, 3), {sy::RV_PRE})));
    add("SOURCES", {sy::O1_LVL, sy::O2_LVL, sy::O3_LVL, sy::SUBLVL, sy::NOISE});
    add("OUTPUT", {sy::M_LEVEL, sy::M_TUNE});
    { auto& L = std8[0]; if (L.size() >= 2) { C.back().push_back(L[L.size() - 2]); C.back().push_back(L[L.size() - 1]); } }      // Orca's LEVEL and PAN
    if (std8.size() > 5) { C.push_back(std8[5]); gTitles.push_back("ARP"); }
    return C;
}
static std::vector<std::vector<Row>> chanCols(int v) {
    rack::Rack& K = gRack; lam::Instrument& in = K.e.bank[v];
    if (K.isLP(v)) return lpCols(v);
    if (K.vch[v] < 0 || in.engine != lam::E_FM) { if (in.engine == lam::E_HYPER) gTitles = {"SOUND", "CHORD", "TONE", "FX", "DELAY", "DELAY 2", "ARP", "LFO"}; else if (in.engine == lam::E_SAMPLER) gTitles = {"SOUND", "SAMPLE", "TONE", "FX", "DELAY", "DELAY 2", "ARP", "LFO"}; else gTitles = {"SOUND", "TONE", "FX", "DELAY", "DELAY 2", "ARP", "LFO"}; return chanColsStd(v); }
    if (!in.fm.custom) { lockA(); lam::fmToOperators(in); unlockA(); }
    // FM: one column per operator (A..D), then the output/filter, fx and delay columns
    auto std4 = chanColsStd(v);      // [0] sound (unused here), [1] tone, [2] fx, [3] delay
    std::vector<std::vector<Row>> C; gTitles.clear();
    for (int L = 0; L < 4; L++) {
        lam::FmOperator& op = in.fm.op[3 - L]; std::vector<Row> R; char b[32];
        R.push_back({"SHAPE", lam::kFmShape[std::min<int>(lam::N_FMSHAPE - 1, op.shape)], [&op](int d, bool) { op.shape = (uint8_t)((op.shape + d + lam::N_FMSHAPE) % lam::N_FMSHAPE); }});
        snprintf(b, sizeof b, "%.2f", op.ratio); R.push_back({"RATIO", b, [&op](int d, bool fine) { op.ratio = std::max(0.0625f, std::min(32.f, op.ratio + d * (fine ? 0.01f : 0.25f))); }});
        snprintf(b, sizeof b, "%+d", (int)op.fine); R.push_back({"FINE", b, [&op](int d, bool fine) { op.fine = std::max(-100.f, std::min(100.f, op.fine + d * (fine ? 1.f : 5.f))); }});
        R.push_back({"LEVEL", pct(op.level), [&op](int d, bool fine) { op.level = std::max(0.f, std::min(1.f, op.level + d * (fine ? 0.01f : 0.05f))); }});
        R.push_back({"FEEDBACK", pct(op.feedback / 3.f), [&op](int d, bool fine) { op.feedback = std::max(0.f, std::min(3.f, op.feedback + d * (fine ? 0.03f : 0.15f))); }});
        auto tm = [&](const char* name, float& x) { char t[24]; snprintf(t, sizeof t, "%.3f S", x); R.push_back({name, t, [&x](int d, bool fine) { x = std::max(0.001f, std::min(8.f, x * std::pow(fine ? 1.05f : 1.3f, (float)d))); }}); };
        tm("ATTACK", op.attack); tm("DECAY", op.decay);
        R.push_back({"SUSTAIN", pct(op.sustain), [&op](int d, bool fine) { op.sustain = std::max(0.f, std::min(1.f, op.sustain + d * (fine ? 0.01f : 0.05f))); }});
        tm("RELEASE", op.release);
        C.push_back(R); gTitles.push_back(std::string("OPERATOR ") + char('A' + L));
    }
    std::vector<Row> out;      // output: level, pan, then the filter (the tone column's first rows, without the amp envelope)
    { char bb[16]; out.push_back({"LEVEL", pct(K.vlevel[v]), [v](int d, bool fine) { float& x = gRack.vlevel[v]; x = std::max(0.f, std::min(1.f, x + d * (fine ? 0.01f : 0.05f))); gRack.applyMix(); }});
      int pp = (int)std::lround(in.pan * 100); if (std::abs(pp) < 3) snprintf(bb, sizeof bb, "CENTRE"); else snprintf(bb, sizeof bb, "%c %d", pp < 0 ? 'L' : 'R', std::abs(pp));
      out.push_back({"PAN", bb, [&in](int d, bool fine) { in.pan = std::max(-1.f, std::min(1.f, in.pan + d * (fine ? 0.02f : 0.1f))); if (std::fabs(in.pan) < 0.05f) in.pan = 0.f; }}); }
    for (int i = 0; i < 4 && i < (int)std4[1].size(); i++) out.push_back(std4[1][i]);      // cutoff, resonance, filter, filter env
    C.push_back(out); gTitles.push_back("OUTPUT"); C.push_back(std4[2]); gTitles.push_back("FX"); C.push_back(std4[3]); gTitles.push_back("DELAY"); C.push_back(std4[4]); gTitles.push_back("DELAY 2"); C.push_back(std4[5]); gTitles.push_back("ARP"); C.push_back(std4[6]); gTitles.push_back("LFO");
    return C;
}
#ifdef ORCA_BANK
// ---- USER BANK: 24 voice slots kept in files (patches/voices/NN.voice). Pull up a preset, tweak it, SAVE it to a slot, then APPLY the slot to other channels.
static std::string gDelName; static Uint32 gDelUntil = 0;
static std::string bankDir() { return patchesDir + "/voices"; }
static std::string bankPath(const std::string& n) { return bankDir() + "/" + n + ".voice"; }
static std::vector<std::string> bankList() { std::vector<std::string> L; DIR* d = opendir(bankDir().c_str()); if (!d) return L; while (dirent* e = readdir(d)) { std::string f = e->d_name; if (f.size() > 6 && f.substr(f.size() - 6) == ".voice") L.push_back(f.substr(0, f.size() - 6)); } closedir(d); std::sort(L.begin(), L.end()); return L; }
static std::vector<Row> bankRows(int v) {      // USER: just SOUND (pick a saved sound) and DELETE. Saving is L2 + A from any synth.
    std::vector<Row> R; auto L = bankList();
    int cur = -1; for (int i = 0; i < (int)L.size(); i++) if (L[i] == gBankName) cur = i; if (cur < 0 && !L.empty()) { cur = 0; gBankName = L[0]; }
    std::string val = L.empty() ? std::string("NONE SAVED  (L2 + A SAVES)") : gBankName + "  " + std::to_string(cur + 1) + "/" + std::to_string(L.size());
    R.push_back({"SOUND", val, [L, cur, v](int d, bool) { if (L.empty()) return; gBankName = L[((cur + d) % (int)L.size() + (int)L.size()) % (int)L.size()]; gRack.loadVoice(bankPath(gBankName).c_str(), v); }});
    if (!L.empty()) R.push_back({"DELETE", gBankName + "  (A TWICE)", [](int, bool) {}, []() { Uint32 t = SDL_GetTicks(); if (gDelName == gBankName && t < gDelUntil) { remove(bankPath(gBankName).c_str()); toast("DELETED " + gBankName); gDelName.clear(); gBankName.clear(); } else { gDelName = gBankName; gDelUntil = t + 3000; toast("PRESS A AGAIN TO DELETE " + gBankName); } }});
    return R;
}
static std::vector<Row> chanHead(int v) { auto H = chanHead0(v); if (gUserMode[v]) for (auto& r : bankRows(v)) H.push_back(r); return H; }
#else
static std::vector<Row> chanHead(int v) { return chanHead0(v); }
#endif
static void txt(const std::string& t, int x, int y, int hs, Col c) { double adv = hs * 0.75 * 0.602; for (size_t i = 0; i < t.size(); i++) drawGlyphPx(t[i], x + int((i + .5) * adv), y + hs, hs, c); }
static void drawVoicePage() {
    fillRect(0, 0, 1280, 720, shade(0)); rack::Rack& K = gRack; lam::Instrument& in = K.e.bank[pv];
    auto cols = chanCols(pv); auto head = chanHead(pv); const int nh = (int)head.size(), nc = (int)cols.size();
    if (pcol >= nc || cols[pcol].empty()) pcol = 0; if (prow >= (int)cols[pcol].size()) prow = std::max(0, (int)cols[pcol].size() - 1);
    // ONE letter size and ONE row height for every synth, always (the worst case fits: a sampler's 11 rows, 16-letter values like OFF (AS WRITTEN)); three columns across, the label field a fixed 13 letters wide.
    // Nothing here depends on what is on the page, so nothing can resize while you turn a knob. (The tallest column anywhere is 11 rows; 13 would still fit.)
    const int hs = 28, rh = 36, colW = 1256 / 3; const int visible = std::min(nc, 3);
    std::string title = std::string("CHANNEL ") + "0123456789ABCDEF"[pv] + (pv == rack::ETHA_CH ? "  (ETHA)" : "") + "   " + (K.vch[pv] < 0 ? "EMPTY" : std::string(in.name));
    txt(title, 14, 6, hs + 6, pv == rack::ETHA_CH ? B_MED : B_INV);
    const double adv = hs * 0.4515; int y0 = hs + 24;
    for (int h = 0; h < nh; h++) { int y = y0 + h * rh; bool sel = phead == h;
        if (sel) fillRect(8, y - 2, std::min(1264, (int)((8 + 3 + 30) * adv) + 40), rh - 2, B_INV);
        txt(head[h].label, 16, y + (rh - hs) / 2 - 2, hs, sel ? F_INV : F_MED); txt(head[h].val, 16 + int(10 * adv), y + (rh - hs) / 2 - 2, hs, sel ? F_INV : F_HIGH); }
    int cy = y0 + std::max(nh, 3) * rh + 4;
    if (pcol < cwin) cwin = pcol; if (pcol >= cwin + visible) cwin = pcol - visible + 1; cwin = std::max(0, std::min(std::max(0, nc - visible), cwin));
    if (cwin > 0) txt("<", 0, cy, hs, B_INV); if (cwin + visible < nc) txt(">", 1280 - int(adv) - 4, cy, hs, B_INV);
    int th = std::max(16, (int)(hs * 0.7));
    for (int c = cwin; c < nc && c < cwin + visible; c++) {
        if (cols[c].empty()) continue; int x = 10 + (c - cwin) * colW; bool csel = c == pcol && phead < 0;
        txt(gTitles[c], x + 6, cy, th, csel ? B_INV : F_MED); fillRect(x + 6, cy + th + 6, colW - 20, 2, csel ? B_INV : shade(.2f));
        for (int i = 0; i < (int)cols[c].size(); i++) {
            int y = cy + th + 14 + i * rh; bool sel = csel && i == prow;
            if (sel) fillRect(x, y - 2, colW - 14, rh - 2, B_INV);
            txt(cols[c][i].label, x + 6, y + (rh - hs) / 2 - 2, hs, sel ? F_INV : F_MED); txt(cols[c][i].val, x + 6 + int(13 * adv), y + (rh - hs) / 2 - 2, hs, sel ? F_INV : F_HIGH);
        }
    }
    txt("UP/DOWN ROW  LEFT/RIGHT COLUMN  HOLD A + LEFT/RIGHT CHANGE (Y FINE)  L1/R1 CHANNEL  X MIXER  L2 + A SAVE TO USER", 14, 696, 20, F_MED);
}
static std::vector<Row> ethaRows() {
    std::vector<Row> r; etha::Ctl& c = gRack.fx.c;
    auto fl = [&](const char* name, float& x, float lo, float hi, std::string suffix = "") {
        char b[24]; snprintf(b, sizeof b, "%.2f%s", x, suffix.c_str()); std::string v = suffix.empty() ? pct((x - lo) / (hi - lo)) : std::string(b);
        r.push_back({name, v, [&x, lo, hi](int d, bool fine) { x = std::max(lo, std::min(hi, x + d * (fine ? 0.01f : 0.05f) * (hi - lo))); }}); };
    r.push_back({"ETHA", c.on ? "ON" : "OFF", [&c](int, bool) { c.on = !c.on; }});
    r.push_back({"FLAVOUR", pxs::kFlavourNames[c.flavour], [&c](int d, bool) { c.flavour = (c.flavour + d + pxs::kFlavours) % pxs::kFlavours; }});
    fl("MIX", c.mix, 0.f, 1.f);
    r.push_back({"HOLD", c.freeze ? "ON" : "OFF", [&c](int, bool) { c.freeze = !c.freeze; }});
    fl("STRETCH", c.stretch, 0.f, 1.f);
    { char b[24]; snprintf(b, sizeof b, "%.1f S", c.memory); r.push_back({"MEMORY", b, [&c](int d, bool fine) { c.memory = std::max(0.3f, std::min(30.f, c.memory * std::pow(fine ? 1.05f : 1.25f, (float)d))); }}); }
    r.push_back({"RESPONSE", etha::kRespName[c.response], [&c](int d, bool) { int n = std::max(0, std::min(1, c.response + d)); if (n != c.response) { c.response = n; gRack.pendingResp = true; } }});
    fl("DRIVE", c.drive, 0.4f, 2.5f); fl("TONE", c.tone, 0.5f, 2.f); fl("WOBBLE", c.wobble, 0.f, 2.f); fl("SMEAR", c.smear, 0.f, 1.f); fl("GRAINS", c.grains, 0.f, 1.5f);
    { char b[24]; snprintf(b, sizeof b, "%+.0f DB", c.level); r.push_back({"LEVEL", b, [&c](int d, bool fine) { c.level = std::max(-24.f, std::min(12.f, c.level + d * (fine ? 0.5f : 2.f))); }}); }
    fl("KEY LOCK", c.keyLock, 0.f, 1.3f);
    r.push_back({"KEY", etha::kKeyName[c.keyRoot], [&c](int d, bool) { c.keyRoot = (c.keyRoot + d + 12) % 12; c.dirtyKey = true; }});
    r.push_back({"SCALE", etha::kScaleName[c.scale], [&c](int d, bool) { c.scale = (c.scale + d + 8) % 8; c.dirtyKey = true; }});
    fl("PULSE", c.pulse, 0.f, 1.f); fl("PULSE RATE", c.pulseRate, 0.1f, 8.f);
    return r;
}
static void drawEthaPage() {
    fillRect(0, 0, 1280, 720, shade(0)); txt("ETHA   CHANNEL 8", 16, 8, 44, B_MED);
    auto rows = ethaRows(); if (prow >= (int)rows.size()) prow = (int)rows.size() - 1; int per = 9; const int hs = 38, rh = 54; const double adv = hs * 0.4515;
    for (int i = 0; i < (int)rows.size(); i++) {
        int col = i / per, ry = i % per, x = 14 + col * 636, y = 84 + ry * rh; bool sel = i == prow;
        if (sel) fillRect(x - 4, y - 4, 616, rh - 4, B_MED);
        txt(rows[i].label, x + 6, y + 4, hs, sel ? F_INV : F_MED); txt(rows[i].val, x + 6 + int(12 * adv), y + 4, hs, sel ? F_INV : F_HIGH);
    }
    txt("ORCA ! WITH KNOBS J-Y ON CHANNEL 8 STEERS THIS PAGE", 14, 590, 24, F_MED);
    txt("QUICK USES ABOUT HALF A CORE MORE: INSTANT IS THE SAFE ONE", 14, 622, 24, F_MED);
    txt("LEFT/RIGHT CHANGE   Y FINE   B BACK", 14, 690, 24, F_MED);
}
// ---------- the sample browser: click into a folder, click out, pick a file ----------
static std::string bdir; static int bsel = 0, btop = 0;
struct BEnt { bool dir; std::string name; int idx; int count; };      // a folder (with how many files are inside it) or a file
static std::vector<BEnt> browseList() {
    std::vector<BEnt> v; auto it = gRack.tree.find(bdir); if (it == gRack.tree.end()) return v;
    if (!bdir.empty()) v.push_back({true, "..", -1, 0});
    for (auto& d : it->second.dirs) { std::string full = bdir.empty() ? d : bdir + "/" + d; auto c = gRack.tree.find(full); v.push_back({true, d, -1, c == gRack.tree.end() ? 0 : c->second.total}); }
    for (int i : it->second.files) { std::string n = gRack.e.samples[i].name; size_t sl = n.rfind('/'); v.push_back({false, sl == std::string::npos ? n : n.substr(sl + 1), i, 0}); }
    return v;
}
static void browseSelectCurrent(const std::vector<BEnt>& L) {      // put the cursor on the channel's current sample
    int si = gRack.e.sampleIndex(gRack.e.bank[pv]); bsel = 0; btop = 0; if (si < 0) return;
    for (int i = 0; i < (int)L.size(); i++) if (!L[i].dir && L[i].idx == si) { bsel = i; btop = std::max(0, i - 6); }
}
static void openBrowse() {
    if (!gRack.haveSamples) { toast("NO SAMPLES ON THIS DEVICE"); return; }
    int si = gRack.e.sampleIndex(gRack.e.bank[pv]); bdir.clear();
    if (si >= 0) { std::string n = gRack.e.samples[si].name; size_t sl = n.rfind('/'); if (sl != std::string::npos) bdir = n.substr(0, sl); }
    pg = rack::PG_BROWSE; browseSelectCurrent(browseList());
}
static void drawBrowsePage() {
    fillRect(0, 0, 1280, 720, shade(0)); auto L = browseList(); int n = (int)L.size(); const int hs = 30, rh = 40, rows = 15;
    std::string path = bdir.empty() ? "/" : "/" + bdir; if (path.size() > 52) path = "..." + path.substr(path.size() - 49);
    txt("SAMPLES", 14, 6, 40, B_INV); txt(path, 14, 52, 24, F_MED); { char c[40]; snprintf(c, sizeof c, "%d OF %d", n ? bsel + 1 : 0, n); txt(c, 1280 - 14 - int(strlen(c) * 22 * 0.4515), 56, 22, F_MED); }
    if (bsel < btop) btop = bsel; if (bsel >= btop + rows) btop = bsel - rows + 1; btop = std::max(0, std::min(std::max(0, n - rows), btop));
    int si = gRack.e.sampleIndex(gRack.e.bank[pv]); const double adv = hs * 0.4515;
    for (int r = 0; r < rows && btop + r < n; r++) {
        const BEnt& e = L[btop + r]; int y = 92 + r * rh; bool sel = btop + r == bsel, cur = !e.dir && e.idx == si;
        if (sel) fillRect(8, y - 2, 1264, rh - 2, B_INV);
        Col fg = sel ? F_INV : (e.dir ? B_MED : (cur ? B_INV : F_HIGH));
        std::string name = e.dir ? (e.name == ".." ? "..  (BACK)" : e.name + "/") : e.name; if ((int)name.size() > 62) name = name.substr(0, 61) + "~";
        txt(name, 18, y + 3, hs, fg);
        if (e.dir && e.name != "..") { char c[24]; snprintf(c, sizeof c, "%d", e.count); txt(c, 1280 - 24 - int(strlen(c) * adv), y + 3, hs, sel ? F_INV : F_MED); }
        else if (cur) txt("*", 1280 - 40, y + 3, hs, sel ? F_INV : B_INV);
    }
    if (btop > 0) txt("^", 1250, 66, 28, B_INV); if (btop + rows < n) txt("v", 1250, 690, 28, B_INV);
    txt("UP/DOWN MOVE   A OPEN OR PICK   B BACK   LEFT UP A FOLDER   RIGHT OPEN   L1/R1 PAGE", 14, 696, 20, F_MED);
}
static void browsePress(Btn b) {
    auto L = browseList(); int n = (int)L.size();
    auto up = [&] { size_t sl = bdir.rfind('/'); std::string prev = sl == std::string::npos ? "" : bdir.substr(0, sl), cameFrom = sl == std::string::npos ? bdir : bdir.substr(sl + 1); bdir = prev;
        auto L2 = browseList(); bsel = 0; for (int i = 0; i < (int)L2.size(); i++) if (L2[i].dir && L2[i].name == cameFrom) bsel = i; btop = std::max(0, bsel - 6); };
    auto enter = [&] { if (!n) return; const BEnt& e = L[bsel];
        if (e.dir && e.name == "..") { up(); return; }
        if (e.dir) { bdir = bdir.empty() ? e.name : bdir + "/" + e.name; bsel = 0; btop = 0; return; }
        lockA(); gRack.chooseSample(pv, e.idx); unlockA(); pg = rack::PG_VOICE; toast("PICKED " + e.name.substr(0, 40)); };
    if (b == UP) bsel = std::max(0, bsel - 1); else if (b == DOWN) bsel = std::min(std::max(0, n - 1), bsel + 1);
    else if (b == L1) bsel = std::max(0, bsel - 15); else if (b == R1) bsel = std::min(std::max(0, n - 1), bsel + 15);
    else if (b == A || b == RIGHT) { if (b == A || (n && L[bsel].dir)) enter(); }
    else if (b == LEFT) { if (!bdir.empty()) up(); }
    else if (b == B) { if (!bdir.empty()) up(); else pg = rack::PG_VOICE; }
    else if (b == SELECT) pg = rack::PG_VOICE;
}
static int trimSel = 0;      // which end is being moved: 0 = start, 1 = end
static void drawTrimPage() {
    fillRect(0, 0, 1280, 720, shade(0)); rack::Rack& K = gRack; lam::Instrument& in = K.e.bank[pv]; int si = K.e.sampleIndex(in);
    txt(std::string("TRIM   CHANNEL ") + "0123456789ABCDEF"[pv], 14, 6, 44, B_INV);
    if (si < 0) { txt("NO SAMPLE CHOSEN - PICK ONE WITH FOLDER AND SAMPLE FIRST", 14, 120, 28, F_MED); return; }
    if (!K.e.sampleReady(si)) { txt("LOADING...", 14, 120, 40, F_MED); return; }
    const lam::Sample& sm = K.e.samples[si]; const int N = (int)sm.d.size(); const double srate = sm.sr > 0 ? sm.sr : 48000.0; if (N < 4) return;
    const int X0 = 40, W = 1200, CY = 300, H = 190; float st = std::max(0.f, std::min(0.999f, in.p[1])), en = std::min(1.f, st + std::max(0.002f, in.p[2]));
    fillRect(X0 + int(st * W), CY - H, std::max(2, int((en - st) * W)), 2 * H, tint(B_MED, .2f));      // the part that will play
    for (int x = 0; x < W; x++) { int a = (int)((double)x / W * N), b = std::min(N, (int)((double)(x + 1) / W * N)); float lo = 0, hi = 0; if (b <= a) b = a + 1;
        int step = std::max(1, (b - a) / 24); for (int i = a; i < b; i += step) { float v = sm.d[i]; lo = std::min(lo, v); hi = std::max(hi, v); }
        bool inside = x >= int(st * W) && x <= int(en * W); fillRect(X0 + x, CY - int(hi * H), 1, std::max(1, int((hi - lo) * H)), inside ? B_MED : shade(.27f)); }
    fillRect(X0, CY, W, 1, shade(.2f));
    fillRect(X0 + int(st * W) - 1, CY - H - 10, 3, 2 * H + 20, trimSel == 0 ? B_INV : F_HIGH); fillRect(X0 + int(en * W) - 1, CY - H - 10, 3, 2 * H + 20, trimSel == 1 ? B_INV : F_HIGH);
    char b1[96]; snprintf(b1, sizeof b1, "START %.2f S", st * N / srate); txt(b1, 40, 520, 36, trimSel == 0 ? B_INV : F_HIGH);
    snprintf(b1, sizeof b1, "END %.2f S", en * N / srate); txt(b1, 460, 520, 36, trimSel == 1 ? B_INV : F_HIGH);
    snprintf(b1, sizeof b1, "LENGTH %.2f S OF %.2f", (en - st) * N / srate, N / srate); txt(b1, 800, 520, 36, F_MED);
    std::string nm = sm.name; size_t sl = nm.rfind('/'); if (sl != std::string::npos) nm = nm.substr(sl + 1); txt(nm, 40, 580, 30, F_MED);
    txt("UP/DOWN START OR END   LEFT/RIGHT MOVE   Y FINE   R1 BIG STEP   B BACK", 14, 690, 22, F_MED);
}
static int mpar = 0;      // what UP/DOWN changes on a channel: 0 level, 1 reverb send, 2 delay send, 3 chorus send
static float* mixTarget(int i) { rack::Rack& K = gRack; if (i < 16) { if (mpar == 1) return &K.e.bank[i].revSend; if (mpar == 2) return &K.e.bank[i].dlySend; if (mpar == 3) return &K.e.bank[i].choSend; return &K.chLevel[i]; } return i == 16 ? &K.e.masterLevel : i == 17 ? &K.e.retRev : i == 18 ? &K.e.retDly : &K.e.retCho; }
static void drawMixPage() {
    fillRect(0, 0, 1280, 720, shade(0)); rack::Rack& K = gRack; txt("MIXER", 14, 4, 44, B_INV);
    txt("LEFT/RIGHT CHANNEL  UP/DOWN CHANGE  L1/R1 LEVEL-REVERB-DELAY-CHORUS  A MUTE  X SOLO  Y CHANNEL PAGE", 8, 698, 18, F_MED);
    txt("OCTAVES " + std::to_string(K.octLo) + " TO " + std::to_string(K.octHi) + "   R2+UP/DOWN LOWEST  L2+UP/DOWN HIGHEST", 8, 676, 18, (K.octLo == 0 && K.octHi == 8) ? F_MED : B_INV);
    const int top = 112, fh = 244, pitchC = 62, pitchM = 62;
    for (int i = 0; i < 20; i++) {
        bool master = i >= 16; int x = master ? 4 + 16 * pitchC + 18 + (i - 16) * pitchM : 4 + i * pitchC, pitch = master ? pitchM : pitchC; bool sel = i == mcur;
        int nv = master ? 1 : (K.vch[i] >= 0 ? 1 : 0), aud = master ? 1 : K.audible(i);
        if (sel) fillRect(x - 1, top - 52, pitch - 2, 628, shade(.13f));
        static const char* mn[4] = {"MST", "REV", "DLY", "CHO"};
        if (master) txt(mn[i - 16], x + 4, top - 44, 24, sel ? B_INV : B_MED); else txt(std::string(1, "0123456789ABCDEF"[i]), x + 18, top - 50, 40, i == rack::ETHA_CH ? B_MED : (sel ? B_INV : F_HIGH));
        int sp = mpar; mpar = 0; float lv = *mixTarget(i); mpar = sp; fillRect(x + 6, top, 24, fh, shade(.165f)); int lh = int(fh * lv); fillRect(x + 6, top + fh - lh, 24, lh, nv ? (aud ? (sel && (master || mpar == 0) ? B_INV : (master ? B_MED : Col{0xcc, 0xcc, 0xcc})) : F_LOW) : F_LOW);
        if (!master) { int ah = int(fh * K.chAct[i]); fillRect(x + 36, top, 8, fh, shade(.11f)); fillRect(x + 36, top + fh - ah, 8, ah, B_MED); }
        txt(pct(lv), x + 6, top + fh + 6, 28, sel && (master || mpar == 0) ? F_HIGH : F_MED);
        if (master) continue;
        int by = top + fh + 40;
        fillRect(x + 1, by, 29, 30, K.chMute[i] ? Col{0xff, 0x55, 0x55} : shade(.165f)); txt("M", x + 8, by + 3, 24, K.chMute[i] ? F_INV : F_MED);
        fillRect(x + 31, by, 29, 30, K.chSolo[i] ? B_INV : shade(.165f)); txt("S", x + 39, by + 3, 24, K.chSolo[i] ? F_INV : F_MED);
        std::string nm = K.vch[i] >= 0 ? K.e.bank[i].name : "-"; if (nm.size() > 6) nm.resize(6);
        txt(nm, x + 1, by + 36, 18, nv ? F_HIGH : F_LOW);
        if (K.vch[i] >= 0) { const lam::Instrument& bi = K.e.bank[i]; float sv[3] = {bi.revSend, bi.dlySend, bi.choSend}; const char* sl[3] = {"R", "D", "C"};
            for (int s = 0; s < 3; s++) { int yy = by + 62 + s * 56; bool act = sel && mpar == s + 1;      // the three sends: big, tall bars with the letter beside them
                if (act) fillRect(x - 1, yy - 4, pitch - 2, 52, tint(B_INV, .2f));
                txt(sl[s], x + 2, yy + 8, 28, act ? B_INV : F_MED); fillRect(x + 22, yy, 36, 44, shade(.165f)); int bh = int(44 * std::min(1.f, sv[s])); fillRect(x + 22, yy + 44 - bh, 36, bh, act ? B_INV : B_MED); } }
    }
}
