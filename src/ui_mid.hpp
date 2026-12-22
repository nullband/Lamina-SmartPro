// the middle of main.cpp: the iOS Lamina screen on the handheld (same toolbar, tools, floor column, canvas look, Setup and Patches panels, Stack view), driven by the gamepad.
// (included textually into main.cpp after the sound pages)

// ---------- the iOS look ----------
static Col mix(Col a, Col b, int pctB) { return Col{(Uint8)(a.r + (b.r - a.r) * pctB / 100), (Uint8)(a.g + (b.g - a.g) * pctB / 100), (Uint8)(a.b + (b.b - a.b) * pctB / 100)}; }
static const Col T_BG{14, 15, 17}, T_PANEL{22, 23, 26}, T_RAISED{30, 32, 36}, T_PLANE{17, 18, 21}, T_STROKE{44, 47, 53}, T_TEXT{233, 234, 236}, T_TEXT2{149, 154, 164}, T_TEXT3{94, 98, 107}, T_PATH{211, 214, 220}, T_NOTE{255, 106, 43}, T_FLOOR{110, 166, 255};
static const Col FCOL[6] = {{110, 166, 255}, {95, 214, 164}, {240, 199, 90}, {184, 150, 255}, {255, 134, 174}, {79, 207, 224}};
static Col fcol(int f) { return FCOL[((f % 6) + 6) % 6]; }
static void line(int x0, int y0, int x1, int y1, Col c, int w = 1) {
    SDL_SetRenderDrawColor(R, c.r, c.g, c.b, 255);
    if (w <= 1) { SDL_RenderDrawLine(R, x0, y0, x1, y1); return; }
    int dx = x1 - x0, dy = y1 - y0; double l = std::sqrt((double)(dx * dx + dy * dy)); if (l < 0.5) { fillRect(x0 - w / 2, y0 - w / 2, w, w, c); return; }
    double nx = -dy / l, ny = dx / l; for (int o = -(w - 1); o <= (w - 1); o++) { double f = o * 0.5; SDL_RenderDrawLine(R, x0 + (int)std::lround(nx * f), y0 + (int)std::lround(ny * f), x1 + (int)std::lround(nx * f), y1 + (int)std::lround(ny * f)); }
}
static void disc(int cx, int cy, int r, Col c) { SDL_SetRenderDrawColor(R, c.r, c.g, c.b, 255); for (int dy = -r; dy <= r; dy++) { int dx = (int)std::sqrt((double)(r * r - dy * dy)); SDL_RenderDrawLine(R, cx - dx, cy + dy, cx + dx, cy + dy); } }
static void ring(int cx, int cy, int r, Col c, int w = 1) { SDL_SetRenderDrawColor(R, c.r, c.g, c.b, 255); int steps = std::max(24, r * 4); for (int k = 0; k < steps; k++) { double a0 = k * 6.2831853 / steps, a1 = (k + 1) * 6.2831853 / steps; for (int o = 0; o < w; o++) { double rr = r - o * 0.5; SDL_RenderDrawLine(R, cx + (int)std::lround(rr * std::cos(a0)), cy + (int)std::lround(rr * std::sin(a0)), cx + (int)std::lround(rr * std::cos(a1)), cy + (int)std::lround(rr * std::sin(a1))); } } }
static void rfill(int x, int y, int w, int h, int r, Col c) { r = std::min(r, std::min(w, h) / 2); fillRect(x + r, y, w - 2 * r, h, c); fillRect(x, y + r, w, h - 2 * r, c); disc(x + r, y + r, r, c); disc(x + w - r - 1, y + r, r, c); disc(x + r, y + h - r - 1, r, c); disc(x + w - r - 1, y + h - r - 1, r, c); }
static void rbox(int x, int y, int w, int h, int r, Col fill, Col stroke) { rfill(x, y, w, h, r, stroke); rfill(x + 1, y + 1, w - 2, h - 2, std::max(0, r - 1), fill); }
static int tw(const std::string& t, int hs) { return (int)(t.size() * hs * 0.75 * 0.602); }
static void ctxt(const std::string& t, int cx, int y, int hs, Col c) { txt(t, cx - tw(t, hs) / 2, y, hs, c); }
static std::string up(std::string s) { for (auto& c : s) c = (char)toupper((unsigned char)c); return s; }

// ---------- state ----------
enum Tool { T_AREA, T_TILE, T_DRAW, T_PULSE, T_BANG, TL_NOTE, T_CHORD, T_GATE, T_LINK, T_SWITCH, T_ERASE, N_TOOL };
static const char* TOOLNAME[N_TOOL] = {"Area", "Tile", "Draw", "Pulse", "Bang", "Note", "Chord", "Gate", "Link", "Switch", "Erase"};
static const char* CHORDN[6] = {"Triad", "Seventh", "Sus 2", "Sus 4", "Power (root + 5th)", "Octave"};
static const char* NODEN[3] = {"Take turns", "Straight on", "Random"};
static const char* AREAN[4] = {"Active", "Wall", "Select", "Paste"};
static wv::Engine E; static std::vector<wv::EditSnap> undoStack, redoStack;
static bool paused = true; static int bpm = 100;
static int curFloor = 0, tool = T_DRAW, patternI = wv::P_HEXAGON, sizeIdx = 0, areaMode = 0, gateKind = 0, chordKind = 0, bangKind = 0, nodeKind = 0, linkTo = 1;
static bool straightMode = true, fireMode = false, show3D = false, showSettings = false, showLibrary = false, dirty = false;
static double camYaw = -0.30, camPitch = 0.68;
static double cxf = 50, cyf = 100;                     // the cursor, in plane units (the D-pad moves it a dot at a time; the stick moves it freely)
static bool penDown = false; static wv::WP penStart; static std::vector<wv::WP> penPts; static wv::WallClip wallClip; static bool haveClip = false; static bool haveSel = false; static wv::WP selA, selB;
static std::vector<std::vector<wv::WP>> tilePreview; static int tilePreviewKey = -1;
static const int SIZES[4] = {1, 2, 4, 8};
static std::string cursorTip;

static wv::WP snapCur() { return wv::snapGrid({cxf, cyf}); }
static void pushUndo() { undoStack.push_back(E.snapshot()); if (undoStack.size() > 60) undoStack.erase(undoStack.begin()); redoStack.clear(); }
template <class F> static bool edit(F&& f) { pushUndo(); bool r = f(); if (!r) { undoStack.pop_back(); return false; } E.rebuild(); dirty = true; return true; }
static void doUndo() { if (undoStack.empty()) { toast("Nothing to undo"); return; } redoStack.push_back(E.snapshot()); E.restore(undoStack.back()); undoStack.pop_back(); dirty = true; curFloor = std::min(curFloor, E.layers - 1); }
static void doRedo() { if (redoStack.empty()) { toast("Nothing to redo"); return; } undoStack.push_back(E.snapshot()); E.restore(redoStack.back()); redoStack.pop_back(); dirty = true; curFloor = std::min(curFloor, E.layers - 1); }
static void setFloor(int z) { curFloor = std::max(0, std::min(E.layers - 1, z)); }
static void giveFloorVoice(int z) {      // a new floor gets its own channel (the next free one) and a plain voice if that channel has none yet
    int pick[6] = {36, 40, 7, 32, 37, 20}; int ch = z & 15; E.settings.floors[z].channel = ch;
    if (gRack.vch[ch] < 0) { lockA(); gRack.initSound(ch, lam::E_MACRO, pick[ch % 6]); gRack.vch[ch] = ch; gRack.e.bank[ch].revSend = 0.3f; gRack.applyMix(); unlockA(); }
}

// ---------- files ----------
static std::vector<std::string> listSongs() {
    std::vector<std::string> v; DIR* d = opendir(patchesDir.c_str()); if (!d) return v;
    while (dirent* e = readdir(d)) { std::string n = e->d_name; if (n.size() > 6 && n.substr(n.size() - 6) == ".weave" && n[0] != '.') v.push_back(n.substr(0, n.size() - 6)); }
    closedir(d); std::sort(v.begin(), v.end()); return v;
}
static std::string nextSongName() { auto have = listSongs(); for (int i = 1; i < 10000; i++) { char b[32]; snprintf(b, sizeof b, "Patch %d", i); if (std::find(have.begin(), have.end(), std::string(b)) == have.end()) return b; } return "Patch"; }
static bool saveSong(std::string name) {
    mkdir(patchesDir.c_str(), 0755); if (name.empty()) name = nextSongName();
    std::ofstream out(patchesDir + "/" + name + ".weave"); if (!out) return false; out << wv::saveWeaveJSON(E); currentName = name; dirty = false; return true;
}
static bool openSong(const std::string& name) {
    if (!wv::loadWeaveFile(E, patchesDir + "/" + name + ".weave")) { toast("Couldn't load " + name); return false; }
    E.reset(); undoStack.clear(); redoStack.clear(); currentName = name; curFloor = 0; dirty = false; toast("Loaded " + name); return true;
}

