// Lamina (iOS version) for handhelds - TrimUI Smart Pro / Brick under Knulli.
// The iOS Lamina (Tessera) engine, ported line for line (weave.hpp; byte-identical to the Swift engine on every demo patch, see tests/parity.sh), with Orca's own synth rack compiled in,
// so it plays by itself: 16 voices on 16 MIDI channels (each floor has a channel), the mixer, ETHA on channel 8, LP SYNTH patches, the sampler.
// Gamepad only. The shared sound pages (VOICES / MIXER / ETHA / TRIM / sample browser) come from Orca's soundui.hpp.
#include <SDL.h>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <algorithm>
#include <signal.h>
#include <sys/wait.h>
#include <chrono>
#include <deque>
#include <atomic>
#include <functional>
#include "weave_io.hpp"
#include "weave_tile.hpp"
#include "synth.hpp"
#include "font_data.hpp"
#ifdef __linux__
#include <fcntl.h>
#include <unistd.h>
#endif

inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// ---------- theme: dark ground, a bright colour per floor ----------
struct Col { Uint8 r, g, b; };
static const Col BG{0, 0, 0}, F_HIGH{255, 255, 255}, F_MED{0x77, 0x77, 0x77}, F_LOW{0x44, 0x44, 0x44}, F_INV{0, 0, 0};
static Col B_HIGH{0xee, 0xee, 0xee}, B_MED{0x72, 0xde, 0xc2}, B_LOW{0x44, 0x44, 0x44};
static const Col B_INV{0xff, 0xb5, 0x45};
static const Col FLOORCOL[6] = {{255, 110, 150}, {255, 190, 70}, {110, 225, 140}, {90, 190, 255}, {195, 140, 255}, {255, 240, 110}};
static const Col GROUND{14, 15, 22}, GRIDDOT{44, 48, 64}, WALLCOL{34, 38, 54};

static SDL_Renderer* R; static SDL_Texture* gFont;
static std::string patchesDir = "songs", currentName = "";
static std::string toastText; static Uint32 toastUntil = 0;
static rack::Rack gRack; static SDL_AudioDeviceID gAudio = 0;
enum Btn { UP, DOWN, LEFT, RIGHT, A, B, X, Y, L1, R1, L2, R2, SELECT, START, MENU, N_BTN };
enum { PG_SET = 20, PG_FILE = 21 };           // this app's own pages; the sound pages use rack::PG_*
static int pg = rack::PG_NONE, pv = 0, prow = 0, mcur = 0, pcol = 0, phead = 0, cwin = 0;
static bool held[N_BTN];
static std::string synthPath() { return patchesDir + "/synth.bin"; }
static void lockA() { if (gAudio) SDL_LockAudioDevice(gAudio); }
static void unlockA() { if (gAudio) SDL_UnlockAudioDevice(gAudio); }
static void toast(const std::string& t) { toastText = t; toastUntil = SDL_GetTicks() + 2500; }
static void serviceSamples(bool wait = false) {
    rack::Rack& K = gRack; if (!K.haveSamples) return;
    for (int v = 0; v < rack::NV; v++) { if (K.vch[v] < 0 || K.e.bank[v].engine != lam::E_SAMPLER) continue; int si = K.e.sampleIndex(K.e.bank[v]); if (si < 0 || K.e.sampleReady(si)) continue;
        lockA(); if (wait) K.e.ensureLoaded(si); else if (!K.e.samples[si].loading.load()) K.e.requestLoad(si); unlockA(); }
    if (K.e.loadsPending > 0) { lockA(); K.e.pumpLoads(); unlockA(); }
}
static void serviceEtha() {
    rack::Rack& K = gRack; bool want = K.vch[rack::ETHA_CH] >= 0 && K.fx.c.on;
    if (want && (!K.fx.ready || (K.pendingResp && K.fx.c.response != K.fx.curResp))) { lockA(); K.fx.setup(K.e.sr); unlockA(); }
    else if (!want && K.fx.ready) { lockA(); K.fx.shutdown(); unlockA(); }
    K.pendingResp = false;
}

