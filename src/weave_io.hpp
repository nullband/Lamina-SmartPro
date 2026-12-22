// .weave files (the iOS Tessera/Lamina save format: JSON) - a tiny JSON reader and the writer, so patches made on the iPad load here and the other way round.
#pragma once
#include "weave.hpp"
#include <fstream>
#include <sstream>

namespace wv {

struct J {
    enum T { NUL, BOOL, NUM, STR, ARR, OBJ } t = NUL; bool b = false; double n = 0; std::string s; std::vector<J> a; std::vector<std::pair<std::string, J>> o;
    const J* get(const char* k) const { for (auto& kv : o) if (kv.first == k) return &kv.second; return nullptr; }
    double num(double d = 0) const { return t == NUM ? n : d; }
};
struct JParser {
    const std::string& s; size_t i = 0; bool ok = true;
    explicit JParser(const std::string& str) : s(str) {}
    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\n' || s[i] == '\t' || s[i] == '\r')) i++; }
    J parse() {
        ws(); J v; if (i >= s.size()) { ok = false; return v; }
        char c = s[i];
        if (c == '{') { v.t = J::OBJ; i++; ws(); if (i < s.size() && s[i] == '}') { i++; return v; }
            while (ok) { ws(); J k = parse(); ws(); if (i >= s.size() || s[i] != ':') { ok = false; break; } i++; J val = parse(); v.o.push_back({k.s, val}); ws(); if (i < s.size() && s[i] == ',') { i++; continue; } if (i < s.size() && s[i] == '}') { i++; break; } ok = false; } }
        else if (c == '[') { v.t = J::ARR; i++; ws(); if (i < s.size() && s[i] == ']') { i++; return v; }
            while (ok) { v.a.push_back(parse()); ws(); if (i < s.size() && s[i] == ',') { i++; continue; } if (i < s.size() && s[i] == ']') { i++; break; } ok = false; } }
        else if (c == '"') { v.t = J::STR; i++; while (i < s.size() && s[i] != '"') { if (s[i] == '\\' && i + 1 < s.size()) { i++; char e = s[i]; v.s += e == 'n' ? '\n' : e == 't' ? '\t' : e; } else v.s += s[i]; i++; } i++; }
        else if (!s.compare(i, 4, "true")) { v.t = J::BOOL; v.b = true; i += 4; } else if (!s.compare(i, 5, "false")) { v.t = J::BOOL; v.b = false; i += 5; } else if (!s.compare(i, 4, "null")) { i += 4; }
        else { char* e; v.n = strtod(s.c_str() + i, &e); if (e == s.c_str() + i) { ok = false; return v; } v.t = J::NUM; i = e - s.c_str(); }
        return v;
    }
};

inline bool loadWeaveJSON(Engine& E, const std::string& text) {
    JParser P(text); J j = P.parse(); if (!P.ok || j.t != J::OBJ) return false;
    const J* ly = j.get("layers"); const J* st = j.get("strokes"); if (!ly || !st) return false; int layers = (int)ly->num(); if (layers < 1 || layers > Engine::maxLayers || (int)st->a.size() != layers) return false;
    Engine e; e.layers = layers; e.strokes.assign(layers, {}); e.walls.assign(layers, {});
    for (int z = 0; z < layers; z++) for (const J& stroke : st->a[z].a) { std::vector<WP> pts; for (size_t k = 0; k + 1 < stroke.a.size(); k += 2) pts.push_back({stroke.a[k].num(), stroke.a[k + 1].num()}); e.strokes[z].push_back(pts); }
    if (const J* d = j.get("dots")) for (const J& r : d->a) if (r.a.size() >= 3) { WDot x; x.layer = (int)r.a[0].num(); x.p = {r.a[1].num(), r.a[2].num()}; x.chord = r.a.size() > 3 ? (int)r.a[3].num() : 0; e.dots.push_back(x); }
    if (const J* d = j.get("sources")) for (const J& r : d->a) if (r.a.size() == 4) { WSource x; x.layer = (int)r.a[0].num(); x.p = {r.a[1].num(), r.a[2].num()}; x.beats = r.a[3].num(); e.sources.push_back(x); }
    if (const J* d = j.get("links")) for (const J& r : d->a) if (r.a.size() == 4) { WLink x; x.a = (int)r.a[0].num(); x.b = (int)r.a[1].num(); x.p = {r.a[2].num(), r.a[3].num()}; e.links.push_back(x); }
    if (const J* d = j.get("gates")) for (const J& r : d->a) if (r.a.size() == 5) { WGate x; x.layer = (int)r.a[0].num(); x.p = {r.a[1].num(), r.a[2].num()}; x.mode = (int)r.a[3].num(); x.beats = r.a[4].num(); e.gates.push_back(x); }
    if (const J* d = j.get("modes")) for (const J& r : d->a) if (r.a.size() == 4) e.modes[e.posKey((int)r.a[0].num(), WP{r.a[1].num(), r.a[2].num()})] = (uint8_t)r.a[3].num();
    if (const J* d = j.get("walls")) for (int z = 0; z < layers && z < (int)d->a.size(); z++) for (const J& c : d->a[z].a) e.walls[z].insert((int)c.num());
    if (const J* s = j.get("settings")) {
        e.settings.root = (int)(s->get("root") ? s->get("root")->num() : 0); e.settings.scale = (int)(s->get("scale") ? s->get("scale")->num() : scaleIndex("Pent major"));
        e.settings.scale = std::max(0, std::min((int)scales().size() - 1, e.settings.scale));
        const J* fl = s->get("floors"); e.settings.floors.clear();
        if (fl && !fl->a.empty()) for (const J& f : fl->a) { FloorSettings x; auto g = [&](const char* k, int d) { const J* v = f.get(k); return v ? (int)v->num() : d; };
            x.travel = g("travel", 3); x.gate = g("gate", 1); x.octave = g("octave", 3); x.channel = g("channel", 0); x.map = g("map", 0); x.related = g("related", 0); x.loopExit = g("loopExit", 8);
            int oldT = g("modTarget", 1); const J* mv = f.get("modVel"); if (mv && mv->t == J::BOOL) { x.modVel = mv->b; x.modTarget = oldT >= 2 ? oldT : 0; } else { x.modVel = oldT == 1; x.modTarget = oldT >= 2 ? oldT : 0; }
            x.modAway = g("modAway", 0); x.modDepth = g("modDepth", 3); x.voices = g("voices", 0); e.settings.floors.push_back(x); }
        else e.settings.floors.push_back(FloorSettings());
    }
    while ((int)e.settings.floors.size() < layers) e.settings.floors.push_back(e.settings.floors.back());
    e.rebuild(); int v = E.gridVersion; double fpb = E.fpb; E = e; E.fpb = fpb; E.gridVersion = v + 1; return true;
}
inline bool loadWeaveFile(Engine& E, const std::string& path) { std::ifstream in(path); if (!in) return false; std::stringstream ss; ss << in.rdbuf(); return loadWeaveJSON(E, ss.str()); }

inline std::string fmtNum(double v) { char b[40]; if (v == std::floor(v) && std::fabs(v) < 1e9) snprintf(b, sizeof b, "%lld", (long long)v); else snprintf(b, sizeof b, "%.10g", v); return b; }
inline std::string saveWeaveJSON(const Engine& E) {
    auto r = [](double v) { return fmtNum(std::round(v * 10) / 10); }; std::string o = "{\"layers\":" + std::to_string(E.layers) + ",\"strokes\":[";
    for (int z = 0; z < E.layers; z++) { if (z) o += ","; o += "["; for (size_t k = 0; k < E.strokes[z].size(); k++) { if (k) o += ","; o += "["; const auto& pts = E.strokes[z][k]; for (size_t i = 0; i < pts.size(); i++) { if (i) o += ","; o += r(pts[i].x) + "," + r(pts[i].y); } o += "]"; } o += "]"; }
    o += "],\"dots\":["; for (size_t i = 0; i < E.dots.size(); i++) { if (i) o += ","; o += "[" + std::to_string(E.dots[i].layer) + "," + fmtNum(E.dots[i].p.x) + "," + fmtNum(E.dots[i].p.y) + "," + std::to_string(E.dots[i].chord) + "]"; }
    o += "],\"sources\":["; for (size_t i = 0; i < E.sources.size(); i++) { if (i) o += ","; o += "[" + std::to_string(E.sources[i].layer) + "," + fmtNum(E.sources[i].p.x) + "," + fmtNum(E.sources[i].p.y) + "," + fmtNum(E.sources[i].beats) + "]"; }
    o += "],\"links\":["; for (size_t i = 0; i < E.links.size(); i++) { if (i) o += ","; o += "[" + std::to_string(E.links[i].a) + "," + std::to_string(E.links[i].b) + "," + fmtNum(E.links[i].p.x) + "," + fmtNum(E.links[i].p.y) + "]"; }
    o += "],\"gates\":["; for (size_t i = 0; i < E.gates.size(); i++) { if (i) o += ","; o += "[" + std::to_string(E.gates[i].layer) + "," + fmtNum(E.gates[i].p.x) + "," + fmtNum(E.gates[i].p.y) + "," + std::to_string(E.gates[i].mode) + "," + fmtNum(E.gates[i].beats) + "]"; }
    o += "],\"modes\":["; { bool first = true; for (auto& kv : E.modes) { if (!first) o += ","; first = false; o += "[" + std::to_string((int)(kv.first / 16777216)) + "," + fmtNum((double)((kv.first % 16777216) / 4096) * WQ) + "," + fmtNum((double)(kv.first % 4096) * WQ) + "," + std::to_string((int)kv.second) + "]"; } }
    o += "],\"walls\":["; for (size_t z = 0; z < E.walls.size(); z++) { if (z) o += ","; o += "["; bool first = true; for (int c : E.walls[z]) { if (!first) o += ","; first = false; o += std::to_string(c); } o += "]"; }
    o += "],\"settings\":{\"root\":" + std::to_string(E.settings.root) + ",\"scale\":" + std::to_string(E.settings.scale) + ",\"floors\":[";
    for (size_t i = 0; i < E.settings.floors.size(); i++) { const FloorSettings& f = E.settings.floors[i]; if (i) o += ",";
        o += "{\"travel\":" + std::to_string(f.travel) + ",\"gate\":" + std::to_string(f.gate) + ",\"octave\":" + std::to_string(f.octave) + ",\"channel\":" + std::to_string(f.channel) + ",\"map\":" + std::to_string(f.map) + ",\"related\":" + std::to_string(f.related)
           + ",\"loopExit\":" + std::to_string(f.loopExit) + ",\"modVel\":" + (f.modVel ? "true" : "false") + ",\"modTarget\":" + std::to_string(f.modTarget) + ",\"modAway\":" + std::to_string(f.modAway) + ",\"modDepth\":" + std::to_string(f.modDepth) + ",\"voices\":" + std::to_string(f.voices) + "}"; }
    o += "]}}"; return o;
}

}  // namespace wv