// ---------- clock and sound ----------
static double gLatency = 3000; static uint64_t gLastTick = 0; static double gFrameAt = -1;
// ---------- timing: the picture follows the SOUND, not the engine ----------
// Every audio callback records (wall-clock time, audio sample position). From that, the moment any sample position is actually HEARD is known:
// callback time + (position - callback position) / rate + the device's output buffer. Each engine frame is stamped with the moment its notes are heard
// (the same instant the notes are scheduled for, plus the fixed scheduling offset), and the pulses are drawn along the frame's route by that clock.
static std::atomic<uint32_t> gTimSeq{0}; static double gTimWall = 0, gTimPos = 0; static double gOutLat = 0.05; static int gPicMs = 0;
static double wallNow() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
static void audioCbL(void* ud, Uint8* st, int len) { uint32_t q = gTimSeq.load(std::memory_order_relaxed); gTimSeq.store(q + 1, std::memory_order_release); gTimWall = wallNow(); gTimPos = gRack.nowS; gTimSeq.store(q + 2, std::memory_order_release); audioCb(ud, st, len); }
static bool timingRead(double& wall, double& pos) { for (int i = 0; i < 4; i++) { uint32_t a = gTimSeq.load(std::memory_order_acquire); if (a & 1) continue; wall = gTimWall; pos = gTimPos; if (gTimSeq.load(std::memory_order_acquire) == a) return a > 0; } return false; }
static double audibleWall(double pos) { double w0, p0; if (!gAudio || !timingRead(w0, p0)) return wallNow() + gPicMs / 1000.0; return w0 + (pos - p0) / gRack.e.sr + gOutLat + gPicMs / 1000.0; }
struct FrameRec { double tk = 0, per = 0.15; std::map<int, std::vector<wv::TrailPoint>> trails; std::vector<wv::Engine::LastHit> hits; };
static std::deque<FrameRec> gFrames; static double gLeadSum = 0, gLeadMin = 1e9, gLeadMax = -1e9; static long gLeadN = 0;
static const FrameRec* curFrame(double T, double& frac) { const FrameRec* best = nullptr; for (auto& f : gFrames) if (f.tk <= T) best = &f; if (!best) return nullptr; frac = std::max(0.0, std::min(1.0, (T - best->tk) / best->per)); return best; }
static int flashSteps(int dot, double T) {      // how many frames ago the pulse reached this note, as HEARD (255 = not lately)
    for (auto it = gFrames.rbegin(); it != gFrames.rend(); ++it) { for (auto& h : it->hits) if (h.dot == dot) { double age = T - (it->tk + h.phi * it->per); if (age >= 0) return age < it->per * 6 ? (int)(age / it->per) : 255; } }
    return 255; }
struct BangDraw { wv::WP p, tail; double z, tz; };
static void trailAt(const std::vector<wv::TrailPoint>& tr, double t, wv::WP& p, double& zf) {
    if (tr.size() < 2) { p = tr.empty() ? wv::WP{} : tr[0].p; zf = tr.empty() ? 0 : tr[0].z; return; }
    double total = 0; std::vector<double> sg(tr.size(), 0); for (size_t i = 1; i < tr.size(); i++) { sg[i] = tr[i].z != tr[i - 1].z ? 14.0 : wv::pdist(tr[i].p, tr[i - 1].p); total += sg[i]; }
    double want = std::max(0.0, std::min(1.0, t)) * total; p = tr.back().p; zf = tr.back().z;
    for (size_t i = 1; i < tr.size(); i++) { if (want <= sg[i] || i + 1 == tr.size()) { double f = sg[i] < 1e-9 ? 1 : std::min(1.0, want / sg[i]); p = {tr[i - 1].p.x + (tr[i].p.x - tr[i - 1].p.x) * f, tr[i - 1].p.y + (tr[i].p.y - tr[i - 1].p.y) * f}; zf = tr[i - 1].z + (double)(tr[i].z - tr[i - 1].z) * f; return; } want -= sg[i]; }
}
static std::vector<BangDraw> liveBangs(double T) {
    std::vector<BangDraw> out; double frac = 1; const FrameRec* fr = curFrame(T, frac); if (!fr) return out;
    for (auto& kv : fr->trails) { BangDraw b; trailAt(kv.second, frac, b.p, b.z); trailAt(kv.second, frac - 0.45, b.tail, b.tz); out.push_back(b); }
    return out;
}
static std::string syncPath() { return patchesDir + "/sync.txt"; }
static void saveSync() { FILE* f = fopen(syncPath().c_str(), "w"); if (f) { fprintf(f, "%d\n", gPicMs); fclose(f); } }
static void loadSync() { FILE* f = fopen(syncPath().c_str(), "r"); int v = 0; if (f) { if (fscanf(f, "%d", &v) == 1 && v >= -300 && v <= 500) gPicMs = v; fclose(f); } }
static void sendFrame(const std::vector<uint8_t>& out, double baseAt, double period) {
    int sub16 = 0;
    for (size_t i = 0; i + 2 < out.size(); i += 3) {
        if (out[i] == 0xF9) { sub16 = out[i + 1]; continue; }
        uint8_t m[3] = {out[i], out[i + 1], out[i + 2]}; int st = m[0] & 0xF0;
        if (st == 0xB0) {      // the engine's standard controllers -> the knobs of the rack's voice (the rack's own controller map: 64 + knob)
            switch (m[1]) { case 74: m[1] = 66; break; case 7: m[1] = 64; break; case 11: m[1] = 68; break; case 1: m[1] = 67; break; case 10: m[1] = 65; break; default: break; } }
        else if (st != 0x90 && st != 0x80) continue;           // pitch bend / aftertouch have no knob in the rack
        gRack.limit(m); if (baseAt >= 0) gRack.schedule(m, baseAt + sub16 / 127.0 * period); else gRack.send(m);
    }
}
static void runFrame() {
    E.fpb = 4.0; auto out = E.step();
    { FrameRec r; r.per = 60.0 / std::max(20, bpm) / 4.0; double tp = (gAudio && gFrameAt >= 0) ? gFrameAt + gLatency : -1; r.tk = tp >= 0 ? audibleWall(tp) : wallNow() + gPicMs / 1000.0; r.trails = E.lastTrails; r.hits = E.lastHits;
      double lead = r.tk - wallNow(); gLeadSum += lead; gLeadN++; gLeadMin = std::min(gLeadMin, lead); gLeadMax = std::max(gLeadMax, lead); gFrames.push_back(std::move(r)); while (gFrames.size() > 16) gFrames.pop_front(); }
    lockA(); gRack.e.bpm = (float)bpm; double per = 60.0 / std::max(20, bpm) / 4.0 * gRack.e.sr;
    sendFrame(out, (gAudio && gFrameAt >= 0) ? gFrameAt + gLatency : -1, per); unlockA();
}
static void allNotesOff() { lockA(); gRack.allOff(); unlockA(); }
static void play() { if (!paused) return; paused = false; gFrames.clear(); E.reset(); E.fpb = 4.0; if (gAudio) { lockA(); gRack.startClock(); unlockA(); gLastTick = gRack.tickCount.load(); } }
static void stopClock() { if (paused) return; paused = true; if (gAudio) { lockA(); gRack.stopClockAndClear(); unlockA(); } allNotesOff(); E.bangs.clear(); E.lastTrails.clear(); E.offs.clear(); gFrames.clear(); }
static std::string bpmPath() { return patchesDir + "/bpm.txt"; }
static void saveBpm() { FILE* f = fopen(bpmPath().c_str(), "w"); if (f) { fprintf(f, "%d\n", bpm); fclose(f); } }
static void loadBpm() { FILE* f = fopen(bpmPath().c_str(), "r"); int v = 0; if (f) { if (fscanf(f, "%d", &v) == 1 && v >= 40 && v <= 300) bpm = v; fclose(f); } }

// ---------- the tools ----------
static bool pointTool(int t) { return t == TL_NOTE || t == T_CHORD || t == T_PULSE || t == T_BANG || t == T_GATE || t == T_LINK || t == T_SWITCH; }
static std::vector<int> linkTargets() { std::vector<int> t; for (int f = 0; f < E.layers; f++) if (f != curFloor) t.push_back(f); return t; }
static void tilePreviewUpdate() {
    wv::WP a = wv::snapGrid(penStart), b = snapCur(); wv::WP lo{std::min(a.x, b.x), std::min(a.y, b.y)}, hi{std::max(a.x, b.x), std::max(a.y, b.y)};
    int key = (int)(lo.x + hi.x * 7 + lo.y * 131 + hi.y * 977) + patternI * 100003 + sizeIdx * 7919; if (key == tilePreviewKey) return; tilePreviewKey = key; tilePreview.clear();
    if (hi.x - lo.x >= 10 && hi.y - lo.y >= 10) tilePreview = wv::patternLines(patternI, lo.x, lo.y, hi.x, hi.y, wv::BASE_TILE * SIZES[sizeIdx]);
}
static void beginPen() { penDown = true; penStart = (tool == T_DRAW && !straightMode) ? wv::WP{cxf, cyf} : snapCur(); penPts.clear(); penPts.push_back(penStart); tilePreviewKey = -1; if (tool == T_ERASE) { wv::WP p = snapCur(); int z = curFloor; edit([&] { E.erase(z, p, 6); return true; }); } }
static void penMoved() {
    if (!penDown) return; wv::WP p{cxf, cyf};
    if (tool == T_DRAW && !straightMode) { if (penPts.empty() || wv::pdist(penPts.back(), p) >= 2.5) penPts.push_back(p); }
    else if (tool == T_ERASE) { if (penPts.empty() || wv::pdist(penPts.back(), p) >= 3) { penPts.push_back(p); int z = curFloor; edit([&] { E.erase(z, p, 6); return true; }); } }
    else if (tool == T_TILE) tilePreviewUpdate();
}
static void endPen() {
    if (!penDown) return; penDown = false; int z = curFloor; wv::WP st = penStart, en = snapCur(); bool moved = wv::pdist(st, wv::WP{cxf, cyf}) > 4;
    auto lo = [&](wv::WP a, wv::WP b) { return wv::WP{std::min(a.x, b.x), std::min(a.y, b.y)}; }; auto hi = [&](wv::WP a, wv::WP b) { return wv::WP{std::max(a.x, b.x), std::max(a.y, b.y)}; };
    wv::WP g0 = wv::snapGrid(st), a = lo(g0, en), b = hi(g0, en); bool big = b.x - a.x >= 10 && b.y - a.y >= 10;
    wv::WP p = wv::snapGrid(wv::WP{cxf, cyf}); bool ok = true; (void)moved;
    switch (tool) {
        case T_DRAW:
            if (straightMode) { auto route = wv::gridRoute(st, en); if (route.size() >= 2 && !edit([&] { return E.addStroke(z, route) > 0; })) toast("That part of the floor is a wall"); }
            else if (penPts.size() >= 2) { auto pts = wv::smoothStroke(penPts); if (!edit([&] { return E.addStroke(z, pts) > 0; })) toast("That part of the floor is a wall"); }
            break;
        case T_AREA:
            if (areaMode == 3) { if (haveClip) edit([&] { wv::pasteWalls(E, z, wallClip, en); return true; }); else toast("Select and copy an area first"); }
            else if (big) { if (areaMode == 0) edit([&] { E.setActive(z, a, b); return true; }); else if (areaMode == 1) edit([&] { E.setWalls(z, a, b, true); return true; }); else { haveSel = true; selA = a; selB = b; } }
            else if (areaMode == 2) haveSel = false; else toast("Drag out an area");
            break;
        case T_TILE: if (big) { double t = wv::BASE_TILE * SIZES[sizeIdx]; int pat = patternI; if (!edit([&] { return wv::fillPattern(E, z, pat, t, a.x, a.y, b.x, b.y) > 0; })) toast("That area is a wall"); } else toast("Drag out an area to fill it"); break;
        case TL_NOTE: ok = edit([&] { return E.toggleDot(z, p); }); if (!ok) toast("Notes sit on a grid dot that a path passes through"); break;
        case T_CHORD: ok = edit([&] { return E.setChord(z, p, chordKind + 1); }); if (!ok) toast("Chords sit on a grid dot a path passes through"); break;
        case T_PULSE: ok = edit([&] { return E.cycleSource(z, p); }); if (!ok) toast("Pulses sit on a grid dot a path passes through"); break;
        case T_BANG: if (fireMode) { if (!E.fire(z, p)) toast("Tap a bang to fire it"); else if (paused) toast("Press Start, then fire"); }
                     else { double kind = bangKind == 0 ? wv::Engine::bangAtStart : wv::Engine::bangByHand; ok = edit([&] { return E.setBang(z, p, kind); }); if (!ok) toast("Bangs sit on a grid dot a path passes through"); } break;
        case T_GATE: { const auto& k = wv::gateKinds()[gateKind]; ok = edit([&] { return E.setGate(z, p, k.mode, k.beats); }); if (!ok) toast("Gates sit on a grid dot a path passes through"); } break;
        case T_SWITCH: ok = edit([&] { return E.setMode(z, p, nodeKind); }); if (!ok) toast("Aim at a junction"); break;
        case T_LINK: { auto t = linkTargets(); if (t.empty()) { toast("Add a floor first"); break; } int tt = std::find(t.begin(), t.end(), linkTo) != t.end() ? linkTo : t[0]; ok = edit([&] { return E.toggleLink(z, p, tt); }); if (!ok) toast("Links sit on a grid dot a path passes through"); } break;
        case T_ERASE: break;
    }
    penPts.clear(); tilePreview.clear();
}
static void quickErase() { wv::WP p = snapCur(); int z = curFloor; edit([&] { E.erase(z, p, 6); return true; }); }
static void moveCursorTo(double x, double y) { cxf = std::max(0.0, std::min(wv::WW, x)); cyf = std::max(0.0, std::min(wv::WH, y)); penMoved(); }
static void dpadMove(int dx, int dy) { wv::WP s = snapCur(); bool free = (tool == T_DRAW && !straightMode && penDown); if (free) moveCursorTo(cxf + dx * 10.0, cyf + dy * 10.0); else moveCursorTo(s.x + dx * 10.0, s.y + dy * 10.0); }