// ---------- screen helpers ----------
static void fillRect(int x, int y, int w, int h, Col c, int a = 255) { SDL_SetRenderDrawColor(R, c.r, c.g, c.b, a); SDL_Rect r{x, y, w, h}; SDL_RenderFillRect(R, &r); }
static void drawGlyphPx(char g, int cx, int bottom, int hs, Col c) {       // glyph centred on cx, em box bottom at `bottom`
    if (g < 32 || g > 126) return; int i = g - 32; double s = (hs * 0.75) / 60.0;
    SDL_Rect src{(i % 16) * FONT_CW, (i / 16) * FONT_CH, FONT_CW, FONT_CH};
    SDL_Rect dst{int(cx - 19 * s), int(bottom - 70 * s), int(FONT_CW * s + 1), int(FONT_CH * s + 1)};
    SDL_SetTextureColorMod(gFont, c.r, c.g, c.b); SDL_RenderCopy(R, gFont, &src, &dst);
}
static void openBrowse();
static void closePage() { pg = rack::PG_NONE; lockA(); gRack.audition(pv, false); unlockA(); gRack.save(synthPath().c_str()); }
#include "transmit.hpp"            // ON AIR: the synth's sound goes live to NULLBAND (same code as the Orca handheld app)
static air::Air gAir;
#define AIR_TAP(st, n) gAir.push(st, n)
static void airMenu();
// ---- USER BANK (same as the Orca handheld): named synth sounds, picked with SYNTH = USER. Naming one needs a little on-screen keyboard.
#define ORCA_BANK 1
static bool gUserMode[16] = {}; static std::string gBankName;
static bool nameActive = false; static int nameCh = 0, nameR = 0, nameC = 0; static std::string nameBuf; static bool nameLower = false;
static void voiceSaveBox(int v) { nameActive = true; nameCh = v; nameBuf.clear(); nameR = 0; nameC = 0; }
#include "soundui.hpp"
#include "soundui_input.hpp"
static const char* NAME_ROWS[4] = {"ABCDEFGHIJKLM", "NOPQRSTUVWXYZ", "0123456789_-", nullptr};
static char nameChar(int r, int c) { char ch = NAME_ROWS[r][c]; return (nameLower && ch >= 'A' && ch <= 'Z') ? char(ch + 32) : ch; }
static void nameCommit() {
    std::string n = nameBuf; lam::Instrument& in = gRack.e.bank[nameCh];
    if (n.empty()) { n = in.name; for (auto& c : n) if (!(isalnum((unsigned char)c) || c == '_' || c == '-')) c = '_'; if (n.empty()) n = "SYNTH"; }
    mkdir(bankDir().c_str(), 0777); struct stat st; bool ex = stat(bankPath(n).c_str(), &st) == 0;
    lockA(); bool ok = gRack.saveVoice(bankPath(n).c_str(), nameCh); unlockA();
    nameActive = false; gBankName = n; toast(ok ? (ex ? "Overwrote " : "Saved ") + n : std::string("Save failed"));
}
static void namePress(Btn b) {
    int rowLen[3] = {13, 13, 12};
    if (b == UP) nameR = (nameR + 2) % 3; else if (b == DOWN) nameR = (nameR + 1) % 3;
    else if (b == LEFT) nameC = (nameC + rowLen[nameR] - 1) % rowLen[nameR]; else if (b == RIGHT) nameC = (nameC + 1) % rowLen[nameR];
    nameC = std::min(nameC, rowLen[nameR] - 1);
    if (b == A) { if (nameBuf.size() < 20) nameBuf += nameChar(nameR, nameC); }
    else if (b == B) { if (!nameBuf.empty()) nameBuf.pop_back(); }
    else if (b == Y) nameLower = !nameLower;
    else if (b == X) { if (nameBuf.size() < 20) nameBuf += '_'; }
    else if (b == START) nameCommit();
    else if (b == SELECT) { nameActive = false; toast("Save cancelled"); }
}
static void drawNameBox() {
    fillRect(240, 40, 800, 430, shade(.05f)); fillRect(240, 40, 800, 4, B_INV);
    txt("SAVE SYNTH AS", 270, 58, 34, B_INV);
    std::string shown = nameBuf + ((SDL_GetTicks() / 500) % 2 ? "_" : " "); txt(shown, 270, 120, 44, F_HIGH);
    int rowLen[3] = {13, 13, 12};
    for (int r = 0; r < 3; r++) for (int c = 0; c < rowLen[r]; c++) { int x = 270 + c * 56, y = 200 + r * 64; bool sel = r == nameR && c == nameC; if (sel) fillRect(x - 4, y - 6, 52, 56, B_INV); txt(std::string(1, nameChar(r, c)), x + 8, y, 36, sel ? F_INV : F_HIGH); }
    txt(nameBuf.empty() ? "A TYPE  B DELETE  X UNDERSCORE  Y CASE  START SAVE (BLANK = OWN NAME)  SELECT CANCEL" : "A TYPE  B DELETE  X UNDERSCORE  Y CASE  START SAVE  SELECT CANCEL", 270, 420, 17, F_MED);
}


#include "ui_mid.hpp"

// ---------- ON AIR (menu: Settings > Broadcast) ----------
static void airMenu() {
    int st = gAir.state.load();
    if (st == air::ON_AIR || st == air::CONNECTING) {
        gAir.note("settings: asked to stop the broadcast");
        openDropdown({"Keep broadcasting", "Stop broadcasting"}, 0, [](int i) { if (i == 1) { gAir.note("the user confirmed stopping"); gAir.end(); toast("OFF AIR"); } });
    } else {
        openDropdown({"Cancel", "Go live on NULLBAND (public, gets its own token)"}, 0, [](int i) {
            if (i != 1) return;
            std::string why; mkdir(patchesDir.c_str(), 0755); gAir.logPath = patchesDir + "/air.log";
            if (gAir.begin(std::string(), &why)) toast("Getting a token..."); else toast(why.empty() ? "Could not start" : why);
        });
    }
}
static void drawAirLight() {
    static int lastAir = 0; static std::string failTxt; static Uint32 failUntil = 0; int st = gAir.state.load();
    if (st != lastAir) { if (st == air::FAILED) { failTxt = "AIR STOPPED: " + gAir.error; for (auto& ch : failTxt) ch = (char)toupper((unsigned char)ch); failUntil = SDL_GetTicks() + 30000; } lastAir = st; }
    if (st == air::FAILED && SDL_GetTicks() < failUntil) { int w = int(failTxt.size()) * 15 + 24; fillRect(1280 - w - 16, 666, w, 36, Col{0xd0, 0x10, 0x10}); for (size_t i = 0; i < failTxt.size(); i++) drawGlyphPx(failTxt[i], 1280 - w - 16 + 12 + int((i + .5) * 15), 694, 26, Col{255, 255, 255}); }
    if (st == air::ON_AIR || st == air::CONNECTING) {
        char b[40]; int s = gAir.seconds.load();
        if (st == air::ON_AIR) { int rc = gAir.reconnects.load(); if (rc) snprintf(b, sizeof b, "ON AIR %d:%02d R%d", s / 60, s % 60, rc); else snprintf(b, sizeof b, "ON AIR %d:%02d", s / 60, s % 60); } else snprintf(b, sizeof b, "CONNECTING");
        int w = int(strlen(b)) * 17 + 24; bool blink = st == air::CONNECTING && (SDL_GetTicks() / 400) % 2;
        fillRect(1280 - w - 16, 664, w, 40, blink ? Col{0x40, 0x40, 0x40} : Col{0xd0, 0x10, 0x10});
        for (size_t i = 0; b[i]; i++) drawGlyphPx(b[i], 1280 - w - 16 + 12 + int((i + .5) * 17), 696, 30, Col{255, 255, 255});
    }
}