// ---------- icons: drawn once into smooth (anti-aliased) textures, then tinted and scaled like the iOS symbols ----------
struct IconBuf {
    static const int N = 64, S = 4, M = N * S; std::vector<uint8_t> cov; IconBuf() : cov(M * M, 0) {}
    void capsule(double x0, double y0, double x1, double y1, double r) { x0 *= S; y0 *= S; x1 *= S; y1 *= S; r *= S;
        int xa = std::max(0, (int)std::floor(std::min(x0, x1) - r - 1)), xb = std::min(M - 1, (int)std::ceil(std::max(x0, x1) + r + 1)), ya = std::max(0, (int)std::floor(std::min(y0, y1) - r - 1)), yb = std::min(M - 1, (int)std::ceil(std::max(y0, y1) + r + 1));
        double dx = x1 - x0, dy = y1 - y0, l2 = dx * dx + dy * dy;
        for (int y = ya; y <= yb; y++) for (int x = xa; x <= xb; x++) { double px = x + 0.5, py = y + 0.5, t = l2 < 1e-9 ? 0 : std::max(0.0, std::min(1.0, ((px - x0) * dx + (py - y0) * dy) / l2)); double ex = px - (x0 + dx * t), ey = py - (y0 + dy * t); if (ex * ex + ey * ey <= r * r) cov[y * M + x] = 255; } }
    void disc(double x, double y, double r) { capsule(x, y, x, y, r); }
    void arc(double cx, double cy, double r, double a0, double a1, double w) { cx *= S; cy *= S; r *= S; w *= S * 0.5; int steps = 40; double px = cx + r * std::cos(a0), py = cy + r * std::sin(a0); (void)px; (void)py;
        for (int k = 0; k <= steps; k++) { double a = a0 + (a1 - a0) * k / steps; double x = (cx + r * std::cos(a)) / S, y = (cy + r * std::sin(a)) / S; if (k) { double aa = a0 + (a1 - a0) * (k - 1) / steps; capsule((cx + r * std::cos(aa)) / S, (cy + r * std::sin(aa)) / S, x, y, w / S); } } }
    void ring(double cx, double cy, double r, double w) { arc(cx, cy, r, 0, 6.2831853, w); }
    void fill(double x, double y, double w, double h) { for (int yy = (int)(y * S); yy < (int)((y + h) * S); yy++) for (int xx = (int)(x * S); xx < (int)((x + w) * S); xx++) if (xx >= 0 && yy >= 0 && xx < M && yy < M) cov[yy * M + xx] = 255; }
    void clear(double x, double y, double w, double h) { for (int yy = (int)(y * S); yy < (int)((y + h) * S); yy++) for (int xx = (int)(x * S); xx < (int)((x + w) * S); xx++) if (xx >= 0 && yy >= 0 && xx < M && yy < M) cov[yy * M + xx] = 0; }
    void frame(double x, double y, double w, double h, double t) { capsule(x, y, x + w, y, t / 2); capsule(x + w, y, x + w, y + h, t / 2); capsule(x + w, y + h, x, y + h, t / 2); capsule(x, y + h, x, y, t / 2); }
};
static SDL_Texture* iconTex[32];
enum { IC_UNDO = 20, IC_PATCHES, IC_SETUP, IC_STACK };
static void bakeIcons() {
    for (int id = 0; id < 32; id++) { iconTex[id] = nullptr; IconBuf b; bool any = true; const double T = 3.4;
        switch (id) {
            case T_DRAW: b.capsule(19, 45, 41, 23, 3.6); b.capsule(13, 51, 19, 45, 1.6); b.capsule(41, 23, 47, 17, 4.4); b.clear(41.5, 17, 1.2, 0); break;
            case T_TILE: for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) b.fill(9 + i * 18, 9 + j * 18, 11, 11); break;
            case T_AREA: { double lo = 12, hi = 52; for (double t = lo; t < hi; t += 11) { double e = std::min(t + 6, hi); b.capsule(t, lo, e, lo, 1.7); b.capsule(t, hi, e, hi, 1.7); b.capsule(lo, t, lo, e, 1.7); b.capsule(hi, t, hi, e, 1.7); } } break;
            case TL_NOTE: b.disc(32, 32, 13); break;
            case T_CHORD: b.frame(9, 13, 46, 38, 3); for (int k = 1; k <= 3; k++) b.capsule(9 + k * 11.5, 13, 9 + k * 11.5, 51, 1.5); for (int k = 1; k <= 3; k++) b.fill(9 + k * 11.5 - 3.5, 13, 7, 23); break;
            case T_PULSE: b.disc(20, 32, 4.5); b.arc(20, 32, 11, -0.95, 0.95, 3.2); b.arc(20, 32, 19, -0.85, 0.85, 3.2); b.arc(20, 32, 27, -0.75, 0.75, 3.2); break;
            case T_BANG: b.capsule(38, 8, 22, 33, 3.2); b.capsule(22, 33, 40, 31, 3.2); b.capsule(40, 31, 26, 56, 3.2); break;
            case T_SWITCH: b.capsule(32, 54, 32, 34, T / 2); b.capsule(32, 34, 17, 13, T / 2); b.capsule(32, 34, 47, 13, T / 2); b.disc(17, 13, 4.2); b.disc(47, 13, 4.2); b.disc(32, 54, 4.2); break;
            case T_LINK: b.capsule(22, 50, 22, 14, T / 2); b.capsule(22, 14, 13, 24, T / 2); b.capsule(22, 14, 31, 24, T / 2); b.capsule(42, 14, 42, 50, T / 2); b.capsule(42, 50, 33, 40, T / 2); b.capsule(42, 50, 51, 40, T / 2); break;
            case T_GATE: b.frame(17, 8, 30, 48, 3.4); b.disc(39, 33, 2.8); b.capsule(13, 56, 51, 56, 1.7); break;
            case T_ERASE: b.capsule(12, 38, 34, 12, 1.8); b.capsule(34, 12, 54, 30, 1.8); b.capsule(54, 30, 32, 56, 1.8); b.capsule(32, 56, 12, 38, 1.8); b.capsule(23, 48, 44, 22, 1.8); b.capsule(44, 56, 56, 56, 1.8); break;
            case IC_UNDO: b.capsule(17, 26, 42, 26, T / 2); b.capsule(17, 26, 26, 17, T / 2); b.capsule(17, 26, 26, 35, T / 2); b.arc(42, 38, 12, -1.5708, 1.5708, T); b.capsule(42, 50, 24, 50, T / 2); break;
            case IC_PATCHES: b.capsule(32, 9, 32, 38, T / 2); b.capsule(32, 38, 22, 28, T / 2); b.capsule(32, 38, 42, 28, T / 2); b.capsule(12, 36, 12, 53, T / 2); b.capsule(12, 53, 52, 53, T / 2); b.capsule(52, 53, 52, 36, T / 2); break;
            case IC_SETUP: for (int k = 0; k < 3; k++) { double y = 15 + k * 17, x = k == 0 ? 22 : (k == 1 ? 42 : 28); b.capsule(8, y, 56, y, 1.8); b.disc(x, y, 6); b.clear(x - 2.4, y - 2.4, 0, 0); } break;
            case IC_STACK: for (int k = 0; k < 3; k++) { double y = 18 + k * 14; b.capsule(32, y - 9, 56, y, 1.8); b.capsule(56, y, 32, y + 9, 1.8); b.capsule(32, y + 9, 8, y, 1.8); b.capsule(8, y, 32, y - 9, 1.8); } break;
            default: any = false; }
        if (!any) continue;
        std::vector<uint32_t> px(IconBuf::N * IconBuf::N); for (int y = 0; y < IconBuf::N; y++) for (int x = 0; x < IconBuf::N; x++) { int s = 0; for (int dy = 0; dy < IconBuf::S; dy++) for (int dx = 0; dx < IconBuf::S; dx++) s += b.cov[(y * IconBuf::S + dy) * IconBuf::M + x * IconBuf::S + dx]; px[y * IconBuf::N + x] = 0x00FFFFFFu | ((uint32_t)(s / (IconBuf::S * IconBuf::S)) << 24); }
        iconTex[id] = SDL_CreateTexture(R, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, IconBuf::N, IconBuf::N); SDL_UpdateTexture(iconTex[id], nullptr, px.data(), IconBuf::N * 4); SDL_SetTextureBlendMode(iconTex[id], SDL_BLENDMODE_BLEND); SDL_SetTextureScaleMode(iconTex[id], SDL_ScaleModeLinear); }
}
static void icon(int id, int cx, int cy, Col c, int size = 34) { if (id < 0 || id >= 32 || !iconTex[id]) return; SDL_SetTextureColorMod(iconTex[id], c.r, c.g, c.b); SDL_Rect d{cx - size / 2, cy - size / 2, size, size}; SDL_RenderCopy(R, iconTex[id], nullptr, &d); }
static void fitTxt(const std::string& t, int x, int y, int hs, Col c, int maxw) { std::string s = t; while (hs > 13 && tw(s, hs) > maxw) hs--; while (s.size() > 2 && tw(s, hs) > maxw) s.resize(s.size() - 1); txt(s, x, y, hs, c); }