// ---------- input ----------
static Btn gPadMap[32]; static bool gPadHas[32]; static bool combo[N_BTN]; static bool gQuit = false; static SDL_Joystick* gJoy = nullptr;
static void padDefault(const std::string& name) {
    for (int i = 0; i < 32; i++) gPadHas[i] = false;
    auto set = [&](int j, Btn b) { gPadMap[j] = b; gPadHas[j] = true; };
    std::string n = name; for (char& c : n) c = (char)tolower(c);
    if (n.find("smart pro") != std::string::npos || n.find("smartpro") != std::string::npos) { set(0, A); set(1, B); set(2, X); set(3, Y); set(4, L1); set(5, R1); set(6, L2); set(7, R2); set(8, SELECT); set(9, START); set(10, MENU); }
    else { set(4, B); set(5, A); set(6, Y); set(7, X); set(8, L1); set(9, R1); set(10, L2); set(11, R2); set(12, SELECT); set(13, START); set(14, MENU); }
}
static void padConfig(const char* path) {
    FILE* f = fopen(path, "r"); if (!f) return; char ln[128];
    while (fgets(ln, sizeof ln, f)) {
        char nm[32]; int j; if (sscanf(ln, " %31[A-Za-z0-9]=%d", nm, &j) != 2 || j < 0 || j > 31) continue;
        static const char* names[N_BTN] = {"UP", "DOWN", "LEFT", "RIGHT", "A", "B", "X", "Y", "L1", "R1", "L2", "R2", "SELECT", "START", "MENU"};
        for (int b = 0; b < N_BTN; b++) if (!strcasecmp(nm, names[b])) { for (int i = 0; i < 32; i++) if (gPadHas[i] && gPadMap[i] == (Btn)b) gPadHas[i] = false; gPadMap[j] = (Btn)b; gPadHas[j] = true; }
    }
    fclose(f);
}
static void openPage(int p, int v = -1) { pg = p; if (v >= 0) { pv = v & 15; prow = 0; pcol = 0; phead = 0; cwin = 0; } }
static bool isDpad(Btn b) { return b == UP || b == DOWN || b == LEFT || b == RIGHT; }
static void closePanels() { showSettings = showLibrary = false; wfocus = 0; wscroll = 0; }
static void primaryOption() {
    switch (tool) {
        case T_DRAW: straightMode = !straightMode; break;
        case T_TILE: { std::vector<std::string> n; for (int i = 0; i < wv::N_PATTERN; i++) n.push_back(wv::patternName(i)); openDropdown(n, patternI, [](int v) { patternI = v; }); } break;
        case T_AREA: areaMode = (areaMode + 1) % 4; if (areaMode != 2) haveSel = false; break;
        case T_CHORD: openDropdown(std::vector<std::string>(CHORDN, CHORDN + 6), chordKind, [](int v) { chordKind = v; }); break;
        case T_BANG: fireMode = !fireMode; break;
        case T_SWITCH: openDropdown(std::vector<std::string>(NODEN, NODEN + 3), nodeKind, [](int v) { nodeKind = v; }); break;
        case T_GATE: { std::vector<std::string> n; for (auto& k : wv::gateKinds()) n.push_back(k.name); openDropdown(n, gateKind, [](int v) { gateKind = v; }); } break;
        case T_LINK: { auto t = linkTargets(); if (t.empty()) { toast("Add a floor first (Setup)"); break; } std::vector<std::string> n; int sel = 0; for (size_t i = 0; i < t.size(); i++) { n.push_back("Floor " + std::to_string(t[i] + 1)); if (t[i] == linkTo) sel = (int)i; } openDropdown(n, sel, [t](int v) { linkTo = t[v]; }); } break;
        default: break;
    }
}
static void secondaryOption() {
    switch (tool) {
        case T_TILE: sizeIdx = (sizeIdx + 1) % 4; break;
        case T_AREA: if (areaMode == 2) { if (haveSel) { wallClip = wv::copyWalls(E, curFloor, selA, selB); haveClip = true; areaMode = 3; haveSel = false; toast("Copied. Move and press A to place it."); } else toast("Drag over an area to select it first"); } break;
        case T_BANG: if (!fireMode) openDropdown({"Once, when play starts", "Only when I fire it"}, bangKind, [](int v) { bangKind = v; }); break;
        default: break;
    }
}
static void tertiaryOption() { if (tool == T_AREA) { int z = curFloor; edit([&] { E.clearWalls(z); return true; }); toast("Walls cleared"); } }
static void addFloorMenu() { int z = curFloor; openDropdown({"Add a floor below this one", "Add a floor above this one"}, -1, [z](int v) { if (E.layers >= wv::Engine::maxLayers) return; pushUndo(); E.insertFloor(v == 0 ? z + 1 : z); E.rebuild(); setFloor(v == 0 ? z + 1 : z); giveFloorVoice(curFloor); dirty = true; }); }
static void press(Btn b) {
    for (int i = 0; i < N_BTN; i++) if (held[i] && i != (int)b) combo[i] = true;      // anything pressed while another is held makes that one a modifier, not a tap
    held[b] = true; combo[b] = false;
    if (ddOpen) { if (b == UP) ddSel = std::max(0, ddSel - 1); else if (b == DOWN) ddSel = std::min((int)ddItems.size() - 1, ddSel + 1); else if (b == A) { ddOpen = false; auto f = ddPick; if (f) f(ddSel); } else if (b == B || b == SELECT || b == MENU) ddOpen = false; return; }
    if (nameActive) { namePress(b); return; }
    if (pg && b != START) { pagePress(b); return; }
    if (b == START && held[L2] && held[R2]) { gQuit = true; return; }
    if (b == START) { if (paused) play(); else stopClock(); return; }
    if (pg) return;
    if (showSettings || showLibrary) { if (b == B || b == MENU || b == SELECT) closePanels(); else panelPress(b); return; }
    if (b == SELECT) { if (held[L2]) { openPage(rack::PG_MIX, -1); mcur = E.fs(curFloor).channel; } else { showLibrary = true; showSettings = false; wfocus = 0; wscroll = 0; } return; }
    if (b == MENU) { showSettings = true; showLibrary = false; wfocus = 0; wscroll = 0; return; }
    if (isDpad(b)) {
        if (show3D) { if (b == LEFT) camYaw -= 0.12; else if (b == RIGHT) camYaw += 0.12; else if (b == UP) camPitch = std::max(0.12, camPitch - 0.08); else camPitch = std::min(1.45, camPitch + 0.08); return; }
        dpadMove(b == RIGHT ? 1 : (b == LEFT ? -1 : 0), b == DOWN ? 1 : (b == UP ? -1 : 0)); if (held[B] && !penDown) quickErase(); return; }
    if (b == A) { if (show3D) { camYaw = -0.30; camPitch = 0.68; return; } beginPen(); return; }
    if (b == B) { quickErase(); return; }
    if (b == X) { if (held[Y]) doRedo(); else if (held[R2]) secondaryOption(); else if (held[L2]) tertiaryOption(); else primaryOption(); return; }
    if ((b == R1 && held[L1]) || (b == L1 && held[R1])) { if (E.layers > 1) { show3D = !show3D; toast(show3D ? "Stack view" : "Floor view"); } else toast("Add a floor first"); combo[L1] = combo[R1] = true; return; }
}
static void release(Btn b) {
    held[b] = false;
    if (b == A && pg == rack::PG_VOICE) { lockA(); gRack.audition(pv, false); unlockA(); }
    if (pg || ddOpen || showSettings || showLibrary) { if (b == A) penDown = false; return; }
    if (b == A) { endPen(); return; }
    if (b == Y && !combo[Y]) { doUndo(); return; }
    if (b == L1 && !combo[L1]) { tool = (tool + N_TOOL - 1) % N_TOOL; haveSel = false; return; }
    if (b == R1 && !combo[R1]) { tool = (tool + 1) % N_TOOL; haveSel = false; return; }
    if (b == L2 && !combo[L2]) { setFloor(curFloor - 1); return; }
    if (b == R2 && !combo[R2]) { if (curFloor == E.layers - 1 && E.layers < wv::Engine::maxLayers) addFloorMenu(); else setFloor(curFloor + 1); return; }
}
static bool keyDown(SDL_Keycode k, bool down) {      // keyboard, for trying it on a computer: arrows, Z=A X=B A=X S=Y Q/W=L1/R1 1/2=L2/R2 Tab=Select Return=Start M=Menu
    Btn b; switch (k) { case SDLK_UP: b = UP; break; case SDLK_DOWN: b = DOWN; break; case SDLK_LEFT: b = LEFT; break; case SDLK_RIGHT: b = RIGHT; break; case SDLK_z: b = A; break; case SDLK_x: b = B; break; case SDLK_a: b = X; break; case SDLK_s: b = Y; break;
        case SDLK_q: b = L1; break; case SDLK_w: b = R1; break; case SDLK_1: b = L2; break; case SDLK_2: b = R2; break; case SDLK_TAB: b = SELECT; break; case SDLK_RETURN: b = START; break; case SDLK_m: b = MENU; break; default: return false; }
    if (down) { if (!held[b]) press(b); } else release(b); return true;
}

// ---------- the audio device and the screen ----------
static const char* gShot = nullptr; static bool gShotNow = false;
static void render() {
    SDL_SetRenderDrawColor(R, T_BG.r, T_BG.g, T_BG.b, 255); SDL_RenderClear(R);
    if (pg == rack::PG_VOICE) drawVoicePage(); else if (pg == rack::PG_MIX) drawMixPage(); else if (pg == rack::PG_ETHA) drawEthaPage(); else if (pg == rack::PG_TRIM) drawTrimPage(); else if (pg == rack::PG_BROWSE) drawBrowsePage(); else drawFloorPage();
    if (nameActive) drawNameBox();
    drawAirLight();
    if (SDL_GetTicks() < toastUntil) { int w = tw(toastText, 20) + 28; rbox(640 - w / 2, 650, w, 36, 18, T_RAISED, T_STROKE); ctxt(toastText, 640, 658, 20, T_TEXT); }
    if (gShotNow && gShot) { int w, h; SDL_GetRendererOutputSize(R, &w, &h); SDL_Surface* sf = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888); if (SDL_RenderReadPixels(R, nullptr, SDL_PIXELFORMAT_ARGB8888, sf->pixels, sf->pitch) != 0) printf("shot failed: %s\n", SDL_GetError()); SDL_SaveBMP(sf, gShot); SDL_FreeSurface(sf); gShotNow = false; }
    SDL_RenderPresent(R);
}
static void giveDefaultVoices() {      // a first run: each of the first six channels gets a plain, pleasant voice (change them in Setup > Output > Sound for channel)
    int pick[6] = {36, 40, 7, 32, 37, 20}; if (const char* ev = getenv("LAMINA_DEF")) { int k = 0; const char* p = ev; while (*p && k < 6) { pick[k++] = atoi(p); while (*p && *p != ',') p++; if (*p == ',') p++; } for (; k < 6; k++) pick[k] = pick[0]; }
    for (int c = 0; c < 6; c++) { gRack.initSound(c, lam::E_MACRO, pick[c]); gRack.vch[c] = c; gRack.e.bank[c].revSend = 0.3f; }
    gRack.applyMix();
}
static void installExamples() {      // the demo songs that come with the app are copied into the songs folder the first time
    if (!listSongs().empty()) return; mkdir(patchesDir.c_str(), 0755);
    DIR* d = opendir("examples"); if (!d) return; while (dirent* e = readdir(d)) { std::string n = e->d_name; if (n.size() > 6 && n.substr(n.size() - 6) == ".weave") { std::ifstream in("examples/" + n, std::ios::binary); std::ofstream out(patchesDir + "/" + n, std::ios::binary); out << in.rdbuf(); } } closedir(d);
}
static void writeWav(const char* path, const std::vector<float>& pcm, int sr) {
    FILE* wf = fopen(path, "wb"); uint32_t n = (uint32_t)pcm.size() * 2, srr = sr, br = srr * 4; uint16_t fmt = 1, ch = 2, ba = 4, bits = 16; uint32_t sz = 16, tot = 36 + n;
    fwrite("RIFF", 1, 4, wf); fwrite(&tot, 4, 1, wf); fwrite("WAVEfmt ", 1, 8, wf); fwrite(&sz, 4, 1, wf); fwrite(&fmt, 2, 1, wf); fwrite(&ch, 2, 1, wf); fwrite(&srr, 4, 1, wf); fwrite(&br, 4, 1, wf); fwrite(&ba, 2, 1, wf); fwrite(&bits, 2, 1, wf); fwrite("data", 1, 4, wf); fwrite(&n, 4, 1, wf);
    for (float x : pcm) { int16_t v = (int16_t)(std::max(-1.f, std::min(1.f, x)) * 32767); fwrite(&v, 2, 1, wf); } fclose(wf);
}