// ---------- the dialogs and panels ----------
struct Widget { enum K { SECTION, LABEL, OPTIONS, DROPDOWN, ACTION, STEPPER } k = LABEL; std::string title, label; std::vector<std::string> items; int sel = 0, cols = 1; std::function<void(int)> set; std::function<void()> act; };
static std::vector<Widget> widgets; static int wfocus = 0, wscroll = 0;
static bool ddOpen = false; static std::vector<std::string> ddItems; static int ddSel = 0, ddTop = 0; static std::function<void(int)> ddPick;
static void openDropdown(const std::vector<std::string>& items, int sel, std::function<void(int)> pick) { ddOpen = true; ddItems = items; ddSel = std::max(0, sel); ddTop = 0; ddPick = pick; }
static const char* TRAVEL[8] = {"1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32", "1/32T", "1/64"};
static const char* MODN[8] = {"No controller", "Filter (cutoff)", "Volume", "Reverb send", "Resonance", "Pan", "(unused)", "Delay send"};
static const char* RELN[6] = {"Same as floor 1", "Relative", "Dominant", "Subdominant", "Dominant's relative", "Subdominant's relative"};
static Widget wSection(const std::string& t) { Widget w; w.k = Widget::SECTION; w.title = t; return w; }
static Widget wLabel(const std::string& t) { Widget w; w.k = Widget::LABEL; w.title = t; return w; }
static Widget wOptions(const std::string& t, std::vector<std::string> items, int sel, int cols, std::function<void(int)> set) { Widget w; w.k = Widget::OPTIONS; w.title = t; w.items = std::move(items); w.sel = sel; w.cols = cols; w.set = set; return w; }
static Widget wDrop(const std::string& t, const std::string& label, std::vector<std::string> items, int sel, std::function<void(int)> set) { Widget w; w.k = Widget::DROPDOWN; w.title = t; w.label = label; w.items = std::move(items); w.sel = sel; w.set = set; return w; }
static Widget wAction(const std::string& t, std::function<void()> act) { Widget w; w.k = Widget::ACTION; w.title = t; w.act = act; return w; }
static int idxOf(const std::vector<int>& v, int x, int def) { for (size_t i = 0; i < v.size(); i++) if (v[i] == x) return (int)i; return def; }
static void buildSettings() {
    widgets.clear(); int z = curFloor; wv::FloorSettings& f = E.settings.floors[std::min(z, (int)E.settings.floors.size() - 1)]; auto& S = E.settings;
    widgets.push_back(wSection("Floor " + std::to_string(z + 1)));
    widgets.push_back(wSection("Timing"));
    { std::vector<std::string> st(TRAVEL, TRAVEL + 8); widgets.push_back(wOptions("Pulse speed", st, f.travel, 4, [&f](int v) { f.travel = v; dirty = true; })); }
    widgets.push_back(wOptions("Note length", {"1/16", "1/8", "1/4", "1/2"}, idxOf({1, 2, 4, 8}, f.gate, 0), 4, [&f](int v) { static const int g[4] = {1, 2, 4, 8}; f.gate = g[v]; dirty = true; }));
    widgets.push_back(wSection("Loop exit"));
    widgets.push_back(wOptions("Break a loop after (bars)", {"Never", "1", "2", "4", "8", "16"}, idxOf({0, 1, 2, 4, 8, 16}, f.loopExit, 4), 6, [&f](int v) { static const int g[6] = {0, 1, 2, 4, 8, 16}; f.loopExit = g[v]; dirty = true; }));
    widgets.push_back(wSection("Distance from home"));
    widgets.push_back(wOptions("Note velocity", {"Off", "On"}, f.modVel ? 1 : 0, 2, [&f](int v) { f.modVel = v == 1; dirty = true; }));
    if (f.modVel) { widgets.push_back(wOptions("Further away, notes", {"Fall", "Rise"}, f.modAway, 2, [&f](int v) { f.modAway = v; dirty = true; })); widgets.push_back(wOptions("Depth", {"25%", "50%", "75%", "100%"}, f.modDepth, 4, [&f](int v) { f.modDepth = v; dirty = true; })); }
    widgets.push_back(wSection("Pitch"));
    if (z == 0) { std::vector<std::string> nn; for (int i = 0; i < 12; i++) nn.push_back(wv::noteName(i)); widgets.push_back(wOptions("Key", nn, S.root, 6, [&S](int v) { S.root = v; dirty = true; }));
        std::vector<std::string> sn; for (auto& s : wv::scales()) sn.push_back(s.name); widgets.push_back(wDrop("Scale", wv::scales()[S.scale].name, sn, S.scale, [&S](int v) { S.scale = v; dirty = true; })); }
    else { std::vector<std::string> ri; for (int i = 0; i < 6; i++) { auto k = wv::companionKey(S.root, S.scale, i); ri.push_back(std::string(RELN[i]) + " - " + wv::noteName(k.root) + " " + wv::scales()[k.scale].name); }
        auto fk = wv::companionKey(S.root, S.scale, f.related); widgets.push_back(wDrop(std::string("Key (floor 1: ") + wv::noteName(S.root) + " " + wv::scales()[S.scale].name + ")", std::string(wv::noteName(fk.root)) + " " + wv::scales()[fk.scale].name, ri, f.related, [&f](int v) { f.related = v; dirty = true; })); }
    widgets.push_back(wOptions("Pitch follows", {"Height", "Across", "Both"}, f.map, 3, [&f](int v) { f.map = v; dirty = true; }));
    widgets.push_back(wOptions("Lowest octave", {"1", "2", "3", "4", "5", "6"}, f.octave - 1, 6, [&f](int v) { f.octave = std::max(1, std::min(6, v + 1)); dirty = true; }));
    widgets.push_back(wSection("Sound"));
    { std::vector<std::string> ch; for (int i = 1; i <= 16; i++) ch.push_back(std::to_string(i)); widgets.push_back(wOptions("Channel (each floor plays on one)", ch, f.channel, 8, [&f](int v) { f.channel = v; dirty = true; })); }
    { int c = f.channel; std::string nm = gRack.vch[c] >= 0 ? std::string(gRack.e.bank[c].name) : "none"; Widget w = wAction("Choose synth for channel " + std::to_string(c + 1), [c] { showSettings = false; pg = rack::PG_VOICE; pv = c; prow = 0; pcol = 0; phead = 0; cwin = 0; }); w.label = nm; widgets.push_back(w); }
    widgets.push_back(wOptions("Max notes at once", {"Mono", "2", "4", "8", "No limit"}, idxOf({1, 2, 4, 8, 0}, f.voices, 4), 5, [&f](int v) { static const int g[5] = {1, 2, 4, 8, 0}; f.voices = g[v]; dirty = true; }));
    widgets.push_back(wSection("All floors"));
    { Widget w; w.k = Widget::STEPPER; w.title = "Tempo"; w.label = std::to_string(bpm) + " BPM"; w.set = [](int d) { bpm = std::max(40, std::min(300, bpm + d)); saveBpm(); }; widgets.push_back(w); }
    { Widget w; w.k = Widget::STEPPER; w.title = "Picture timing (+ later, - earlier)"; w.label = (gPicMs >= 0 ? "+" : "") + std::to_string(gPicMs) + " ms"; w.set = [](int d) { gPicMs = std::max(-300, std::min(500, gPicMs + d)); saveSync(); }; widgets.push_back(w); }
    widgets.push_back(wAction("Add a floor below this one", [z] { if (E.layers < wv::Engine::maxLayers) { pushUndo(); E.insertFloor(z + 1); E.rebuild(); setFloor(z + 1); giveFloorVoice(curFloor); dirty = true; } else toast("Six floors is the most"); }));
    widgets.push_back(wAction("Add a floor above this one", [z] { if (E.layers < wv::Engine::maxLayers) { pushUndo(); E.insertFloor(z); E.rebuild(); setFloor(z); giveFloorVoice(curFloor); dirty = true; } else toast("Six floors is the most"); }));
    widgets.push_back(wAction("Duplicate floor " + std::to_string(z + 1), [z] { if (E.layers < wv::Engine::maxLayers) { pushUndo(); E.duplicateFloor(z); E.rebuild(); setFloor(z + 1); giveFloorVoice(curFloor); dirty = true; } else toast("Six floors is the most"); }));
    widgets.push_back(wSection("Broadcast"));
    { int st = gAir.state.load(); widgets.push_back(wAction((st == air::ON_AIR || st == air::CONNECTING) ? "ON AIR: stop broadcasting..." : "Go live on NULLBAND...", [] { airMenu(); })); }
    widgets.push_back(wSection("Clear"));
    widgets.push_back(wAction("Clear floor " + std::to_string(z + 1), [z] { pushUndo(); E.clearFloor(z); E.clearWalls(z); E.rebuild(); dirty = true; toast("Floor cleared"); }));
    if (E.layers > 1) widgets.push_back(wAction("Remove floor " + std::to_string(z + 1), [z] { pushUndo(); E.removeFloor(z); E.rebuild(); setFloor(curFloor); dirty = true; toast("Floor removed"); }));
    widgets.push_back(wAction("Clear everything", [] { pushUndo(); E.clearAll(); E.rebuild(); dirty = true; toast("Cleared"); }));
}
static void buildLibrary() {
    widgets.clear(); widgets.push_back(wSection("Patches"));
    widgets.push_back(wAction("Save as \"" + nextSongName() + "\"", [] { std::string n = nextSongName(); if (saveSong(n)) toast("Saved " + n); else toast("Couldn't save"); }));
    widgets.push_back(wAction("Save over \"" + (currentName.empty() ? std::string("(unsaved)") : currentName) + "\"", [] { if (currentName.empty()) { toast("Nothing to save over yet"); return; } if (saveSong(currentName)) toast("Saved " + currentName); }));
    widgets.push_back(wAction("New", [] { stopClock(); E.makeNew(); E.rebuild(); undoStack.clear(); currentName.clear(); curFloor = 0; dirty = false; showLibrary = false; toast("New patch"); }));
    auto l = listSongs(); if (l.empty()) widgets.push_back(wLabel("Nothing saved yet.")); else for (auto& n : l) widgets.push_back(wAction(n, [n] { stopClock(); if (openSong(n)) showLibrary = false; }));
    widgets.push_back(wLabel("A loads the highlighted patch."));
}
static const int PANX = 874, PANY = 108, PANW = 400, PANH = 606;
static int widgetHeight(const Widget& w) {
    switch (w.k) { case Widget::SECTION: return 38; case Widget::LABEL: return 30; case Widget::OPTIONS: return 28 + ((int)w.items.size() + w.cols - 1) / w.cols * 44 + 8; case Widget::DROPDOWN: return 28 + 44 + 8; case Widget::ACTION: return w.label.empty() ? 50 : 70; case Widget::STEPPER: return 28 + 52 + 8; } return 28;
}
static bool focusable(const Widget& w) { return w.k == Widget::OPTIONS || w.k == Widget::DROPDOWN || w.k == Widget::ACTION || w.k == Widget::STEPPER; }
static void drawPanel() {
    if (showSettings) buildSettings(); else buildLibrary();
    wfocus = std::max(0, std::min((int)widgets.size() - 1, wfocus)); if (!focusable(widgets[wfocus])) { for (int i = 0; i < (int)widgets.size(); i++) if (focusable(widgets[i])) { wfocus = i; break; } }
    fillRect(PANX, PANY, PANW, PANH, T_PANEL); fillRect(PANX, PANY, 2, PANH, T_STROKE);
    int total = 0, fy = 0, fh = 0; for (int i = 0; i < (int)widgets.size(); i++) { if (i == wfocus) { fy = total; fh = widgetHeight(widgets[i]); } total += widgetHeight(widgets[i]); }
    // keep the focused item in view (with its section title when it is the first one under it)
    int want = fy; for (int i = wfocus - 1; i >= 0 && widgets[i].k == Widget::SECTION; i--) { want -= widgetHeight(widgets[i]); fh += widgetHeight(widgets[i]); }
    if (want - wscroll < 0) wscroll = want; if (want + fh - wscroll > PANH - 16) wscroll = want + fh - (PANH - 16); wscroll = std::max(0, std::min(std::max(0, total - (PANH - 16)), wscroll));
    int y = PANY + 8 - wscroll; const int x = PANX + 18, w = PANW - 36;
    SDL_Rect clip{PANX + 2, PANY, PANW - 2, PANH}; SDL_RenderSetClipRect(R, &clip);
    for (int i = 0; i < (int)widgets.size(); i++) { const Widget& g = widgets[i]; int h = widgetHeight(g); bool foc = i == wfocus;
        if (y + h > PANY && y < PANY + PANH) {
            if (g.k == Widget::SECTION) { if (g.title.rfind("Floor ", 0) == 0) { disc(x + 6, y + 19, 6, fcol(curFloor)); txt(g.title, x + 24, y + 6, 26, T_TEXT); txt("this floor only", x + w - tw("this floor only", 16), y + 12, 16, T_TEXT2); } else { txt(up(g.title), x, y + 14, 16, T_TEXT2); fillRect(x + tw(up(g.title), 16) + 10, y + 22, w - tw(up(g.title), 16) - 10, 1, T_STROKE); } }
            else if (g.k == Widget::LABEL) txt(g.title, x, y + 6, 18, T_TEXT2);
            else if (g.k == Widget::ACTION && !g.label.empty()) { rbox(x, y + 2, w, 64, 8, foc ? mix(T_RAISED, T_NOTE, 22) : T_RAISED, foc ? T_NOTE : T_STROKE); fitTxt(g.title, x + 14, y + 10, 17, T_TEXT2, w - 60); fitTxt(g.label, x + 14, y + 34, 24, foc ? T_NOTE : T_TEXT, w - 60); txt(">", x + w - 28, y + 24, 28, foc ? T_NOTE : T_TEXT2); }
            else if (g.k == Widget::ACTION) { rbox(x, y + 2, w, 44, 8, foc ? mix(T_RAISED, T_NOTE, 22) : T_RAISED, foc ? T_NOTE : T_STROKE); if (g.label.empty()) fitTxt(g.title, x + 14, y + 12, 20, foc ? T_NOTE : T_TEXT, w - 28); else { fitTxt(g.title, x + 14, y + 12, 20, foc ? T_NOTE : T_TEXT, w - 28); } }
            else if (g.k == Widget::DROPDOWN) { txt(g.title, x, y + 2, 18, T_TEXT2); rbox(x, y + 28, w, 44, 8, foc ? mix(T_PANEL, T_NOTE, 16) : T_RAISED, foc ? T_NOTE : T_STROKE); fitTxt(g.label, x + 14, y + 40, 20, foc ? T_NOTE : T_TEXT, w - 60); txt("v", x + w - 30, y + 40, 20, T_TEXT2); }
            else if (g.k == Widget::STEPPER) { txt(g.title, x, y + 2, 18, T_TEXT2); rbox(x, y + 28, w, 52, 8, foc ? mix(T_PANEL, T_NOTE, 16) : T_RAISED, foc ? T_NOTE : T_STROKE); ctxt(g.label, x + w / 2, y + 40, 28, foc ? T_NOTE : T_TEXT); txt("<", x + 16, y + 40, 28, foc ? T_NOTE : T_TEXT2); txt(">", x + w - 16 - tw(">", 28), y + 40, 28, foc ? T_NOTE : T_TEXT2); }
            else { txt(g.title, x, y + 2, 18, T_TEXT2); int n = (int)g.items.size(), cw = (w - 6 * (g.cols - 1)) / g.cols;
                for (int k = 0; k < n; k++) { int cx0 = x + (k % g.cols) * (cw + 6), cy0 = y + 28 + (k / g.cols) * 44; bool on = k == g.sel; Col c = on ? T_NOTE : T_TEXT;
                    rbox(cx0, cy0, cw, 38, 8, on ? mix(T_RAISED, T_NOTE, 26) : T_RAISED, (foc && on) ? T_NOTE : (on ? mix(T_RAISED, T_NOTE, 60) : T_STROKE)); int hs = tw(g.items[k], 20) > cw - 8 ? 16 : 20; ctxt(g.items[k], cx0 + cw / 2, cy0 + (38 - hs) / 2, hs, c); } }
            if (foc && g.k != Widget::ACTION) fillRect(PANX + 6, y + 6, 4, std::max(20, h - 14), T_NOTE);
        }
        y += h; }
    SDL_RenderSetClipRect(R, nullptr);
    // a scroll hint: there is more above or below
    int total2 = total; if (wscroll > 0) txt("^", PANX + PANW - 30, PANY + 4, 20, T_TEXT2); if (wscroll < total2 - (PANH - 16)) txt("v", PANX + PANW - 30, PANY + PANH - 26, 20, T_TEXT2);
}
static void panelPress(Btn b) {
    if (showSettings) buildSettings(); else buildLibrary();
    int n = (int)widgets.size(); if (!n) return; Widget& g = widgets[std::max(0, std::min(n - 1, wfocus))];
    if (b == UP || b == DOWN) { int d = b == DOWN ? 1 : -1; for (int i = wfocus + d; i >= 0 && i < n; i += d) if (focusable(widgets[i])) { wfocus = i; break; } return; }      // stops at the first and last item (no wrapping round)
    if (g.k == Widget::OPTIONS && (b == LEFT || b == RIGHT)) { int ns = g.items.size(); int v = std::max(0, std::min(ns - 1, g.sel + (b == RIGHT ? 1 : -1))); if (v != g.sel && g.set) g.set(v); return; }
    if (g.k == Widget::STEPPER) { int d = (b == RIGHT ? 1 : b == LEFT ? -1 : b == R1 ? 10 : b == L1 ? -10 : 0); if (d && g.set) g.set(d); return; }
    if (g.k == Widget::DROPDOWN && (b == A || b == RIGHT || b == LEFT)) { auto set = g.set; openDropdown(g.items, g.sel, [set](int v) { if (set) set(v); }); return; }
    if (g.k == Widget::ACTION && b == A) { auto f = g.act; if (f) f(); return; }
}
static void drawDropdown() {
    int n = (int)ddItems.size(), rows = std::min(n, 11), w = 520, h = rows * 44 + 16, x = 640 - w / 2, y = 400 - h / 2;
    fillRect(0, 0, 1280, 720, Col{0, 0, 0}, 150); rbox(x, y, w, h, 10, T_RAISED, T_STROKE);
    if (ddSel < ddTop) ddTop = ddSel; if (ddSel >= ddTop + rows) ddTop = ddSel - rows + 1;
    for (int r = 0; r < rows; r++) { int i = ddTop + r; bool sel = i == ddSel; int yy = y + 8 + r * 44; if (sel) rfill(x + 8, yy, w - 16, 40, 6, mix(T_RAISED, T_NOTE, 24)); fitTxt(ddItems[i], x + 28, yy + 10, 22, sel ? T_NOTE : T_TEXT, w - 60); if (sel) txt(">", x + 12, yy + 10, 22, T_NOTE); }
    if (ddTop > 0) txt("^", x + w - 30, y + 8, 20, T_TEXT2); if (ddTop + rows < n) txt("v", x + w - 30, y + h - 28, 20, T_TEXT2);
    ctxt("Up/Down choose    A pick    B back", 640, y + h + 10, 18, T_TEXT2);
}