int main(int argc, char** argv) {
    const char* shotPath = nullptr; const char* script = nullptr; const char* song = nullptr; const char* wavPath = nullptr; const char* pageShot = nullptr; int runFrames = 0; bool autoPlay = false; unsigned long long seed = 0; int fixedBpm = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--shot") && i + 1 < argc) shotPath = argv[++i]; else if (!strcmp(argv[i], "--frames") && i + 1 < argc) runFrames = atoi(argv[++i]); else if (!strcmp(argv[i], "--play")) autoPlay = true;
        else if (!strcmp(argv[i], "--wav") && i + 1 < argc) wavPath = argv[++i]; else if (!strcmp(argv[i], "--page") && i + 1 < argc) pageShot = argv[++i]; else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed = strtoull(argv[++i], nullptr, 10);
        else if (!strcmp(argv[i], "--script") && i + 1 < argc) script = argv[++i]; else if (!strcmp(argv[i], "--aironair")) { gAir.state = air::ON_AIR; gAir.seconds = 456; } else if (!strcmp(argv[i], "--bpm") && i + 1 < argc) fixedBpm = atoi(argv[++i]); else if (!strcmp(argv[i], "--songs") && i + 1 < argc) patchesDir = argv[++i]; else if (argv[i][0] != '-') song = argv[i];
    }
    SDL_Init(SDL_INIT_VIDEO | SDL_INIT_JOYSTICK | SDL_INIT_AUDIO);
    Uint32 wflags = SDL_WINDOW_SHOWN;
#ifdef __linux__
    wflags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
#else
    wflags |= SDL_WINDOW_RESIZABLE;