// ---------- the canvas ----------
static double PSC = 3.0; static int OX = 186, OY = 114;      // the plane's scale and where it sits on the screen
static int PX(double u) { return OX + (int)std::lround(u * PSC); }
static int PY(double u) { return OY + (int)std::lround(u * PSC); }
static std::string noteTag(int i) { auto ns = E.notesForDot(i); int n = ns.empty() ? E.noteForDot(i) : ns[0]; char b[16]; snprintf(b, sizeof b, "%s%d", wv::noteName(n), n / 12 - 1); return b; }
static std::string beatLabel(double b) { return b >= 4 ? std::to_string((int)(b / 4)) + "/1" : b >= 2 ? "1/2" : b >= 1 ? "1/4" : b >= 0.5 ? "1/8" : "1/16"; }
static void drawCanvas() {
    const int z = curFloor; Col fc = fcol(z); const double Tnow = wallNow();
    rfill(OX, OY, (int)(wv::WW * PSC), (int)(wv::WH * PSC), 4, T_PLANE); { Col o = mix(T_PLANE, fc, 50); int w = (int)(wv::WW * PSC), h = (int)(wv::WH * PSC); fillRect(OX, OY, w, 1, o); fillRect(OX, OY + h - 1, w, 1, o); fillRect(OX, OY, 1, h, o); fillRect(OX + w - 1, OY, 1, h, o); }
    // walls
    if (z < (int)E.walls.size() && !E.walls[z].empty()) { Col wc = mix(T_PLANE, fc, 17), we = fc; const auto& set = E.walls[z];
        auto isW = [&](int cx, int cy) { return cx >= 0 && cy >= 0 && cx < wv::COLS && cy < wv::ROWS && set.count(cy * wv::COLS + cx); };
        for (int k : set) { int cx = k % wv::COLS, cy = k / wv::COLS; fillRect(PX(cx * 10.0), PY(cy * 10.0), PX((cx + 1) * 10.0) - PX(cx * 10.0), PY((cy + 1) * 10.0) - PY(cy * 10.0), wc); }
        for (int k : set) { int cx = k % wv::COLS, cy = k / wv::COLS; int x0 = PX(cx * 10.0), y0 = PY(cy * 10.0), x1 = PX((cx + 1) * 10.0), y1 = PY((cy + 1) * 10.0);
            if (!isW(cx, cy - 1)) line(x0, y0, x1, y0, we, 2); if (!isW(cx, cy + 1)) line(x0, y1, x1, y1, we, 2); if (!isW(cx - 1, cy)) line(x0, y0, x0, y1, we, 2); if (!isW(cx + 1, cy)) line(x1, y0, x1, y1, we, 2); } }
    // the grid dots everything snaps to
    for (int gy = 1; gy < wv::ROWS; gy++) for (int gx = 1; gx < wv::COLS; gx++) fillRect(PX(gx * 10.0) - 1, PY(gy * 10.0) - 1, 3, 3, mix(T_PLANE, Col{255, 255, 255}, 70));
    // paths: one crisp line
    if (z < (int)E.graphs.size()) { const wv::WGraph& g = E.graphs[z]; Col pc = mix(T_PLANE, T_PATH, 92);
        for (auto& e : g.edges) for (size_t i = 0; i + 1 < e.pts.size(); i++) line(PX(e.pts[i].x), PY(e.pts[i].y), PX(e.pts[i + 1].x), PY(e.pts[i + 1].y), pc, 2);
        for (auto& n : g.nodes) if (n.inc.size() >= 3) disc(PX(n.p.x), PY(n.p.y), 2, T_PATH);
        for (auto& n : g.nodes) { auto it = E.modes.find(E.posKey(z, n.p)); if (it != E.modes.end()) { int x = PX(n.p.x), y = PY(n.p.y); disc(x, y, 9, T_PLANE); ring(x, y, 9, T_TEXT); txt(it->second == 1 ? ">" : "?", x - 5, y - 8, 16, T_TEXT); } } }
    // shafts (links)
    for (auto& l : E.links) if (l.a == z || l.b == z) { int o = l.a == z ? l.b : l.a; Col c = fcol(o); int x = PX(l.p.x), y = PY(l.p.y), rr = 10; disc(x, y, rr, T_BG); ring(x, y, rr, c, 2); ring(x, y, rr + 3, mix(T_PLANE, c, 35)); ctxt(std::to_string(o + 1), x, y - 7, 14, c);
        bool upw = o < z; int ay = y + (upw ? -1 : 1) * (rr + 9); line(x - 6, ay + (upw ? 3 : -3), x, ay + (upw ? -3 : 3), c, 2); line(x, ay + (upw ? -3 : 3), x + 6, ay + (upw ? 3 : -3), c, 2); }
    // gates
    for (size_t i = 0; i < E.gates.size(); i++) { auto& g = E.gates[i]; if (g.layer != z) continue; wv::WP at = g.p; if (z < (int)E.graphs.size()) { auto h = E.graphs[z].nearest(g.p, wv::Engine::hitRadius); if (h.ok) at = E.graphs[z].edges[h.edge].point(h.s); }
        int x = PX(at.x), y = PY(at.y), h = 9; std::string text; switch (g.mode) { case 3: text = "D"; break; case 4: text = std::to_string((int)std::lround(g.beats * 100)) + "%"; break; case 5: text = "/" + std::to_string((int)g.beats); break; case 6: text = "Q"; break;
            case 7: text = std::fabs(g.beats) >= 100 ? (g.beats > 0 ? "8^" : "8v") : (g.beats > 0 ? "+" + std::to_string((int)g.beats) : "-" + std::to_string((int)-g.beats)); break; case 8: text = g.beats > 0 ? "f" : "p"; break; case 10: text = "<" + std::to_string((int)g.beats); break; case 11: text = "<>"; break; default: break; }
        Col tint = (g.mode == 2 || g.mode == 3 || g.mode == 6) ? T_FLOOR : ((g.mode == 7 || g.mode == 8) ? T_NOTE : T_TEXT); int wd = text.size() >= 3 ? 16 : 9;
        if (g.mode == 9) { disc(x, y, 10, T_BG); ring(x, y, 10, T_TEXT, 2); ring(x, y, 6, mix(T_BG, T_TEXT, 55)); ctxt(std::to_string((int)g.beats), x, y - 7, 14, T_TEXT); continue; }
        rbox(x - wd, y - h, wd * 2, h * 2, 3, T_BG, tint);
        if (g.mode == 0) fillRect(x - 4, y - 4, 8, 8, T_TEXT); else if (g.mode == 1) { line(x + 2, y - 5, x - 3, y, T_TEXT, 2); line(x - 3, y, x + 2, y + 5, T_TEXT, 2); }
        else if (g.mode == 2) { bool closed = E.gateClosed((int)i, E.tick) && !paused; if (closed) fillRect(x - 4, y - 4, 8, 8, T_FLOOR); } else if (!text.empty()) ctxt(text, x, y - 6, 13, tint);
        if (g.mode == 2 || g.mode == 3 || g.mode == 6) ctxt(beatLabel(g.beats), x, y + h + 2, 12, T_FLOOR); }
    // pulses and bangs (sources)
    for (auto& s : E.sources) if (s.layer == z) { int x = PX(s.p.x), y = PY(s.p.y), r = 10; disc(x, y, r, T_BG);
        if (s.beats > 0) { ring(x, y, r, T_TEXT, 2); ctxt(beatLabel(s.beats), x, y - 6, 12, T_TEXT); }
        else { disc(x, y, r, T_TEXT); if (s.beats == wv::Engine::bangAtStart) { line(x - 3, y - 5, x + 5, y, T_BG, 2); line(x + 5, y, x - 3, y + 5, T_BG, 2); line(x - 3, y - 5, x - 3, y + 5, T_BG, 2); } else disc(x, y, 3, T_BG); } }
    // notes
    for (size_t i = 0; i < E.dots.size(); i++) { auto& d = E.dots[i]; if (d.layer != z) continue; int x = PX(d.p.x), y = PY(d.p.y), rr = 5; int fl = flashSteps((int)i, Tnow); bool live = i < E.dotActive.size() ? (bool)E.dotActive[i] : true;
        if (fl < 5) ring(x, y, (int)(rr * (1.6 + 0.35 * fl)), mix(T_PLANE, T_NOTE, 100 - fl * 18), 2);
        disc(x, y, rr + 1, T_BG); disc(x, y, rr, live ? (fl < 2 ? Col{255, 255, 255} : T_NOTE) : mix(T_PLANE, T_NOTE, 28)); if (d.chord > 0) ring(x, y, rr + 4, live ? mix(T_PLANE, T_NOTE, 90) : mix(T_PLANE, T_NOTE, 30), 2);
        ctxt(noteTag((int)i), x, y + rr + (d.chord > 0 ? 6 : 3), 14, T_TEXT2); }
    // the pulses travelling (by the audio clock)
    for (auto& b : liveBangs(Tnow)) { if (std::lround(b.z) != z) continue; int x = PX(b.p.x), y = PY(b.p.y); disc(x, y, 8, mix(T_PLANE, fc, 28)); disc(x, y, 4, fc); disc(x, y, 2, Col{255, 255, 255}); }
    // what you are making right now
    if (penDown) {
        if (tool == T_DRAW) { std::vector<wv::WP> r; if (straightMode) r = wv::gridRoute(penStart, snapCur()); else r = penPts; for (size_t i = 0; i + 1 < r.size(); i++) line(PX(r[i].x), PY(r[i].y), PX(r[i + 1].x), PY(r[i + 1].y), T_NOTE, 2); }
        else if (tool == T_AREA || tool == T_TILE) { wv::WP g0 = wv::snapGrid(penStart), g1 = snapCur(), a{std::min(g0.x, g1.x), std::min(g0.y, g1.y)}, b{std::max(g0.x, g1.x), std::max(g0.y, g1.y)};
            if (tool == T_TILE) { auto sr = wv::snappedRect(patternI, a.x, a.y, b.x, b.y, wv::BASE_TILE * SIZES[sizeIdx]); a = {sr.x0, sr.y0}; b = {sr.x1, sr.y1}; for (auto& l : tilePreview) for (size_t i = 0; i + 1 < l.size(); i++) line(PX(l[i].x), PY(l[i].y), PX(l[i + 1].x), PY(l[i + 1].y), mix(T_PLANE, T_NOTE, 90), 1); }
            if (tool == T_AREA && areaMode == 3 && haveClip) { double g = 10; wv::WP o = g1; for (int j = 0; j < wallClip.h; j++) for (int i = 0; i < wallClip.w; i++) if (wallClip.cells[j * wallClip.w + i]) fillRect(PX(o.x + i * g), PY(o.y + j * g), (int)(g * PSC), (int)(g * PSC), mix(T_PLANE, fc, 30)); }
            else { Col c = (tool == T_AREA && areaMode == 1) ? fc : T_NOTE; int x0 = PX(a.x), y0 = PY(a.y), x1 = PX(b.x), y1 = PY(b.y); line(x0, y0, x1, y0, c, 1); line(x0, y1, x1, y1, c, 1); line(x0, y0, x0, y1, c, 1); line(x1, y0, x1, y1, c, 1); } } }
    if (tool == T_AREA && areaMode == 2 && haveSel) { int x0 = PX(selA.x), y0 = PY(selA.y), x1 = PX(selB.x), y1 = PY(selB.y); Col c = T_NOTE; line(x0, y0, x1, y0, c, 1); line(x0, y1, x1, y1, c, 1); line(x0, y0, x0, y1, c, 1); line(x1, y0, x1, y1, c, 1); }
    // the cursor: ring + ticks on the grid dot an action would land on (the loupe's target), and the orange cross where the free cursor is
    { wv::WP t = snapCur(); int x = PX(t.x), y = PY(t.y); ring(x, y, 11, T_TEXT, 2); for (int s = -1; s <= 1; s += 2) { line(x + s * 11, y, x + s * 17, y, T_TEXT, 2); line(x, y + s * 11, x, y + s * 17, T_TEXT, 2); }
      if (tool == T_DRAW && !straightMode) { int fx = PX(cxf), fy = PY(cyf); line(fx - 6, fy, fx + 6, fy, T_NOTE, 2); line(fx, fy - 6, fx, fy + 6, T_NOTE, 2); } }
    if (paused) ctxt("Stopped - press Start to play", OX + (int)(wv::WW * PSC / 2), OY + (int)(wv::WH * PSC) - 20, 16, T_TEXT3);
}

// ---------- the stack view ----------
struct Cam { double k = 1, cx = 0, cy = 0, yaw = -0.30, pitch = 0.68; const double spacing = 112, dist = 640, focal = 560;
    SDL_Point project(wv::WP p, double zf, int layers) const { double X = p.x - wv::WW / 2, Y = p.y - wv::WH / 2, Z = (zf - (layers - 1) / 2.0) * spacing; double xr = X * std::cos(yaw) - Y * std::sin(yaw), yr = X * std::sin(yaw) + Y * std::cos(yaw);
        double v = Z * std::cos(pitch) - yr * std::sin(pitch), depth = yr * std::cos(pitch) + Z * std::sin(pitch), sc = focal / (dist - depth); return {(int)std::lround(cx + xr * sc * k), (int)std::lround(cy - v * sc * k)}; } };
static void drawStack() {
    int n = E.layers; if (n < 2) { show3D = false; return; } const double Tnow = wallNow(); Cam cam; cam.yaw = camYaw; cam.pitch = camPitch; const int CX0 = 58, CY0 = 108, CW = 1216, CH = 606;
    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9; for (double f : {0.0, (double)(n - 1)}) for (wv::WP c : {wv::WP{0, 0}, wv::WP{wv::WW, 0}, wv::WP{wv::WW, wv::WH}, wv::WP{0, wv::WH}}) { auto q = cam.project(c, f, n); minX = std::min(minX, (double)q.x); maxX = std::max(maxX, (double)q.x); minY = std::min(minY, (double)q.y); maxY = std::max(maxY, (double)q.y); }
    cam.k = std::min((CW - 60) / (maxX - minX), (CH - 50) / (maxY - minY)); cam.cx = CX0 + CW / 2.0 - (minX + maxX) / 2 * cam.k; cam.cy = CY0 + CH / 2.0 - (minY + maxY) / 2 * cam.k;
    auto D = [&](int f) { return (double)(n - 1 - f); }; auto P = [&](wv::WP p, double f) { return cam.project(p, f, n); };
    std::set<int> active; for (auto& b : liveBangs(wallNow())) active.insert((int)std::lround(b.z));
    for (int f = n - 1; f >= 0; f--) { bool cur = f == curFloor; Col c = fcol(f); SDL_Point q[4] = {P({0, 0}, D(f)), P({wv::WW, 0}, D(f)), P({wv::WW, wv::WH}, D(f)), P({0, wv::WH}, D(f))};
        // the plate: filled as horizontal spans between the four corners
        { SDL_SetRenderDrawColor(R, 20, 21, 24, 255); int ymin = std::min({q[0].y, q[1].y, q[2].y, q[3].y}), ymax = std::max({q[0].y, q[1].y, q[2].y, q[3].y}); Col pc = mix(T_BG, mix(T_PLANE, c, cur ? 7 : 4), 100); SDL_SetRenderDrawColor(R, pc.r, pc.g, pc.b, 255);
          for (int y = ymin; y <= ymax; y++) { int xl = 100000, xr = -100000; for (int e = 0; e < 4; e++) { SDL_Point a = q[e], b = q[(e + 1) % 4]; if ((a.y <= y && b.y > y) || (b.y <= y && a.y > y)) { int x = a.x + (int)((double)(y - a.y) * (b.x - a.x) / (b.y - a.y)); xl = std::min(xl, x); xr = std::max(xr, x); } } if (xl <= xr) SDL_RenderDrawLine(R, xl, y, xr, y); } }
        Col oc = mix(T_BG, c, cur ? 95 : (active.count(f) ? 65 : 40)); for (int e = 0; e < 4; e++) line(q[e].x, q[e].y, q[(e + 1) % 4].x, q[(e + 1) % 4].y, oc, cur ? 2 : 1);
        txt(std::to_string(f + 1), q[3].x - 24, q[3].y - 10, 22, c);
        if (f < (int)E.graphs.size()) for (auto& e : E.graphs[f].edges) for (size_t i = 0; i + 1 < e.pts.size(); i++) { SDL_Point a = P(e.pts[i], D(f)), b = P(e.pts[i + 1], D(f)); line(a.x, a.y, b.x, b.y, mix(T_BG, T_PATH, cur ? 85 : 55), 1); }
        for (size_t i = 0; i < E.dots.size(); i++) if (E.dots[i].layer == f) { SDL_Point p = P(E.dots[i].p, D(f)); int fl = flashSteps((int)i, Tnow); disc(p.x, p.y, fl < 3 ? 6 : 4, fl < 3 ? Col{255, 255, 255} : T_NOTE); }
        for (auto& s : E.sources) if (s.layer == f) { SDL_Point p = P(s.p, D(f)); ring(p.x, p.y, 6, T_TEXT); }
        for (size_t gi = 0; gi < E.gates.size(); gi++) if (E.gates[gi].layer == f) { SDL_Point p = P(E.gates[gi].p, D(f)); Col gc = E.gates[gi].mode == 2 ? T_FLOOR : T_TEXT; line(p.x - 4, p.y - 4, p.x + 4, p.y - 4, gc); line(p.x - 4, p.y + 4, p.x + 4, p.y + 4, gc); line(p.x - 4, p.y - 4, p.x - 4, p.y + 4, gc); line(p.x + 4, p.y - 4, p.x + 4, p.y + 4, gc); } }
    for (auto& l : E.links) { SDL_Point a = P(l.p, D(l.a)), b = P(l.p, D(l.b)); line(a.x, a.y, b.x, b.y, mix(T_BG, T_TEXT2, 55), 1); for (int k = 0; k < 2; k++) { SDL_Point c = k ? b : a; int f = k ? l.b : l.a; disc(c.x, c.y, 6, T_BG); ring(c.x, c.y, 6, fcol(f), 2); disc(c.x, c.y, 2, fcol(f)); } }
    for (auto& bd : liveBangs(Tnow)) { SDL_Point h = P(bd.p, (n - 1) - bd.z), t = P(bd.tail, (n - 1) - bd.tz); Col c = fcol((int)std::lround(bd.z)); line(t.x, t.y, h.x, h.y, mix(T_BG, c, 60), 3); disc(h.x, h.y, 8, mix(T_BG, c, 28)); disc(h.x, h.y, 4, c); disc(h.x, h.y, 2, Col{255, 255, 255}); }
    ctxt(paused ? "Stopped - press Start to play" : "D-pad turns the stack.   A resets the view.", CX0 + CW / 2, CY0 + CH - 22, 16, T_TEXT3);
}