#endif
    SDL_Window* win = SDL_CreateWindow("Lamina", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 720, wflags);
    R = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC); if (!R) R = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    SDL_RenderSetLogicalSize(R, 1280, 720); SDL_SetRenderDrawBlendMode(R, SDL_BLENDMODE_BLEND);
    { std::vector<uint32_t> px(FONT_W * FONT_H); for (int i = 0; i < FONT_W * FONT_H; i++) px[i] = 0x00FFFFFFu | (uint32_t(FONT_A[i]) << 24);
      gFont = SDL_CreateTexture(R, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, FONT_W, FONT_H); SDL_UpdateTexture(gFont, nullptr, px.data(), FONT_W * 4); SDL_SetTextureBlendMode(gFont, SDL_BLENDMODE_BLEND); SDL_SetTextureScaleMode(gFont, SDL_ScaleModeLinear); }
    bakeIcons();
    for (int i = 0; i < SDL_NumJoysticks(); i++) { SDL_Joystick* j = SDL_JoystickOpen(i); if (!j) continue; gJoy = j; const char* nm = SDL_JoystickName(j); printf("controller %d: %s\n", i, nm ? nm : "?"); padDefault(nm ? nm : ""); break; }
    padConfig("controls.cfg");
    mkdir(patchesDir.c_str(), 0755); installExamples();
    float sr = 48000.f; bool freshRack = false;
    if (!shotPath && !wavPath) { SDL_AudioSpec want{}, have{}; want.freq = 48000; want.format = AUDIO_F32SYS; want.channels = 2; want.samples = 2048; want.callback = audioCbL;
        gAudio = SDL_OpenAudioDevice(nullptr, 0, &want, &have, SDL_AUDIO_ALLOW_FREQUENCY_CHANGE); if (gAudio) { sr = (float)have.freq; gLatency = have.samples * 1.45 + 400; gOutLat = (double)have.samples / have.freq + 0.008; gCbBudget = 1000.0 * have.samples / have.freq; } else toast("NO AUDIO DEVICE"); }
    printf("audio: %s, %.0f Hz\n", gAudio ? "open" : "none", sr);
    gRack.init(sr); {
        auto isDir = [](const std::string& p) { DIR* d = opendir(p.c_str()); if (!d) return false; closedir(d); return true; };
        std::string sd = getenv("LAMINA_SAMPLES") ? getenv("LAMINA_SAMPLES") : ""; if (sd.empty() || !isDir(sd)) { sd = "samples"; if (!isDir(sd)) sd = "../orca/samples"; if (!isDir(sd)) sd = "../lamina/samples"; }
        if (isDir(sd)) { gRack.initSamples(sd); printf("samples: %zu files in %zu folders (%s)\n", gRack.e.samples.size(), gRack.folders.size(), sd.c_str()); } }
    loadBpm(); loadSync(); if (fixedBpm) bpm = fixedBpm;
    if (!gRack.load(synthPath().c_str())) freshRack = true; if (freshRack) giveDefaultVoices();
    if (gAudio) SDL_PauseAudioDevice(gAudio, 0);
    // the song
    if (song) { std::string s = song; if (s.size() > 6 && s.substr(s.size() - 6) == ".weave") { if (!wv::loadWeaveFile(E, s)) { printf("cannot load %s\n", s.c_str()); return 1; } E.reset(); currentName.clear(); } else openSong(s); }
    else { std::ifstream t(patchesDir + "/current.weave"); if (t && wv::loadWeaveFile(E, patchesDir + "/current.weave")) { E.reset(); } else { auto l = listSongs(); if (!l.empty()) openSong(l[0]); else { E.rebuild(); } } }
    E.rand.s = seed ? seed : (uint64_t)time(nullptr) * 2654435761ull + 1; E.fpb = 4.0; curFloor = 0; dirty = false;
    if (wavPath) {      // offline: run the song for --frames frames and write the sound to a file (no speakers involved)
        serviceEtha(); serviceSamples(true); std::vector<float> pcm; int per = int(48000.0 * 60.0 / bpm / 4.0); std::vector<float> buf(per * 2); E.reset(); E.fpb = 4.0; gRack.e.bpm = (float)bpm;
        for (int f = 0; f < std::max(1, runFrames); f++) { auto out = E.step(); sendFrame(out, gRack.nowS, per); gRack.render(buf.data(), per); pcm.insert(pcm.end(), buf.begin(), buf.end()); }
        writeWav(wavPath, pcm, 48000); printf("wrote %s (%zu frames), %zu notes in the last frame set\n", wavPath, pcm.size() / 2, E.offs.size());
        printf("time by part: macro %.1fs fm %.1fs hyper %.1fs sampler %.1fs drone %.1fs effects+mix %.1fs; voices at the end %d\n", gRack.e.profSec[0], gRack.e.profSec[1], gRack.e.profSec[2], gRack.e.profSec[3], gRack.e.profSec[4], gRack.e.profSec[lam::N_ENGINE], [&] { int n = 0; for (auto& v : gRack.e.voices) n += v.on; return n; }());
        SDL_Quit(); return 0;
    }
    if (shotPath) { for (int f = 0; f < std::max(1, runFrames); f++) { E.step(); } gShotNow = false; if (pageShot) { serviceSamples(true); if (!strcmp(pageShot, "set")) showSettings = true; else if (!strcmp(pageShot, "lib")) showLibrary = true; else if (!strcmp(pageShot, "stack")) show3D = true; else if (!strcmp(pageShot, "mix")) openPage(rack::PG_MIX, 0); else if (!strcmp(pageShot, "voice")) openPage(rack::PG_VOICE, 0); else if (!strcmp(pageShot, "etha")) openPage(rack::PG_ETHA, 0); } }
    paused = !autoPlay && !shotPath;
    if (script) {      // test script: space-separated steps. u d l r = d-pad, a+ a- = hold / release A (same for b x y l1 r1 l2 r2), a = tap, s = start, n = select, m = menu, f30 = run 30 frames while playing
        std::string sc = script; std::stringstream ss(sc); std::string tk; static const char* nm[N_BTN] = {"u", "d", "l", "r", "a", "b", "x", "y", "l1", "r1", "l2", "r2", "n", "s", "m"};
        while (ss >> tk) { if (tk[0] == 'f' && tk.size() > 1 && isdigit((unsigned char)tk[1])) { int n = atoi(tk.c_str() + 1); for (int k = 0; k < n; k++) { if (!paused) { E.fpb = 4.0; E.step(); FrameRec r; r.per = 0.15; r.tk = wallNow(); r.trails = E.lastTrails; r.hits = E.lastHits; gFrames.push_back(r); while (gFrames.size() > 16) gFrames.pop_front(); } } continue; }
            bool plus = tk.size() > 1 && tk.back() == '+', minus = tk.size() > 1 && tk.back() == '-'; std::string base = (plus || minus) ? tk.substr(0, tk.size() - 1) : tk; int bi = -1; for (int k = 0; k < N_BTN; k++) if (base == nm[k]) bi = k;
            if (bi < 0) { printf("script: unknown step %s\n", tk.c_str()); continue; } if (plus) press((Btn)bi); else if (minus) release((Btn)bi); else { press((Btn)bi); release((Btn)bi); } }
    }
    paused = !autoPlay; if (!shotPath) toast("STOPPED - START TO PLAY"); if (autoPlay && !shotPath) play();
    bool run = true; int hatX = 0, hatY = 0; Uint32 hatNext = 0; int frameCount = 0;
    while (run && !gQuit) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) run = false;
            else if (ev.type == SDL_KEYDOWN && !ev.key.repeat) keyDown(ev.key.keysym.sym, true); else if (ev.type == SDL_KEYUP) keyDown(ev.key.keysym.sym, false);
            else if (ev.type == SDL_JOYBUTTONDOWN) { if (ev.jbutton.button < 32 && gPadHas[ev.jbutton.button]) press(gPadMap[ev.jbutton.button]); }
            else if (ev.type == SDL_JOYBUTTONUP) { if (ev.jbutton.button < 32 && gPadHas[ev.jbutton.button]) release(gPadMap[ev.jbutton.button]); }
            else if (ev.type == SDL_JOYHATMOTION) {
                int nx = (ev.jhat.value & SDL_HAT_RIGHT) ? 1 : (ev.jhat.value & SDL_HAT_LEFT) ? -1 : 0, ny = (ev.jhat.value & SDL_HAT_DOWN) ? 1 : (ev.jhat.value & SDL_HAT_UP) ? -1 : 0;
                if (nx != hatX || ny != hatY) { hatX = nx; hatY = ny; hatNext = SDL_GetTicks() + 280; held[UP] = held[DOWN] = held[LEFT] = held[RIGHT] = false; if (nx) press(nx > 0 ? RIGHT : LEFT); else if (ny) press(ny > 0 ? DOWN : UP); }
            }
        }
        if ((hatX || hatY) && SDL_GetTicks() > hatNext) { hatNext = SDL_GetTicks() + 70; Btn hb = hatX ? (hatX > 0 ? RIGHT : LEFT) : (hatY > 0 ? DOWN : UP); press(hb); }
        serviceEtha(); serviceSamples();
        Uint32 now = SDL_GetTicks();
        if (!paused && gAudio) { uint64_t tc = gRack.tickCount.load(std::memory_order_acquire); if (tc - gLastTick > 8) gLastTick = tc - 1; while (gLastTick < tc) { gFrameAt = gRack.tickAt[gLastTick & 63]; gLastTick++; runFrame(); frameCount++; } gFrameAt = -1; }
        else if (!paused) { static Uint32 nextF = 0; if (nextF == 0) nextF = now; if (now >= nextF) { runFrame(); nextF += Uint32(60000.0 / bpm / 4.0); if (now > nextF + 500) nextF = now; frameCount++; } }
        if (gJoy && !pg && !ddOpen && !showSettings && !showLibrary && !show3D) { static Uint32 lastT = 0; Uint32 t = SDL_GetTicks(); double dt = lastT ? std::min(0.1, (t - lastT) / 1000.0) : 0.0; lastT = t; double ax = SDL_JoystickGetAxis(gJoy, 0) / 32767.0, ay = SDL_JoystickGetAxis(gJoy, 1) / 32767.0;
            if (std::fabs(ax) > 0.25 || std::fabs(ay) > 0.25) moveCursorTo(cxf + ax * 110.0 * dt, cyf + ay * 110.0 * dt); }
        gShot = shotPath; gShotNow = shotPath && runFrames && true; render(); if (shotPath) run = false;
        SDL_Delay(8);
    }
    mkdir(patchesDir.c_str(), 0755); { std::ofstream out(patchesDir + "/current.weave"); out << wv::saveWeaveJSON(E); }
    if (gLeadN) printf("picture waits for the sound: average %.1f ms (%.1f .. %.1f) over %ld frames, timing offset %+d ms\n", 1000 * gLeadSum / gLeadN, 1000 * gLeadMin, 1000 * gLeadMax, gLeadN, gPicMs);
    if (gCbN) printf("audio: %ld blocks, average %.2f ms, slowest %.2f ms, %ld over the %.1f ms available\n", gCbN, gCbSum / gCbN, gCbMax, gCbLate, gCbBudget);
    gAir.end(); allNotesOff(); gRack.save(synthPath().c_str()); if (gAudio) SDL_CloseAudioDevice(gAudio); SDL_Quit();
}