// ---------- the bars ----------
static const int TB_X = 8, TB_Y = 6, TB_H = 60, TB_W = 90;
static void segmented(int x, int y, int w, const std::vector<std::string>& items, int sel) { int n = (int)items.size(); rbox(x, y, w, 32, 8, T_PANEL, T_STROKE); int cw = w / n; for (int i = 0; i < n; i++) { if (i == sel) rfill(x + i * cw + 2, y + 2, cw - 3, 28, 6, T_RAISED); ctxt(items[i], x + i * cw + cw / 2, y + 8, 17, i == sel ? T_TEXT : T_TEXT2); } }
static void drawTopBar() {
    rbox(TB_X, TB_Y, TB_W * N_TOOL, TB_H, 10, T_PANEL, T_STROKE);
    for (int t = 0; t < N_TOOL; t++) { int x = TB_X + t * TB_W; bool on = t == tool; if (on) fillRect(x + 1, TB_Y + 1, TB_W - 1, TB_H - 2, mix(T_PANEL, T_NOTE, 16)); icon(t, x + TB_W / 2, TB_Y + 24, on ? T_NOTE : T_TEXT2, 34); ctxt(TOOLNAME[t], x + TB_W / 2, TB_Y + 41, 16, on ? T_NOTE : T_TEXT2); if (t != N_TOOL - 1) fillRect(x + TB_W, TB_Y + 14, 1, 32, T_STROKE); }
    int x0 = TB_X + TB_W * N_TOOL + 12, bw = 84; rbox(x0, TB_Y, bw * 3, TB_H, 10, T_PANEL, T_STROKE);
    struct It { int ic; const char* nm; bool on, dimmed; } its[3] = {{IC_UNDO, "Undo", false, undoStack.empty()}, {IC_PATCHES, "Patches", showLibrary, false}, {IC_SETUP, "Setup", showSettings, false}};
    for (int i = 0; i < 3; i++) { int x = x0 + i * bw; if (its[i].on) fillRect(x + 1, TB_Y + 1, bw - 1, TB_H - 2, mix(T_PANEL, T_NOTE, 16)); Col c = its[i].on ? T_NOTE : (its[i].dimmed ? T_TEXT3 : T_TEXT2); icon(its[i].ic, x + bw / 2, TB_Y + 24, c, 34); ctxt(its[i].nm, x + bw / 2, TB_Y + 41, 16, c); if (i < 2) fillRect(x + bw, TB_Y + 14, 1, 32, T_STROKE); }
}
static void drawContextBar() {
    const int y = 74, x = 12, hs = 17, HX = 1010;      // hints live left of HX, the status line right of it: they can never overlap
    SDL_Rect clip{0, y - 2, HX - 6, 40}; SDL_RenderSetClipRect(R, &clip);
    auto hint = [&](const std::string& t, int hx) { fitTxt(t, hx, y + 7, hs, T_TEXT2, HX - 12 - hx); };
    switch (tool) {
        case T_DRAW: segmented(x, y, 230, {"Straight", "Freehand"}, straightMode ? 0 : 1); hint(straightMode ? "Hold A, move, let go: draws between grid points." : "Hold A and steer with the stick. Finish on a path to join it.", x + 246); break;
        case T_TILE: { txt("Pattern", x, y + 7, hs, T_TEXT2); rbox(x + 82, y, 170, 32, 8, T_PANEL, T_STROKE); txt(wv::patternName(patternI), x + 96, y + 7, hs + 2, T_TEXT); txt("Size", x + 270, y + 7, hs, T_TEXT2); segmented(x + 322, y, 150, {"1", "2", "4", "8"}, sizeIdx); hint("X pattern   R2+X size   hold A, drag out an area", x + 490); } break;
        case T_AREA: segmented(x, y, 330, {"Active", "Wall", "Select", "Paste"}, areaMode);
            { const char* h[4] = {"Drag out the active part; the rest becomes wall.   L2+X clear walls", "Drag over the grid to make wall.   L2+X clear walls", "Drag to select, then R2+X to copy.   L2+X clear walls", "Move and press A to place the copy.   L2+X clear walls"}; hint(h[areaMode], x + 346); } break;
        case T_GATE: txt("Type", x, y + 7, hs, T_TEXT2); rbox(x + 56, y, 300, 32, 8, T_PANEL, T_STROKE); fitTxt(wv::gateKinds()[gateKind].name, x + 68, y + 7, hs + 2, T_TEXT, 250); txt("v", x + 334, y + 7, hs, T_TEXT2); hint("X picks the type. A places a gate on a path.", x + 376); break;
        case T_CHORD: txt("Chord", x, y + 7, hs, T_TEXT2); rbox(x + 70, y, 270, 32, 8, T_PANEL, T_STROKE); fitTxt(CHORDN[chordKind], x + 82, y + 7, hs + 2, T_TEXT, 230); txt("v", x + 318, y + 7, hs, T_TEXT2); hint("X picks the chord. A places it; again removes it.", x + 360); break;
        case T_PULSE: hint("A on a path starts a pulse. A again changes its rate.", x); break;
        case T_BANG: segmented(x, y, 150, {"Place", "Fire"}, fireMode ? 1 : 0);
            if (fireMode) hint("A on a bang sends it now.   X: Place / Fire", x + 166);
            else { txt("Fires", x + 166, y + 7, hs, T_TEXT2); rbox(x + 226, y, 270, 32, 8, T_PANEL, T_STROKE); fitTxt(bangKind == 0 ? "Once, when play starts" : "Only when I fire it", x + 238, y + 7, hs, T_TEXT, 250); hint("R2+X changes it. A places; again removes.", x + 512); } break;
        case T_SWITCH: txt("At a junction", x, y + 7, hs, T_TEXT2); rbox(x + 140, y, 210, 32, 8, T_PANEL, T_STROKE); txt(NODEN[nodeKind], x + 154, y + 7, hs + 2, T_TEXT); hint("X picks the mode. A on a junction.", x + 372); break;
        case T_LINK: if (E.layers < 2) hint("Add a floor first (Setup).", x); else { auto t = linkTargets(); int tt = std::find(t.begin(), t.end(), linkTo) != t.end() ? linkTo : t[0]; txt("Link this spot to", x, y + 7, hs, T_TEXT2); rbox(x + 180, y, 150, 32, 8, T_PANEL, mix(T_STROKE, T_FLOOR, 60)); txt("Floor " + std::to_string(tt + 1), x + 194, y + 7, hs + 2, T_FLOOR); hint("X picks the floor. A on a path.", x + 350); } break;
        case T_ERASE: hint("Hold A and move over anything to remove it. (B erases from any tool.)", x); break;
    }
    SDL_RenderSetClipRect(R, nullptr);
    std::string st = std::string(paused ? "Stopped" : "Playing") + "   " + std::to_string(bpm) + " BPM" + (dirty ? " *" : ""); SDL_Rect clip2{HX, y - 2, 1280 - HX, 40}; SDL_RenderSetClipRect(R, &clip2);
    txt(st, 1270 - tw(st, 18), y + 7, 18, paused ? T_TEXT2 : fcol(curFloor)); SDL_RenderSetClipRect(R, nullptr);
}
static void drawFloorColumn() {
    int x = 4, w = 50, y = 112; txt("FLOOR", x + 3, y, 14, T_TEXT2); y += 22; int n = E.layers; int h = n * 42; rbox(x, y, w, h, 8, T_PANEL, T_STROKE);
    std::set<int> active; for (auto& b : liveBangs(wallNow())) active.insert((int)std::lround(b.z));
    for (int f = 0; f < n; f++) { int yy = y + f * 42; bool on = f == curFloor; if (on) fillRect(x + 1, yy + (f == 0 ? 2 : 0), w - 2, 42 - (f == 0 || f == n - 1 ? 2 : 0), mix(T_PANEL, fcol(f), 18)); ctxt(std::to_string(f + 1), x + w / 2, yy + 11, 22, on ? fcol(f) : mix(T_PANEL, fcol(f), 66)); if (active.count(f)) disc(x + w - 9, yy + 9, 3, fcol(f)); if (f < n - 1) fillRect(x + 1, yy + 41, w - 2, 1, T_STROKE); }
    y += h + 8; if (n < wv::Engine::maxLayers) { rbox(x, y, w, 38, 8, T_BG, T_STROKE); ctxt("+", x + w / 2, y + 7, 26, T_TEXT2); y += 46; }
    if (n > 1) { rbox(x, y, w, 62, 8, show3D ? mix(T_BG, T_FLOOR, 14) : T_BG, show3D ? mix(T_STROKE, T_FLOOR, 60) : T_STROKE); icon(IC_STACK, x + w / 2, y + 20, show3D ? T_FLOOR : T_TEXT2, 30); ctxt("Stack", x + w / 2, y + 36, 14, show3D ? T_FLOOR : T_TEXT2); ctxt("L1+R1", x + w / 2, y + 48, 12, T_TEXT3); }
}
static void drawFloorPage() {
    fillRect(0, 0, 1280, 720, T_BG);
    drawTopBar(); drawContextBar(); drawFloorColumn();
    SDL_Rect clip{58, 108, 1222, 612}; SDL_RenderSetClipRect(R, &clip);
    if (show3D && E.layers > 1) drawStack(); else drawCanvas();
    SDL_RenderSetClipRect(R, nullptr);
    if (showSettings || showLibrary) drawPanel();
    if (ddOpen) drawDropdown();
}
