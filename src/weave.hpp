// Lamina (iOS / Tessera) engine, ported line for line from WEAVE/Ext/Core/WeaveCore.swift + WeaveGeo.swift.
// Pure C++ (no SDL, no audio): paths are polylines on an open plane, the builder turns them into a graph, pulses travel the graph and sound the notes on grid dots they cross.
// step() returns exactly the bytes the Swift engine returns: [0xF9, sub, 0] = "the messages that follow sound `sub`/127 of the way into the frame", then MIDI triplets.
#pragma once
#include <vector>
#include <map>
#include <set>
#include <unordered_map>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <functional>

namespace wv {

constexpr double WW = 320.0, WH = 200.0, WQ = 0.1, WGRID = 10.0;
constexpr int COLS = 32, ROWS = 20;

struct WP { double x = 0, y = 0; };
inline WP operator-(WP a, WP b) { return {a.x - b.x, a.y - b.y}; }
inline WP operator+(WP a, WP b) { return {a.x + b.x, a.y + b.y}; }
inline WP operator*(WP a, double k) { return {a.x * k, a.y * k}; }
inline bool operator==(WP a, WP b) { return a.x == b.x && a.y == b.y; }
inline double plen(WP a) { return std::sqrt(a.x * a.x + a.y * a.y); }
inline double pdist(WP a, WP b) { return plen(a - b); }
inline WP punit(WP a) { double l = plen(a); return l < 1e-12 ? WP{1, 0} : WP{a.x / l, a.y / l}; }
inline WP snapGrid(WP p) { return {std::max(0.0, std::min(WW, std::round(p.x / WGRID) * WGRID)), std::max(0.0, std::min(WH, std::round(p.y / WGRID) * WGRID))}; }
inline WP snapQ(WP p) { return {std::round(p.x / WQ) * WQ, std::round(p.y / WQ) * WQ}; }
inline int64_t pkey(WP p) { int32_t x = (int32_t)std::round(p.x / WQ), y = (int32_t)std::round(p.y / WQ); return ((int64_t)x << 32) | (uint32_t)y; }
inline int32_t pkx(WP p) { return (int32_t)std::round(p.x / WQ); }
inline int32_t pky(WP p) { return (int32_t)std::round(p.y / WQ); }

// ---------------------------------------------------------------- geometry
struct WEdge {
    int a = 0, b = 0; std::vector<WP> pts; std::vector<double> cum; double len = 0;
    void init(int a_, int b_, std::vector<WP> p) { a = a_; b = b_; pts = std::move(p); cum.assign(1, 0.0); double t = 0; for (size_t i = 1; i < pts.size(); i++) { t += pdist(pts[i], pts[i - 1]); cum.push_back(t); } len = t; }
    WP point(double s) const {
        if (s <= 0) return pts[0]; if (s >= len) return pts.back();
        int lo = 0, hi = (int)cum.size() - 1; while (hi - lo > 1) { int m = (lo + hi) / 2; if (cum[m] <= s) lo = m; else hi = m; }
        double span = cum[hi] - cum[lo], f = span < 1e-12 ? 0 : (s - cum[lo]) / span; return pts[lo] + (pts[hi] - pts[lo]) * f;
    }
    WP tangentOut(bool atA) const { double d = std::min(6.0, len * 0.5); return atA ? punit(point(d) - pts[0]) : punit(point(len - d) - pts.back()); }
    WP tangent(double s, int dir) const { double s0 = std::max(0.0, s - 2), s1 = std::min(len, s + 2); WP v = punit(point(s1) - point(s0)); return dir > 0 ? v : v * -1; }
};
struct Inc { int e; bool atA; };
struct WNode { WP p; std::vector<Inc> inc; };
struct Near { int edge = -1; double s = 0, dist = 0; bool ok = false; };
struct WGraph {
    std::vector<WNode> nodes; std::vector<WEdge> edges;
    Near nearest(WP p, double r) const {
        Near best;
        for (size_t ei = 0; ei < edges.size(); ei++) { const WEdge& e = edges[ei];
            for (size_t i = 0; i + 1 < e.pts.size(); i++) {
                WP a = e.pts[i], b = e.pts[i + 1], ab = b - a; double l2 = ab.x * ab.x + ab.y * ab.y;
                double t = l2 < 1e-12 ? 0 : std::max(0.0, std::min(1.0, ((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / l2));
                WP q = a + ab * t; double d = pdist(q, p);
                if (d <= r && (!best.ok || d < best.dist)) { best.ok = true; best.edge = (int)ei; best.s = e.cum[i] + t * std::sqrt(l2); best.dist = d; }
            } }
        return best;
    }
    std::vector<Near> nearbyEdges(WP p, double r) const {
        std::vector<Near> out;
        for (size_t ei = 0; ei < edges.size(); ei++) { const WEdge& e = edges[ei]; bool have = false; double bs = 0, bd = 0;
            for (size_t i = 0; i + 1 < e.pts.size(); i++) {
                WP a = e.pts[i], b = e.pts[i + 1], ab = b - a; double l2 = ab.x * ab.x + ab.y * ab.y;
                double t = l2 < 1e-12 ? 0 : std::max(0.0, std::min(1.0, ((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / l2)); double d = pdist(a + ab * t, p);
                if (d <= r && (!have || d < bd)) { have = true; bs = e.cum[i] + t * std::sqrt(l2); bd = d; }
            }
            if (have) { Near n; n.ok = true; n.edge = (int)ei; n.s = bs; n.dist = bd; out.push_back(n); } }
        return out;
    }
    int nearestNode(WP p, double r) const { int best = -1; double bd = 0; for (size_t i = 0; i < nodes.size(); i++) { double d = pdist(nodes[i].p, p); if (d <= r && (best < 0 || d < bd)) { best = (int)i; bd = d; } } return best; }
};

struct BuildResult { WGraph graph; std::vector<int> anchorNodes; };
inline BuildResult buildGraph(const std::vector<std::vector<WP>>& strokes, const std::vector<WP>& anchors) {
    struct Seg { WP a, b; };
    const double tol = 0.16;
    std::vector<Seg> segs; std::set<std::pair<int64_t, int64_t>> seen;
    auto lessPK = [](WP a, WP b) { int32_t ax = pkx(a), ay = pky(a), bx = pkx(b), by = pky(b); return ax != bx ? ax < bx : ay < by; };
    for (const auto& st : strokes) { if (st.size() < 2) continue;
        for (size_t i = 0; i + 1 < st.size(); i++) {
            WP a = snapQ(st[i]), b = snapQ(st[i + 1]); if (a == b) continue;
            auto key = lessPK(a, b) ? std::make_pair(pkey(a), pkey(b)) : std::make_pair(pkey(b), pkey(a));
            if (seen.insert(key).second) segs.push_back({a, b});
        } }
    BuildResult res; res.anchorNodes.assign(anchors.size(), -1);
    if (segs.empty()) return res;
    const double cell = 12.0; std::unordered_map<int, std::vector<int>> hash;
    auto cellsFor = [&](const Seg& s) { std::vector<int> r;
        int x0 = (int)((std::min(s.a.x, s.b.x) - tol) / cell), x1 = (int)((std::max(s.a.x, s.b.x) + tol) / cell), y0 = (int)((std::min(s.a.y, s.b.y) - tol) / cell), y1 = (int)((std::max(s.a.y, s.b.y) + tol) / cell);
        for (int cx = x0; cx <= x1; cx++) for (int cy = y0; cy <= y1; cy++) r.push_back((cx + 1) * 4096 + (cy + 1)); return r; };
    for (size_t i = 0; i < segs.size(); i++) for (int c : cellsFor(segs[i])) hash[c].push_back((int)i);
    std::vector<std::vector<WP>> splits(segs.size());
    auto onInterior = [&](WP p, const Seg& s) { WP ab = s.b - s.a; double l2 = ab.x * ab.x + ab.y * ab.y; double t = ((p.x - s.a.x) * ab.x + (p.y - s.a.y) * ab.y) / l2;
        if (t <= 0 || t >= 1) return false; if (pdist(p, s.a) < 0.2 || pdist(p, s.b) < 0.2) return false; return pdist(s.a + ab * t, p) <= tol; };
    std::set<int64_t> done; int64_t n = (int64_t)segs.size();
    // (the Swift version walks the hash in dictionary order; the splits are sorted along each segment afterwards, so the order does not matter)
    for (auto& kv : hash) { const auto& list = kv.second; if (list.size() <= 1) continue;
        for (size_t ii = 0; ii < list.size(); ii++) for (size_t jj = ii + 1; jj < list.size(); jj++) {
            int i = list[ii], j = list[jj]; int64_t key = i < j ? (int64_t)i * n + j : (int64_t)j * n + i; if (!done.insert(key).second) continue;
            const Seg &si = segs[i], &sj = segs[j];
            for (WP e : {sj.a, sj.b}) if (onInterior(e, si)) splits[i].push_back(e);
            for (WP e : {si.a, si.b}) if (onInterior(e, sj)) splits[j].push_back(e);
            WP r = si.b - si.a, s = sj.b - sj.a; double den = r.x * s.y - r.y * s.x;
            if (std::fabs(den) > 1e-9) { WP qp = sj.a - si.a; double t = (qp.x * s.y - qp.y * s.x) / den, u = (qp.x * r.y - qp.y * r.x) / den;
                if (t > 0 && t < 1 && u > 0 && u < 1) { WP p = snapQ(si.a + r * t);
                    if (pdist(p, si.a) > 0.2 && pdist(p, si.b) > 0.2) splits[i].push_back(p);
                    if (pdist(p, sj.a) > 0.2 && pdist(p, sj.b) > 0.2) splits[j].push_back(p); } }
        } }
    std::vector<bool> anchorHas; std::vector<WP> anchorPts;
    for (WP a : anchors) {
        int bi = -1; WP bp; double bd = 0; int cx = (int)(a.x / cell), cy = (int)(a.y / cell); std::set<int> cand;
        for (int dx = -1; dx <= 1; dx++) for (int dy = -1; dy <= 1; dy++) { auto it = hash.find((cx + dx + 1) * 4096 + (cy + dy + 1)); if (it != hash.end()) for (int i : it->second) cand.insert(i); }
        for (int i : cand) { const Seg& s = segs[i]; WP ab = s.b - s.a; double l2 = ab.x * ab.x + ab.y * ab.y; double t = std::max(0.0, std::min(1.0, ((a.x - s.a.x) * ab.x + (a.y - s.a.y) * ab.y) / l2));
            WP p = s.a + ab * t; double d = pdist(p, a); if (d <= 8 && (bi < 0 || d < bd)) { bi = i; bp = p; bd = d; } }
        if (bi >= 0) { WP p = snapQ(bp); if (pdist(p, segs[bi].a) > 0.2 && pdist(p, segs[bi].b) > 0.2) splits[bi].push_back(p); anchorPts.push_back(p); anchorHas.push_back(true); }
        else { anchorPts.push_back(WP{}); anchorHas.push_back(false); }
    }
    std::unordered_map<int64_t, int> vid; std::vector<WP> vpos; std::vector<std::vector<int>> adj;
    auto vertex = [&](WP p) { int64_t k = pkey(p); auto it = vid.find(k); if (it != vid.end()) return it->second; vid[k] = (int)vpos.size(); vpos.push_back(snapQ(p)); adj.emplace_back(); return (int)vpos.size() - 1; };
    for (size_t i = 0; i < segs.size(); i++) { const Seg& s = segs[i]; std::vector<WP> pts; pts.push_back(s.a); for (WP q : splits[i]) pts.push_back(q); pts.push_back(s.b);
        WP ab = s.b - s.a; double l2 = ab.x * ab.x + ab.y * ab.y; WP first = pts.front(), last = pts.back(); std::vector<WP> mid(pts.begin() + 1, pts.end() - 1);
        auto par = [&](WP q) { return ((q - s.a).x * ab.x + (q - s.a).y * ab.y) / l2; };
        std::sort(mid.begin(), mid.end(), [&](WP x, WP y) { return par(x) < par(y); });
        pts.clear(); pts.push_back(first); for (WP q : mid) pts.push_back(q); pts.push_back(last);
        int prev = vertex(pts[0]);
        for (size_t k = 1; k < pts.size(); k++) { int cur = vertex(pts[k]); if (cur != prev) { if (std::find(adj[prev].begin(), adj[prev].end(), cur) == adj[prev].end()) { adj[prev].push_back(cur); adj[cur].push_back(prev); } prev = cur; } } }
    std::set<int> forced; for (size_t i = 0; i < anchorPts.size(); i++) if (anchorHas[i]) { auto it = vid.find(pkey(anchorPts[i])); if (it != vid.end()) forced.insert(it->second); }
    std::vector<int> nodeOf(vpos.size(), -1); WGraph& g = res.graph;
    auto makeNode = [&](int v) { if (nodeOf[v] < 0) { nodeOf[v] = (int)g.nodes.size(); WNode nd; nd.p = vpos[v]; g.nodes.push_back(nd); } };
    for (size_t v = 0; v < vpos.size(); v++) if (adj[v].size() != 2 || forced.count((int)v)) makeNode((int)v);
    std::set<int64_t> visited; auto ek = [](int a, int b) { return ((int64_t)std::min(a, b) << 32) | (int64_t)std::max(a, b); };
    auto walk = [&](int v, int u) {
        std::vector<int> chain{v, u}; visited.insert(ek(v, u)); int prev = v, cur = u;
        while (nodeOf[cur] < 0) { int nxt = prev; for (int c : adj[cur]) if (c != prev) { nxt = c; break; } visited.insert(ek(cur, nxt)); chain.push_back(nxt); prev = cur; cur = nxt; }
        std::vector<WP> pp; for (int c : chain) pp.push_back(vpos[c]); WEdge e; e.init(nodeOf[v], nodeOf[cur], pp); int ei = (int)g.edges.size(); g.edges.push_back(e);
        g.nodes[e.a].inc.push_back({ei, true}); g.nodes[e.b].inc.push_back({ei, false});
    };
    for (size_t v = 0; v < vpos.size(); v++) if (nodeOf[v] >= 0) for (int u : std::vector<int>(adj[v])) if (!visited.count(ek((int)v, u))) walk((int)v, u);
    for (size_t v = 0; v < vpos.size(); v++) for (int u : std::vector<int>(adj[v])) if (!visited.count(ek((int)v, u))) { makeNode((int)v); walk((int)v, u); }
    for (size_t i = 0; i < anchorPts.size(); i++) { if (!anchorHas[i]) continue; auto it = vid.find(pkey(anchorPts[i])); if (it != vid.end() && nodeOf[it->second] >= 0) res.anchorNodes[i] = nodeOf[it->second]; }
    return res;
}

// ---------------------------------------------------------------- scales and settings
struct Scale { const char* name; std::vector<int> steps; };
inline const std::vector<Scale>& scales() {
    static const std::vector<Scale> all = {
        {"Major", {0, 2, 4, 5, 7, 9, 11}}, {"Minor", {0, 2, 3, 5, 7, 8, 10}}, {"Dorian", {0, 2, 3, 5, 7, 9, 10}}, {"Phrygian", {0, 1, 3, 5, 7, 8, 10}}, {"Lydian", {0, 2, 4, 6, 7, 9, 11}},
        {"Mixolydian", {0, 2, 4, 5, 7, 9, 10}}, {"Locrian", {0, 1, 3, 5, 6, 8, 10}}, {"Harmonic minor", {0, 2, 3, 5, 7, 8, 11}}, {"Melodic minor", {0, 2, 3, 5, 7, 9, 11}},
        {"Phrygian dominant", {0, 1, 4, 5, 7, 8, 10}}, {"Double harmonic", {0, 1, 4, 5, 7, 8, 11}}, {"Hungarian minor", {0, 2, 3, 6, 7, 8, 11}}, {"Lydian dominant", {0, 2, 4, 6, 7, 9, 10}},
        {"Altered", {0, 1, 3, 4, 6, 8, 10}}, {"Persian", {0, 1, 4, 5, 6, 8, 11}}, {"Pent major", {0, 2, 4, 7, 9}}, {"Pent minor", {0, 3, 5, 7, 10}}, {"Blues", {0, 3, 5, 6, 7, 10}},
        {"Major blues", {0, 2, 3, 4, 7, 9}}, {"Hirajoshi", {0, 2, 3, 7, 8}}, {"In-sen", {0, 1, 5, 7, 10}}, {"Iwato", {0, 1, 5, 6, 10}}, {"Whole tone", {0, 2, 4, 6, 8, 10}},
        {"Prometheus", {0, 2, 4, 6, 9, 10}}, {"Diminished (W-H)", {0, 2, 3, 5, 6, 8, 9, 11}}, {"Diminished (H-W)", {0, 1, 3, 4, 6, 7, 9, 10}}, {"Augmented", {0, 3, 4, 7, 8, 11}},
        {"Bebop dominant", {0, 2, 4, 5, 7, 9, 10, 11}}, {"Chromatic", {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}}};
    return all;
}
inline int scaleIndex(const std::string& n) { const auto& a = scales(); for (size_t i = 0; i < a.size(); i++) if (n == a[i].name) return (int)i; return 0; }
struct KeyScale { int root, scale; };
inline bool relativeKey(int root, int scale, KeyScale& out) {
    const std::string n = scales()[std::max(0, std::min((int)scales().size() - 1, scale))].name;
    static const std::map<std::string, std::pair<int, std::string>> m = {{"Major", {9, "Minor"}}, {"Minor", {3, "Major"}}, {"Dorian", {10, "Major"}}, {"Phrygian", {8, "Major"}}, {"Lydian", {7, "Major"}}, {"Mixolydian", {5, "Major"}}, {"Locrian", {1, "Major"}},
        {"Pent major", {9, "Pent minor"}}, {"Pent minor", {3, "Pent major"}}, {"Harmonic minor", {3, "Major"}}, {"Melodic minor", {3, "Major"}}, {"Blues", {3, "Major blues"}}, {"Major blues", {9, "Blues"}}};
    auto it = m.find(n); if (it == m.end()) return false; out = {(root + it->second.first) % 12, scaleIndex(it->second.second)}; return true;
}
inline KeyScale companionKey(int root, int scale, int kind) {
    KeyScale r;
    switch (kind) {
        case 1: if (relativeKey(root, scale, r)) return r; return {root, scale};
        case 2: return {(root + 7) % 12, scale};
        case 3: return {(root + 5) % 12, scale};
        case 4: { KeyScale d{(root + 7) % 12, scale}; if (relativeKey(d.root, d.scale, r)) return r; return d; }
        case 5: { KeyScale d{(root + 5) % 12, scale}; if (relativeKey(d.root, d.scale, r)) return r; return d; }
        default: return {root, scale};
    }
}
inline const char* noteName(int pc) { static const char* n[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"}; return n[((pc % 12) + 12) % 12]; }

struct FloorSettings {
    int travel = 3, gate = 1, octave = 3, channel = 0, map = 0, related = 0, loopExit = 8; bool modVel = true; int modTarget = 0, modAway = 0, modDepth = 3, voices = 0;
};
struct Settings { int root = 0; int scale = 15; std::vector<FloorSettings> floors{FloorSettings()}; };   // 15 = Pent major

struct WDot { int layer = 0; WP p; int chord = 0; };
struct WSource { int layer = 0; WP p; double beats = 4; };
struct WGate { int layer = 0; WP p; int mode = 0; double beats = 0; };
struct WLink { int a = 0, b = 0; WP p; };
struct TrailPoint { WP p; int z = 0; bool jump = false; };
struct Bang {
    int id = 0, layer = 0, edge = 0, dir = 1; double s = 0; bool fresh = true; int age = 0, bounces = 0; WP home; int homeLayer = 0; int shift = 0, oct = 0, vel = 0; int holdUntil = 0; bool heldAtNode = false;
    std::map<int, int> visits; int lastNew = 0;
};
struct Hit { int dot = 0; double phi = 0; int shift = 0, oct = 0, vel = 0; double v = 0; };
struct HitTag { int shift = 0, oct = 0, vel = 0; };
struct SplitMix {
    uint64_t s = 0x1234567;
    uint64_t next() { s += 0x9E3779B97F4A7C15ull; uint64_t z = s; z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull; z = (z ^ (z >> 27)) * 0x94D049BB133111EBull; return z ^ (z >> 31); }
    double unit() { return (double)(next() >> 11) / (double)(1ull << 53); }
};
struct Spot { int kind = 0; int a = 0; double s = 0; };       // 0 none, 1 node(a), 2 edge(a, s)

struct WallClip { int w = 0, h = 0; std::vector<bool> cells; };
struct EditSnap { int layers; std::vector<std::vector<std::vector<WP>>> strokes; std::vector<WDot> dots; std::vector<WSource> sources; std::vector<WLink> links; std::vector<WGate> gates; std::map<int64_t, uint8_t> modes; std::vector<std::set<int>> walls; };

struct GateKind { const char* name; int mode; double beats; };
inline const std::vector<GateKind>& gateKinds() {
    static const std::vector<GateKind> k = {{"Block", 0, 0}, {"Bounce", 1, 0}, {"Door 1/1", 2, 4}, {"Door 1/2", 2, 2}, {"Door 1/4", 2, 1}, {"Door 1/8", 2, 0.5}, {"Door 1/16", 2, 0.25},
        {"Delay 1/16", 3, 0.25}, {"Delay 1/8", 3, 0.5}, {"Delay 1/4", 3, 1}, {"Delay 1/2", 3, 2}, {"Delay 1/1", 3, 4}, {"Chance 25%", 4, 0.25}, {"Chance 50%", 4, 0.5}, {"Chance 75%", 4, 0.75},
        {"Every 2nd passes", 5, 2}, {"Every 3rd passes", 5, 3}, {"Every 4th passes", 5, 4}, {"Every 8th passes", 5, 8}, {"Hold to the beat", 6, 1}, {"Hold to the bar", 6, 4},
        {"Transpose +1 step", 7, 1}, {"Transpose +2 steps", 7, 2}, {"Transpose +3 steps", 7, 3}, {"Octave up", 7, 100}, {"Transpose -1 step", 7, -1}, {"Transpose -2 steps", 7, -2}, {"Octave down", 7, -100},
        {"Louder", 8, 30}, {"Softer", 8, -30}, {"Portal", 9, 0}, {"Lets 1 through", 10, 1}, {"Lets 2 through", 10, 2}, {"Lets 4 through", 10, 4}, {"Lets 8 through", 10, 8}, {"Flip-flop", 11, 0}};
    return k;
}

// ---------------------------------------------------------------- the engine
struct Engine {
    static constexpr double ladder[8] = {1, 2, 3, 4, 6, 8, 12, 16};
    static constexpr double pulseCycle[7] = {4, 2, 1, 0.5, 0.25, 8, 16};
    static constexpr double bangAtStart = -1.0, bangByHand = -2.0;
    static constexpr int maxLayers = 6, maxAge = 2048;
    static constexpr double hitRadius = 2.0;
    static constexpr double gateCycleBeats[7] = {0, 0, 4, 2, 1, 0.5, 0.25};
    static constexpr int gateCycleMode[7] = {0, 1, 2, 2, 2, 2, 2};
    double fpb = 4.0;

    int layers = 1; std::vector<std::vector<std::vector<WP>>> strokes; std::vector<WDot> dots; std::vector<WSource> sources; std::vector<WLink> links; std::vector<WGate> gates;
    std::map<int64_t, uint8_t> modes; std::vector<std::set<int>> walls; Settings settings; int gridVersion = 0;

    std::vector<WGraph> graphs;
    std::vector<std::vector<Spot>> dotSpots; std::vector<bool> dotActive; std::vector<Spot> srcSpot;
    std::vector<std::map<int, std::vector<std::pair<double, int>>>> edgeGates; std::vector<std::map<int, std::vector<int>>> nodeGates; std::vector<std::vector<Spot>> gateSpots;
    std::vector<WGate> wallGates; std::vector<std::vector<bool>> wallStart, wallEnd; bool wallBounce = false; std::map<int, int> portalTurn;
    std::vector<std::map<int, std::vector<std::pair<int, int>>>> nodeLinks; std::vector<std::map<int, std::vector<std::pair<double, int>>>> edgeDots; std::vector<std::map<int, std::vector<int>>> nodeDot;
    Engine() { strokes.resize(1); walls.resize(1); graphs.resize(1); edgeGates.resize(1); nodeGates.resize(1); nodeLinks.resize(1); edgeDots.resize(1); nodeDot.resize(1); }

    std::vector<Bang> bangs; int tick = 0; std::vector<uint8_t> dotFlash;
    struct Off { int due; uint8_t note, ch, sub; int floor; };
    std::vector<Off> offs; std::vector<int> pending; std::map<int, std::vector<TrailPoint>> lastTrails; struct LastHit { int dot; double phi; }; std::vector<LastHit> lastHits;
    int nextBangId = 0; std::map<int64_t, int> srcTurn, togs, ltogs; bool haveLanded = false; int landedLayer = 0, landedNode = 0; std::map<int, int> gateCount; std::map<int, int> modLast; SplitMix rand;

    int64_t posKey(int layer, WP p) const { return (int64_t)layer * 16777216 + (int64_t)pkx(p) * 4096 + (int64_t)pky(p); }

    // ---- walls
    bool isWalled(int z, WP p) const {
        if (z < 0 || z >= (int)walls.size() || walls[z].empty()) return false;
        double g = WGRID, fx = p.x / g, fy = p.y / g; bool ex = std::fabs(fx - std::round(fx)) < 1e-6, ey = std::fabs(fy - std::round(fy)) < 1e-6;
        std::vector<int> xs = ex ? std::vector<int>{(int)std::round(fx) - 1, (int)std::round(fx)} : std::vector<int>{(int)std::floor(fx)}, ys = ey ? std::vector<int>{(int)std::round(fy) - 1, (int)std::round(fy)} : std::vector<int>{(int)std::floor(fy)};
        bool any = false;
        for (int cy : ys) for (int cx : xs) { if (cx < 0 || cy < 0 || cx >= COLS || cy >= ROWS) continue; if (!walls[z].count(cy * COLS + cx)) return false; any = true; }
        return any;
    }
    bool touchesWall(int z, WP p) const {
        if (z < 0 || z >= (int)walls.size() || walls[z].empty()) return false;
        double g = WGRID, fx = p.x / g, fy = p.y / g; bool ex = std::fabs(fx - std::round(fx)) < 1e-6, ey = std::fabs(fy - std::round(fy)) < 1e-6;
        std::vector<int> xs = ex ? std::vector<int>{(int)std::round(fx) - 1, (int)std::round(fx)} : std::vector<int>{(int)std::floor(fx)}, ys = ey ? std::vector<int>{(int)std::round(fy) - 1, (int)std::round(fy)} : std::vector<int>{(int)std::floor(fy)};
        for (int cy : ys) for (int cx : xs) if (cx >= 0 && cy >= 0 && cx < COLS && cy < ROWS && walls[z].count(cy * COLS + cx)) return true;
        return false;
    }
    void setWalls(int z, WP a, WP b, bool wall) {
        if (z < 0 || z >= layers) return; while ((int)walls.size() < layers) walls.emplace_back();
        int x0 = (int)std::round(std::min(a.x, b.x) / WGRID), x1 = (int)std::round(std::max(a.x, b.x) / WGRID), y0 = (int)std::round(std::min(a.y, b.y) / WGRID), y1 = (int)std::round(std::max(a.y, b.y) / WGRID);
        if (x1 <= x0 || y1 <= y0) return;
        for (int cy = std::max(0, y0); cy < std::min(ROWS, y1); cy++) for (int cx = std::max(0, x0); cx < std::min(COLS, x1); cx++) { int k = cy * COLS + cx; if (wall) walls[z].insert(k); else walls[z].erase(k); }
    }
    void setActive(int z, WP a, WP b) { if (z < 0 || z >= layers) return; while ((int)walls.size() < layers) walls.emplace_back(); if (walls[z].empty()) for (int k = 0; k < COLS * ROWS; k++) walls[z].insert(k); setWalls(z, a, b, false); }
    void clearWalls(int z) { if (z >= 0 && z < (int)walls.size()) walls[z].clear(); }
    void buildWalls() {
        wallGates.clear(); struct Found { int z, ei; double s; bool plus; WP p; }; std::vector<Found> found;
        wallStart.clear(); for (auto& g : graphs) wallStart.emplace_back(g.edges.size(), false); wallEnd = wallStart;
        int lim = std::min({layers, (int)walls.size(), (int)graphs.size()});
        for (int z = 0; z < lim; z++) { if (walls[z].empty()) continue;
            for (size_t ei = 0; ei < graphs[z].edges.size(); ei++) { const WEdge& e = graphs[z].edges[ei];
                double step = 0.4; int n = std::max(1, (int)std::ceil(e.len / step)); auto s = [&](int i) { return std::min(e.len, (double)i * e.len / (double)n); };
                bool prev = isWalled(z, e.point(0)); if (prev) wallStart[z][ei] = true;
                for (int i = 1; i <= n; i++) { bool cur = isWalled(z, e.point(s(i)));
                    if (cur != prev) { double lo = s(i - 1), hi = s(i); for (int k = 0; k < 22; k++) { double m = (lo + hi) / 2; if (isWalled(z, e.point(m)) == prev) lo = m; else hi = m; }
                        double open = prev ? hi : lo;
                        if (!prev && cur) { if (open > e.len - 0.7) wallEnd[z][ei] = true; else if (open < 0.7) wallStart[z][ei] = true; else found.push_back({z, (int)ei, open, true, e.point(open)}); }
                        else { if (open < 0.7) wallStart[z][ei] = true; else found.push_back({z, (int)ei, open, false, e.point(open)}); } }
                    prev = cur; }
                if (prev) wallEnd[z][ei] = true; } }
        for (size_t k = 0; k < found.size(); k++) { const Found& f = found[k]; wallGates.push_back({f.z, f.p, 1, f.plus ? 1.0 : 0.0}); edgeGates[f.z][f.ei].push_back({f.s, (int)gates.size() + (int)k}); }
    }
    bool wallBlocked(int z, int e, bool atA) const { if (z >= (int)wallStart.size() || e >= (int)wallStart[z].size()) return false; return atA ? wallStart[z][e] : wallEnd[z][e]; }

    // ---- editing (callers finish with rebuild())
    std::vector<std::vector<WP>> openRuns(int z, const std::vector<WP>& pts) const {
        if (pts.size() < 2 || z < 0 || z >= (int)walls.size() || walls[z].empty()) return {pts};
        std::vector<std::vector<WP>> runs; std::vector<WP> cur;
        auto add = [&](WP p) { if (!cur.empty() && pdist(cur.back(), p) < 1e-6) return; cur.push_back(p); };
        auto close = [&]() { if (cur.size() >= 2) runs.push_back(cur); cur.clear(); };
        WP prev = pts[0]; bool prevWall = isWalled(z, prev); if (!prevWall) add(prev);
        for (size_t qi = 1; qi < pts.size(); qi++) { WP q = pts[qi]; int n = std::max(1, (int)std::ceil(pdist(prev, q) / 0.4)); WP a = prev; bool aWall = prevWall;
            for (int i = 1; i <= n; i++) { double t = (double)i / (double)n; WP b = i == n ? q : WP{prev.x + (q.x - prev.x) * t, prev.y + (q.y - prev.y) * t}; bool bWall = isWalled(z, b);
                if (bWall != aWall) { WP lo = a, hi = b; for (int k = 0; k < 22; k++) { WP m{(lo.x + hi.x) / 2, (lo.y + hi.y) / 2}; if (isWalled(z, m) == aWall) lo = m; else hi = m; }
                    WP open = aWall ? hi : lo; if (aWall) add(open); else { add(open); close(); } }
                a = b; aWall = bWall; }
            if (!aWall) add(q); prev = q; prevWall = aWall; }
        close(); return runs;
    }
    bool nearestPathPoint(int z, WP p, double r, WP& out) const { if (z >= (int)graphs.size()) return false; Near h = graphs[z].nearest(p, r); if (!h.ok) return false; out = graphs[z].edges[h.edge].point(h.s); return true; }
    int addStroke(int z, std::vector<WP> p, bool snapEnds = true) {
        if (z < 0 || z >= layers || p.size() < 2) return 0;
        if (snapEnds) { WP s; if (nearestPathPoint(z, p[0], 7, s)) p[0] = s; if (nearestPathPoint(z, p.back(), 7, s)) p.back() = s; }
        int n = 0; for (auto& run : openRuns(z, p)) if (run.size() >= 2) { strokes[z].push_back(run); n++; } return n;
    }
    std::vector<WP> gridCandidates(WP p) const {
        double g = WGRID, x0 = std::floor(p.x / g), y0 = std::floor(p.y / g); std::vector<WP> c;
        for (int dx = 0; dx <= 1; dx++) for (int dy = 0; dy <= 1; dy++) c.push_back({(x0 + dx) * g, (y0 + dy) * g});
        std::vector<WP> r; for (WP q : c) if (q.x >= 0 && q.y >= 0 && q.x <= WW && q.y <= WH) r.push_back(q);
        std::stable_sort(r.begin(), r.end(), [&](WP a, WP b) { return pdist(a, p) < pdist(b, p); }); return r;
    }
    bool gridDotOnPath(int z, WP p, WP& out) const { if (z >= (int)graphs.size()) return false; for (WP c : gridCandidates(p)) if (graphs[z].nearest(c, hitRadius).ok && !isWalled(z, c)) { out = c; return true; } return false; }
    bool toggleDot(int z, WP p) { WP g; bool hg = gridDotOnPath(z, p, g);
        for (size_t i = 0; i < dots.size(); i++) if (dots[i].layer == z && (pdist(dots[i].p, p) < 6 || (hg && pdist(dots[i].p, g) < 1))) { dots.erase(dots.begin() + i); return true; }
        if (!hg) return false; WDot d; d.layer = z; d.p = g; dots.push_back(d); return true; }
    bool setChord(int z, WP p, int kind) { WP g; bool hg = gridDotOnPath(z, p, g);
        for (size_t i = 0; i < dots.size(); i++) if (dots[i].layer == z && (pdist(dots[i].p, p) < 6 || (hg && pdist(dots[i].p, g) < 1))) { if (dots[i].chord == kind) dots.erase(dots.begin() + i); else dots[i].chord = kind; return true; }
        if (!hg) return false; WDot d; d.layer = z; d.p = g; d.chord = kind; dots.push_back(d); return true; }
    bool cycleSource(int z, WP p) { WP g; bool hg = gridDotOnPath(z, p, g);
        for (size_t i = 0; i < sources.size(); i++) if (sources[i].layer == z && (pdist(sources[i].p, p) < 6 || (hg && pdist(sources[i].p, g) < 1))) {
            if (sources[i].beats < 0) { sources[i].beats = pulseCycle[0]; return true; }
            int k = 0; for (int j = 0; j < 7; j++) if (pulseCycle[j] == sources[i].beats) { k = j; break; }
            if (k + 1 >= 7) sources.erase(sources.begin() + i); else sources[i].beats = pulseCycle[k + 1]; return true; }
        if (!hg) return false; WSource s; s.layer = z; s.p = g; s.beats = pulseCycle[0]; sources.push_back(s); return true; }
    bool setGate(int z, WP p, int mode, double beats) { WP g; bool hg = gridDotOnPath(z, p, g);
        for (size_t i = 0; i < gates.size(); i++) if (gates[i].layer == z && (pdist(gates[i].p, p) < 6 || (hg && pdist(gates[i].p, g) < 1))) {
            if (gates[i].mode == mode && (mode == 9 || gates[i].beats == beats)) gates.erase(gates.begin() + i); else if (mode == 9) { gates[i].mode = 9; gates[i].beats = 1; } else { gates[i].mode = mode; gates[i].beats = beats; } return true; }
        if (!hg) return false; WGate t; t.layer = z; t.p = g; t.mode = mode; t.beats = mode == 9 ? 1 : beats; gates.push_back(t); return true; }
    bool setBang(int z, WP p, double kind) { WP g; bool hg = gridDotOnPath(z, p, g);
        for (size_t i = 0; i < sources.size(); i++) if (sources[i].layer == z && (pdist(sources[i].p, p) < 6 || (hg && pdist(sources[i].p, g) < 1))) { if (sources[i].beats == kind) sources.erase(sources.begin() + i); else sources[i].beats = kind; return true; }
        if (!hg) return false; WSource s; s.layer = z; s.p = g; s.beats = kind; sources.push_back(s); return true; }
    bool fire(int z, WP p) { int bi = -1; double bd = 0; for (size_t i = 0; i < sources.size(); i++) { double d = pdist(sources[i].p, p); if (bi < 0 || d < bd) { bi = (int)i; bd = d; } }
        if (bi < 0 || sources[bi].layer != z || bd >= 9) return false; if (isWalled(z, sources[bi].p)) return false; if (std::find(pending.begin(), pending.end(), bi) == pending.end()) pending.push_back(bi); return true; }
    bool setMode(int z, WP p, int mode) { if (z >= (int)graphs.size()) return false; int n = graphs[z].nearestNode(p, 10); if (n < 0) return false; int64_t k = posKey(z, graphs[z].nodes[n].p);
        auto it = modes.find(k); if (mode == 0 || (it != modes.end() && it->second == (uint8_t)mode)) modes.erase(k); else modes[k] = (uint8_t)mode; return true; }
    bool toggleLink(int z, WP p, int f) { if (f < 0 || f >= layers || f == z) return false; int lo = std::min(z, f), hi = std::max(z, f); WP g; bool hg = gridDotOnPath(z, p, g);
        for (size_t i = 0; i < links.size(); i++) if (links[i].a == lo && links[i].b == hi && (pdist(links[i].p, p) < 6 || (hg && pdist(links[i].p, g) < 1))) { links.erase(links.begin() + i); return true; }
        if (!hg || isWalled(f, g)) return false; WLink l; l.a = lo; l.b = hi; l.p = g; links.push_back(l); return true; }
    void erase(int z, WP p, double r = 6) {
        auto& st = strokes[z]; st.erase(std::remove_if(st.begin(), st.end(), [&](const std::vector<WP>& s) {
            for (size_t i = 0; i + 1 < s.size(); i++) { WP a = s[i], b = s[i + 1], ab = b - a; double l2 = ab.x * ab.x + ab.y * ab.y, t = l2 < 1e-12 ? 0 : std::max(0.0, std::min(1.0, ((p.x - a.x) * ab.x + (p.y - a.y) * ab.y) / l2)); if (pdist(a + ab * t, p) <= r) return true; } return false; }), st.end());
        dots.erase(std::remove_if(dots.begin(), dots.end(), [&](const WDot& d) { return d.layer == z && pdist(d.p, p) < r + 3; }), dots.end());
        sources.erase(std::remove_if(sources.begin(), sources.end(), [&](const WSource& d) { return d.layer == z && pdist(d.p, p) < r + 3; }), sources.end());
        gates.erase(std::remove_if(gates.begin(), gates.end(), [&](const WGate& d) { return d.layer == z && pdist(d.p, p) < r + 3; }), gates.end());
        links.erase(std::remove_if(links.begin(), links.end(), [&](const WLink& d) { return (d.a == z || d.b == z) && pdist(d.p, p) < r + 3; }), links.end());
    }
    void clearFloor(int z) { if (z < 0 || z >= layers) return; strokes[z].clear();
        dots.erase(std::remove_if(dots.begin(), dots.end(), [&](const WDot& d) { return d.layer == z; }), dots.end()); sources.erase(std::remove_if(sources.begin(), sources.end(), [&](const WSource& d) { return d.layer == z; }), sources.end());
        gates.erase(std::remove_if(gates.begin(), gates.end(), [&](const WGate& d) { return d.layer == z; }), gates.end()); links.erase(std::remove_if(links.begin(), links.end(), [&](const WLink& d) { return d.a == z || d.b == z; }), links.end()); }
    void insertFloor(int index) {
        if (layers >= maxLayers) return; int i = std::max(0, std::min(layers, index)); auto sh = [&](int l) { return l >= i ? l + 1 : l; };
        for (auto& d : dots) d.layer = sh(d.layer); for (auto& d : sources) d.layer = sh(d.layer); for (auto& d : gates) d.layer = sh(d.layer); for (auto& l : links) { l.a = sh(l.a); l.b = sh(l.b); }
        std::map<int64_t, uint8_t> nm; for (auto& kv : modes) nm[(int64_t)sh((int)(kv.first / 16777216)) * 16777216 + kv.first % 16777216] = kv.second; modes = nm;
        strokes.insert(strokes.begin() + i, std::vector<std::vector<WP>>()); while ((int)walls.size() < layers) walls.emplace_back(); walls.insert(walls.begin() + std::min(i, (int)walls.size()), std::set<int>());
        while ((int)settings.floors.size() < layers) settings.floors.push_back(settings.floors.back());
        FloorSettings f = settings.floors[std::max(0, std::min((int)settings.floors.size() - 1, i == 0 ? 0 : i - 1))]; f.octave = std::max(1, std::min(6, i == 0 ? f.octave + 1 : f.octave - 1)); f.related = 0;
        settings.floors.insert(settings.floors.begin() + std::min(i, (int)settings.floors.size()), f);
        for (auto& b : bangs) if (b.layer >= i) b.layer++;
        if (i <= (int)graphs.size()) graphs.insert(graphs.begin() + i, WGraph());
        layers++;
    }
    void addFloor() { insertFloor(layers); }
    void removeFloor(int index) {
        if (layers <= 1 || index < 0 || index >= layers) return; clearFloor(index); auto sh = [&](int l) { return l > index ? l - 1 : l; };
        for (auto& d : dots) d.layer = sh(d.layer); for (auto& d : sources) d.layer = sh(d.layer); for (auto& d : gates) d.layer = sh(d.layer); for (auto& l : links) { l.a = sh(l.a); l.b = sh(l.b); }
        std::map<int64_t, uint8_t> nm; for (auto& kv : modes) { int l = (int)(kv.first / 16777216); if (l != index) nm[(int64_t)sh(l) * 16777216 + kv.first % 16777216] = kv.second; } modes = nm;
        strokes.erase(strokes.begin() + index); if (index < (int)walls.size()) walls.erase(walls.begin() + index); if (index < (int)settings.floors.size() && settings.floors.size() > 1) settings.floors.erase(settings.floors.begin() + index);
        bangs.erase(std::remove_if(bangs.begin(), bangs.end(), [&](const Bang& b) { return b.layer == index; }), bangs.end()); for (auto& b : bangs) if (b.layer > index) b.layer--;
        if (index < (int)graphs.size()) graphs.erase(graphs.begin() + index); pending.erase(std::remove_if(pending.begin(), pending.end(), [&](int p) { return p >= (int)sources.size(); }), pending.end()); layers--;
    }
    void duplicateFloor(int index) {
        if (layers >= maxLayers || index < 0 || index >= layers) return; insertFloor(index + 1); int n = index + 1; strokes[n] = strokes[index]; while ((int)walls.size() < layers) walls.emplace_back(); walls[n] = walls[index];
        { std::vector<WDot> a; for (auto d : dots) if (d.layer == index) { d.layer = n; a.push_back(d); } dots.insert(dots.end(), a.begin(), a.end()); }
        { std::vector<WSource> a; for (auto d : sources) if (d.layer == index) { d.layer = n; a.push_back(d); } sources.insert(sources.end(), a.begin(), a.end()); }
        { std::vector<WGate> a; for (auto d : gates) if (d.layer == index) { d.layer = n; a.push_back(d); } gates.insert(gates.end(), a.begin(), a.end()); }
        { std::vector<WLink> a; for (auto d : links) if (d.a == index && d.b == index) { d.a = n; d.b = n; a.push_back(d); } links.insert(links.end(), a.begin(), a.end()); }
        { std::vector<std::pair<int64_t, uint8_t>> a; for (auto& kv : modes) if ((int)(kv.first / 16777216) == index) a.push_back({(int64_t)n * 16777216 + kv.first % 16777216, kv.second}); for (auto& p : a) modes[p.first] = p.second; }
        while ((int)settings.floors.size() <= n) settings.floors.push_back(settings.floors.back()); settings.floors[n] = settings.floors[index];
    }
    void clearAll() { for (int z = 0; z < layers; z++) clearFloor(z); modes.clear(); walls.assign(layers, std::set<int>()); }
    void makeNew() { while (layers > 1) removeFloor(layers - 1); clearAll(); settings = Settings(); bangs.clear(); pending.clear(); }
    void reset() { bangs.clear(); tick = 0; offs.clear(); pending.clear(); lastHits.clear(); lastTrails.clear(); srcTurn.clear(); portalTurn.clear(); gateCount.clear(); modLast.clear(); togs.clear(); ltogs.clear(); dotFlash.assign(dots.size(), 255); }
    EditSnap snapshot() const { return {layers, strokes, dots, sources, links, gates, modes, walls}; }
    void restore(const EditSnap& e) { bool same = e.layers == layers; layers = e.layers; strokes = e.strokes; dots = e.dots; sources = e.sources; links = e.links; gates = e.gates; modes = e.modes; walls = e.walls;
        if (!same) bangs.erase(std::remove_if(bangs.begin(), bangs.end(), [&](const Bang& b) { return b.layer >= layers; }), bangs.end());
        pending.erase(std::remove_if(pending.begin(), pending.end(), [&](int p) { return p >= (int)sources.size(); }), pending.end()); rebuild(); }

    // ---- building
    Bang newBang(int layer, int edge, int dir, double s) {
        nextBangId++; Bang b; b.id = nextBangId; b.layer = layer; b.edge = edge; b.dir = dir; b.s = s; b.fresh = true; b.age = 0; b.bounces = 0;
        b.home = graphs[layer].edges[edge].point(s); b.homeLayer = layer; b.visits[layer * 1000000 + edge] = 1; b.lastNew = tick; return b;
    }
    Spot spotAt(int z, WP p) const {
        const WGraph& g = graphs[z]; Near h = g.nearest(p, hitRadius); if (!h.ok) return Spot();
        const WEdge& e = g.edges[h.edge]; if (h.s < 1.2) return Spot{1, e.a, 0}; if (h.s > e.len - 1.2) return Spot{1, e.b, 0}; return Spot{2, h.edge, h.s};
    }
    void rebuild() {
        struct Carried { int layer; WP p, h; Bang g; }; std::vector<Carried> carried;
        for (const Bang& g : bangs) if (g.layer < (int)graphs.size() && g.edge < (int)graphs[g.layer].edges.size()) { const WEdge& e = graphs[g.layer].edges[g.edge]; carried.push_back({g.layer, e.point(g.s), e.tangent(g.s, g.dir), g}); }
        std::vector<WGraph> newGraphs; std::vector<std::vector<std::pair<int, int>>> anchorNode;
        for (int z = 0; z < layers; z++) { std::vector<WP> anchors; std::vector<int> owners; for (size_t li = 0; li < links.size(); li++) if (links[li].a == z || links[li].b == z) { anchors.push_back(links[li].p); owners.push_back((int)li); }
            BuildResult r = buildGraph(strokes[z], anchors); newGraphs.push_back(r.graph); std::vector<std::pair<int, int>> an; for (size_t k = 0; k < owners.size(); k++) an.push_back({owners[k], r.anchorNodes[k]}); anchorNode.push_back(an); }
        graphs = newGraphs; nodeLinks.assign(layers, {});
        std::map<int, std::map<int, int>> perLink; for (int z = 0; z < layers; z++) for (auto& a : anchorNode[z]) if (a.second >= 0) perLink[a.first][z] = a.second;
        for (size_t li = 0; li < links.size(); li++) { const WLink& l = links[li]; if (isWalled(l.a, l.p) || isWalled(l.b, l.p)) continue;
            auto it = perLink.find((int)li); if (it == perLink.end()) continue; auto ia = it->second.find(l.a), ib = it->second.find(l.b); if (ia == it->second.end() || ib == it->second.end()) continue;
            nodeLinks[l.a][ia->second].push_back({l.b, ib->second}); nodeLinks[l.b][ib->second].push_back({l.a, ia->second}); }
        srcSpot.clear(); for (const auto& s : sources) srcSpot.push_back(s.layer < layers ? spotAt(s.layer, s.p) : Spot());
        dotSpots.clear(); for (const auto& d : dots) { std::vector<Spot> sp; if (d.layer < layers) { const WGraph& g = graphs[d.layer]; for (const Near& h : g.nearbyEdges(d.p, hitRadius)) { const WEdge& e = g.edges[h.edge];
                if (h.s < 1.2) sp.push_back({1, e.a, 0}); else if (h.s > e.len - 1.2) sp.push_back({1, e.b, 0}); else sp.push_back({2, h.edge, h.s}); } } dotSpots.push_back(sp); }
        edgeGates.assign(layers, {}); nodeGates.assign(layers, {}); gateSpots.assign(gates.size(), {});
        for (size_t i = 0; i < gates.size(); i++) { const WGate& gt = gates[i]; if (gt.layer >= layers) continue; const WGraph& g = graphs[gt.layer];
            for (const Near& h : g.nearbyEdges(gt.p, hitRadius)) { const WEdge& e = g.edges[h.edge]; auto addNode = [&](int nd) { gateSpots[i].push_back({1, nd, 0}); auto& v = nodeGates[gt.layer][nd]; if (std::find(v.begin(), v.end(), (int)i) == v.end()) v.push_back((int)i); };
                if (h.s < 1.2) addNode(e.a); else if (h.s > e.len - 1.2) addNode(e.b); else { gateSpots[i].push_back({2, h.edge, h.s}); edgeGates[gt.layer][h.edge].push_back({h.s, (int)i}); } } }
        buildWalls();
        dotActive.clear(); for (auto& s : dotSpots) dotActive.push_back(!s.empty());
        edgeDots.assign(layers, {}); nodeDot.assign(layers, {});
        for (size_t i = 0; i < dots.size(); i++) { if (dots[i].layer >= layers) continue; for (const Spot& sp : dotSpots[i]) { if (sp.kind == 1) { auto& v = nodeDot[dots[i].layer][sp.a]; if (std::find(v.begin(), v.end(), (int)i) == v.end()) v.push_back((int)i); } else if (sp.kind == 2) edgeDots[dots[i].layer][sp.a].push_back({sp.s, (int)i}); } }
        if (dotFlash.size() != dots.size()) dotFlash.assign(dots.size(), 255);
        bangs.clear();
        for (const Carried& c : carried) { if (c.layer >= layers) continue; Near h = graphs[c.layer].nearest(c.p, 3); if (!h.ok) continue; const WEdge& e = graphs[c.layer].edges[h.edge]; WP t = e.tangent(h.s, 1);
            Bang g = c.g; g.layer = c.layer; g.edge = h.edge; g.s = h.s; g.dir = (t.x * c.h.x + t.y * c.h.y) >= 0 ? 1 : -1; bangs.push_back(g); }
        pending.erase(std::remove_if(pending.begin(), pending.end(), [&](int p) { return p >= (int)sources.size(); }), pending.end()); gridVersion++;
    }

    // ---- pitch
    const FloorSettings& fs(int z) const { return settings.floors[std::max(0, std::min((int)settings.floors.size() - 1, z))]; }
    KeyScale keyForFloor(int z) const { return z == 0 ? KeyScale{settings.root, settings.scale} : companionKey(settings.root, settings.scale, fs(z).related); }
    int noteForDot(int i, int shift = 0, int oct = 0) const {
        const WDot& d = dots[i]; int z = d.layer; const FloorSettings& f = fs(z); const int n = 20;
        int h = std::max(0, std::min(n - 1, (int)(long)std::trunc((1 - d.p.y / WH) * n))), a = std::max(0, std::min(n - 1, (int)std::trunc(d.p.x / WW * n))); int deg;
        switch (f.map) { case 1: deg = a; break; case 2: deg = h + a; break; default: deg = h; }
        KeyScale k = keyForFloor(z); const auto& sc = scales()[std::max(0, std::min((int)scales().size() - 1, k.scale))].steps; int n2 = (int)sc.size(), d2 = deg + shift;
        int octUp = (int)std::floor((double)d2 / (double)n2), idx = ((d2 % n2) + n2) % n2; int m = (f.octave + 1) * 12 + k.root + (octUp + oct) * 12 + sc[idx];
        while (m > 120) m -= 12; while (m < 0) m += 12; return m;
    }
    std::vector<int> notesForDot(int i, int shift = 0, int oct = 0) const {
        int root = noteForDot(i, shift, oct), kind = dots[i].chord; if (kind <= 0) return {root};
        const auto& steps = scales()[std::max(0, std::min((int)scales().size() - 1, settings.scale))].steps; int n = (int)steps.size();
        int rel = root - settings.root; int octave = (int)std::floor((double)rel / 12.0), pc = ((rel % 12) + 12) % 12; int d = 0; for (int j = 0; j < n; j++) if (std::abs(steps[j] - pc) < std::abs(steps[d] - pc)) d = j;
        static const std::vector<std::vector<int>> pat0 = {{0}, {0, 2, 4}, {0, 2, 4, 6}, {0, 1, 4}, {0, 3, 4}, {0, 4}}; std::vector<int> pattern = kind >= 6 ? std::vector<int>{0, n} : pat0[kind];
        std::vector<int> out; for (int off : pattern) { int dd = d + off; int up = (int)std::floor((double)dd / (double)n); int m = settings.root + (octave + up) * 12 + steps[((dd % n) + n) % n]; while (m > 127) m -= 12; while (m < 0) m += 12; out.push_back(m); } return out;
    }
    uint8_t channelForDot(int i) const { return (uint8_t)std::max(0, std::min(15, fs(dots[i].layer).channel)); }

    // ---- the rules
    static double turnAngle(WP h, WP t) { return std::atan2(h.x * t.y - h.y * t.x, h.x * t.x + h.y * t.y); }
    struct Step { int layer, edge, dir; };
    bool drop(int tl, int tn, Step& out) {
        const WGraph& G = graphs[tl]; const WNode& n = G.nodes[tn]; std::vector<Inc> open; for (const Inc& i : n.inc) if (!wallBlocked(tl, i.e, i.atA)) open.push_back(i);
        if (open.empty()) return false; int64_t key = posKey(tl, n.p);
        auto ang = [&](const Inc& i) { WP v = G.edges[i.e].tangentOut(i.atA); return std::atan2(v.y, v.x); };
        std::stable_sort(open.begin(), open.end(), [&](const Inc& a, const Inc& b) { return ang(a) < ang(b); });
        const Inc& c = open[(size_t)(togs[key]) % open.size()]; togs[key] += 1; haveLanded = true; landedLayer = tl; landedNode = tn; out = {tl, c.e, c.atA ? 1 : -1}; return true;
    }
    bool nextStep(int layer, int node, int e, bool atA, const std::map<int, int>& visits, bool escape, Step& out) {
        const WGraph& G = graphs[layer]; const WNode& n = G.nodes[node]; int64_t key = posKey(layer, n.p);
        std::vector<std::pair<int, int>> shafts; { auto it = nodeLinks[layer].find(node); if (it != nodeLinks[layer].end()) shafts = it->second; }
        if (escape && !shafts.empty()) return drop(shafts[0].first, shafts[0].second, out);
        if (!shafts.empty()) { int k = ltogs[key] % (1 + (int)shafts.size()); ltogs[key] += 1; if (k > 0) return drop(shafts[k - 1].first, shafts[k - 1].second, out); }
        std::vector<Inc> outs0; for (const Inc& i : n.inc) if (!(i.e == e && i.atA == atA)) outs0.push_back(i);
        std::vector<Inc> outs; for (const Inc& i : outs0) if (!wallBlocked(layer, i.e, i.atA)) outs.push_back(i);
        if (outs.empty()) { if (!outs0.empty() || (shafts.empty() && touchesWall(layer, n.p))) wallBounce = true; if (!shafts.empty()) return drop(shafts[0].first, shafts[0].second, out); return false; }
        WP h = G.edges[e].tangentOut(atA) * -1;
        struct O { Inc inc; double turn; WP t; }; std::vector<O> os; for (const Inc& o : outs) { WP t = G.edges[o.e].tangentOut(o.atA); os.push_back({o, turnAngle(h, t), t}); }
        std::stable_sort(os.begin(), os.end(), [](const O& a, const O& b) { return a.turn < b.turn; });
        int straightI = -1; for (int i = 0; i < (int)os.size(); i++) if (std::fabs(os[i].turn) < 0.61 && (straightI < 0 || std::fabs(os[i].turn) < std::fabs(os[straightI].turn))) straightI = i;
        std::vector<int> ways; for (int i = 0; i < (int)os.size(); i++) ways.push_back(i); std::vector<int> notBack; for (int i : ways) if (std::fabs(os[i].turn) <= 2.62) notBack.push_back(i); if (!notBack.empty()) ways = notBack;
        int md = 0; { auto it = modes.find(key); if (it != modes.end()) md = it->second; } int t = togs.count(key) ? togs[key] : 0;
        auto inTurn = [&]() { std::vector<int> seq = ways; if (ways.size() > 2) { for (int i = (int)ways.size() - 2; i >= 1; i--) seq.push_back(ways[i]); } togs[key] += 1; return seq[(size_t)t % seq.size()]; };
        int pick;
        if (escape && ways.size() == 1) return false;
        if (ways.size() == 1) pick = ways[0];
        else if (escape) { auto used = [&](int i) { auto it = visits.find(layer * 1000000 + os[i].inc.e); return it == visits.end() ? 0 : it->second; };
            int least = used(ways[0]); for (int i : ways) least = std::min(least, used(i)); std::vector<int> cands; for (int i : ways) if (used(i) == least) cands.push_back(i); togs[key] += 1; pick = cands[(size_t)t % cands.size()]; }
        else { if (md == 1) { if (straightI >= 0 && std::find(ways.begin(), ways.end(), straightI) != ways.end()) pick = straightI; else pick = inTurn(); }
               else if (md == 2) { togs[key] += 1; pick = ways[(size_t)(rand.next() % (uint64_t)ways.size())]; } else pick = inTurn(); }
        const Inc& c = os[pick].inc; out = {layer, c.e, c.atA ? 1 : -1}; return true;
    }
    int patienceFrames(int layer) const { int bars = fs(layer).loopExit; return bars <= 0 ? INT32_MAX : bars * (int)std::round(4 * fpb); }
    bool exceeded(const Bang& g) const { int p = patienceFrames(g.layer); return p != INT32_MAX && tick - g.lastNew >= p; }
    void noteVisit(Bang& g, int layer, int edge) { int k = layer * 1000000 + edge; int c = g.visits.count(k) ? g.visits[k] : 0; g.visits[k] = c + 1; if (c == 0) g.lastNew = tick; }
    bool gateClosed(int i, int t) const { const WGate& g = gates[i]; if (g.mode != 2) return true; int period = std::max(2, (int)std::round(g.beats * fpb)); return (t % period) >= period / 2; }
    enum Outcome { O_PASS, O_DIE, O_BOUNCE, O_HOLD, O_MOVED };
    bool portalJump(int gi, Bang& g) {
        std::vector<int> others; for (int i = 0; i < (int)gates.size(); i++) if (i != gi && gates[i].mode == 9 && i < (int)gateSpots.size() && !gateSpots[i].empty() && gates[i].layer < layers) others.push_back(i);
        if (others.empty()) return false; int k = portalTurn.count(gi) ? portalTurn[gi] : 0; portalTurn[gi] = k + 1; int ti = others[(size_t)k % others.size()]; Spot spot = gateSpots[ti][0]; int tl = gates[ti].layer;
        if (spot.kind == 2) { g.layer = tl; g.edge = spot.a; g.s = spot.s; }
        else if (spot.kind == 1) { Step next; if (!drop(tl, spot.a, next)) return false; g.layer = next.layer; g.edge = next.edge; g.dir = next.dir; g.s = g.dir > 0 ? 0 : graphs[next.layer].edges[next.edge].len; }
        else return false;
        return true;
    }
    Outcome gateOutcome(int gi, Bang& g) {
        WGate gt = gi < (int)gates.size() ? gates[gi] : wallGates[gi - gates.size()];
        auto count = [&]() { int c = (gateCount.count(gi) ? gateCount[gi] : 0) + 1; gateCount[gi] = c; return c; };
        switch (gt.mode) {
            case 0: return O_DIE; case 1: return O_BOUNCE; case 2: return gateClosed(gi, tick) ? O_DIE : O_PASS;
            case 3: g.holdUntil = tick + std::max(1, (int)std::round(gt.beats * fpb)); return O_HOLD;
            case 4: return rand.unit() < gt.beats ? O_PASS : O_DIE;
            case 5: return count() % std::max(1, (int)gt.beats) == 0 ? O_PASS : O_DIE;
            case 6: { int period = std::max(1, (int)std::round(gt.beats * fpb)); if (tick % period == 0) return O_PASS; g.holdUntil = tick + (period - tick % period); return O_HOLD; }
            case 7: if (std::fabs(gt.beats) >= 100) g.oct = std::max(-4, std::min(4, g.oct + (gt.beats > 0 ? 1 : -1))); else g.shift = std::max(-24, std::min(24, g.shift + (int)gt.beats)); return O_PASS;
            case 8: g.vel = std::max(-90, std::min(90, g.vel + (int)gt.beats)); return O_PASS;
            case 9: return portalJump(gi, g) ? O_MOVED : O_PASS;
            case 10: return count() <= (int)gt.beats ? O_PASS : O_DIE;
            case 11: return count() % 2 == 1 ? O_PASS : O_DIE;
            default: return O_PASS;
        }
    }
    void passDots(int layer, int e, double s0, double s1, double consumed, double total, HitTag tag, std::vector<Hit>& hits) {
        auto it = edgeDots[layer].find(e); if (it == edgeDots[layer].end()) return; double lo = std::min(s0, s1), hi = std::max(s0, s1);
        for (auto& d : it->second) { bool in = s1 >= s0 ? (d.first > lo && d.first <= hi) : (d.first >= lo && d.first < hi); if (!in) continue;
            Hit h; h.dot = d.second; h.phi = std::min(1.0, (consumed + std::fabs(d.first - s0)) / std::max(1e-9, total)); h.shift = tag.shift; h.oct = tag.oct; h.vel = tag.vel; hits.push_back(h); }
    }
    void trailAppend(int layer, int edge, double s0, double s1, std::vector<TrailPoint>& trail) {
        const WEdge& e = graphs[layer].edges[edge]; double lo = std::min(s0, s1), hi = std::max(s0, s1); std::vector<TrailPoint> mids;
        if (e.pts.size() > 2) for (size_t i = 1; i + 1 < e.pts.size(); i++) if (e.cum[i] > lo + 1e-9 && e.cum[i] < hi - 1e-9) mids.push_back({e.pts[i], layer, false});
        if (s1 < s0) std::reverse(mids.begin(), mids.end()); trail.insert(trail.end(), mids.begin(), mids.end()); trail.push_back({e.point(s1), layer, false});
    }
    bool advance(Bang& g, std::vector<Hit>& hits, std::vector<TrailPoint>& trail) {
        trail.clear(); trail.push_back({graphs[g.layer].edges[g.edge].point(g.s), g.layer, false});
        if (g.holdUntil > tick) return true;
        double total = WGRID * ladder[std::max(0, std::min(7, fs(g.layer).travel))] / std::max(1.0, fpb), remaining = total; bool resumeAtNode = g.heldAtNode; g.heldAtNode = false; int guardN = 0;
        auto tagOf = [&](const Bang& b) { return HitTag{b.shift, b.oct, b.vel}; };
        while ((remaining > 1e-9 || resumeAtNode) && guardN < 80) {
            guardN++; const WGraph& G = graphs[g.layer]; const WEdge& e = G.edges[g.edge]; int node = -1; double phiHere = 0;
            if (resumeAtNode) { resumeAtNode = false; node = g.dir > 0 ? e.b : e.a; phiHere = std::min(1.0, (total - remaining) / std::max(1e-9, total)); }
            else {
                double consumed = total - remaining, toEnd = g.dir > 0 ? e.len - g.s : g.s; double reach = remaining < toEnd ? g.s + (double)g.dir * remaining : (g.dir > 0 ? e.len : 0);
                auto eg = edgeGates[g.layer].find(g.edge);
                if (eg != edgeGates[g.layer].end()) {
                    bool have = false; std::pair<double, int> hit{0, 0};
                    for (auto& c : eg->second) { bool inRange;
                        if (c.second >= (int)gates.size()) { bool toward = wallGates[c.second - gates.size()].beats > 0.5 ? g.dir > 0 : g.dir < 0; inRange = toward && (g.dir > 0 ? (c.first >= g.s - 1e-3 && c.first <= reach + 1e-9) : (c.first <= g.s + 1e-3 && c.first >= reach - 1e-9)); }
                        else inRange = g.dir > 0 ? (c.first > g.s && c.first <= reach) : (c.first < g.s && c.first >= reach);
                        if (inRange && (!have || std::fabs(c.first - g.s) < std::fabs(hit.first - g.s))) { hit = c; have = true; } }
                    if (have) {
                        passDots(g.layer, g.edge, g.s, hit.first, consumed, total, tagOf(g), hits); trailAppend(g.layer, g.edge, g.s, hit.first, trail); remaining -= std::fabs(hit.first - g.s); g.s = hit.first;
                        switch (gateOutcome(hit.second, g)) {
                            case O_DIE: return false;
                            case O_BOUNCE: if (exceeded(g)) return false; g.dir = -g.dir; noteVisit(g, g.layer, g.edge); break;
                            case O_HOLD: return true;
                            case O_MOVED: trail.push_back({graphs[g.layer].edges[g.edge].point(g.s), g.layer, true}); noteVisit(g, g.layer, g.edge); break;
                            case O_PASS: break; }
                        continue; } }
                if (remaining < toEnd) { double s1 = g.s + (double)g.dir * remaining; passDots(g.layer, g.edge, g.s, s1, consumed, total, tagOf(g), hits); trailAppend(g.layer, g.edge, g.s, s1, trail); g.s = s1; remaining = 0; continue; }
                double s1 = g.dir > 0 ? e.len : 0; passDots(g.layer, g.edge, g.s, s1, consumed, total, tagOf(g), hits); trailAppend(g.layer, g.edge, g.s, s1, trail);
                remaining -= toEnd; phiHere = std::min(1.0, (total - remaining) / std::max(1e-9, total)); node = g.dir > 0 ? e.b : e.a;
                { auto nd = nodeDot[g.layer].find(node); if (nd != nodeDot[g.layer].end()) for (int d : nd->second) { Hit h; h.dot = d; h.phi = phiHere; h.shift = g.shift; h.oct = g.oct; h.vel = g.vel; hits.push_back(h); } }
                auto ng = nodeGates[g.layer].find(node);
                if (ng != nodeGates[g.layer].end()) { bool restart = false; std::vector<int> gl = ng->second;
                    for (int gi : gl) { Outcome o = gateOutcome(gi, g); if (o == O_PASS) continue;
                        switch (o) {
                            case O_DIE: return false;
                            case O_BOUNCE: g.s = s1; if (exceeded(g)) return false; g.dir = -g.dir; noteVisit(g, g.layer, g.edge); restart = true; break;
                            case O_HOLD: g.s = s1; g.heldAtNode = true; return true;
                            case O_MOVED: trail.push_back({graphs[g.layer].edges[g.edge].point(g.s), g.layer, true}); noteVisit(g, g.layer, g.edge); restart = true; break;
                            default: break; }
                        if (restart) break; }
                    if (restart) continue; }
            }
            haveLanded = false; bool esc = exceeded(g); Step next; bool ok = nextStep(g.layer, node, g.edge, g.dir < 0, g.visits, esc, next);
            if (!ok) {
                if (wallBounce) { wallBounce = false; g.s = g.dir > 0 ? graphs[g.layer].edges[g.edge].len : 0; if (exceeded(g)) return false; g.dir = -g.dir; noteVisit(g, g.layer, g.edge); continue; }
                return false; }
            if (esc) g.lastNew = tick;
            if (haveLanded) { auto nd = nodeDot[landedLayer].find(landedNode); if (nd != nodeDot[landedLayer].end()) for (int d : nd->second) { Hit h; h.dot = d; h.phi = phiHere; h.shift = g.shift; h.oct = g.oct; h.vel = g.vel; hits.push_back(h); } }
            bool changedFloor = next.layer != g.layer; g.layer = next.layer; g.edge = next.edge; g.dir = next.dir; g.s = g.dir > 0 ? 0 : graphs[g.layer].edges[g.edge].len; noteVisit(g, g.layer, g.edge);
            if (changedFloor) trail.push_back({graphs[g.layer].edges[g.edge].point(g.s), g.layer, false});
        }
        return true;
    }
    WP positionOf(const Bang& g, bool* ok = nullptr) const { if (g.layer >= (int)graphs.size() || g.edge >= (int)graphs[g.layer].edges.size()) { if (ok) *ok = false; return WP(); } if (ok) *ok = true; return graphs[g.layer].edges[g.edge].point(g.s); }
    double homeDistance(const Bang& g) const { bool ok; WP p = positionOf(g, &ok); if (!ok) return 0; return std::min(1.0, pdist(p, g.home) / 400 + 0.2 * std::abs(g.layer - g.homeLayer)); }
    bool modMessage(const FloorSettings& f, double v, uint8_t* bytes, int& value) const {
        double x = std::vector<double>{0.25, 0.5, 0.75, 1.0}[std::max(0, std::min(3, f.modDepth))] * std::max(0.0, std::min(1.0, v)); uint8_t ch = (uint8_t)std::max(0, std::min(15, f.channel));
        auto cc = [&](uint8_t n, bool centred) { int val = centred ? (int)std::round(64 + (f.modAway == 0 ? -63 : 63) * x) : (int)std::round(f.modAway == 0 ? 127 * (1 - x) : 127 * x); bytes[0] = 0xB0 | ch; bytes[1] = n; bytes[2] = (uint8_t)std::max(0, std::min(127, val)); value = val; return true; };
        switch (f.modTarget) {
            case 2: return cc(74, false); case 3: return cc(7, false); case 4: return cc(11, false); case 5: return cc(1, false); case 6: return cc(10, true);
            case 7: { int val = (int)std::round(8192 + (f.modAway == 0 ? -8191 : 8191) * x); bytes[0] = 0xE0 | ch; bytes[1] = (uint8_t)(val & 127); bytes[2] = (uint8_t)((val >> 7) & 127); value = val; return true; }
            case 8: { int val = (int)std::round(f.modAway == 0 ? 127 * (1 - x) : 127 * x); bytes[0] = 0xD0 | ch; bytes[1] = (uint8_t)std::max(0, std::min(127, val)); bytes[2] = 0; value = val; return true; }
            default: return false; }
    }
    uint8_t velocityForDot(int d, const Hit& h) const {
        const FloorSettings& f = fs(dots[d].layer); double v = 100.0;
        if (f.modVel) { double x = std::vector<double>{0.25, 0.5, 0.75, 1.0}[std::max(0, std::min(3, f.modDepth))] * h.v; v = f.modAway == 0 ? 112 - 97 * x : 25 + 97 * x; }
        return (uint8_t)std::max(1, std::min(127, (int)std::round(v) + h.vel));
    }

    // ---- one frame: returns the same bytes as the Swift engine
    std::vector<uint8_t> step() {
        std::vector<uint8_t> head, notesOut;
        for (auto& f : dotFlash) if (f < 255) f++;
        std::vector<Off> keep; for (const Off& o : offs) { if (o.due <= tick) { head.insert(head.end(), {0xF9, o.sub, 0, (uint8_t)(0x80 | o.ch), o.note, 0}); } else keep.push_back(o); } offs = keep;
        std::vector<Hit> hits; std::vector<int> pend = pending; int nowTick = tick; double perBeat = fpb;
        auto due = [&](int i, const WSource& s) { if (std::find(pend.begin(), pend.end(), i) != pend.end()) return true; if (s.beats > 0) return nowTick % std::max(1, (int)std::round(s.beats * perBeat)) == 0; return s.beats == -1 && nowTick == 0; };
        for (size_t i = 0; i < sources.size(); i++) { const WSource s = sources[i];
            if (!((int)i < (int)srcSpot.size() && s.layer < layers && due((int)i, s) && !isWalled(s.layer, s.p))) continue;
            if (bangs.size() >= 96) break;
            int64_t pk = posKey(s.layer, s.p); int turn = srcTurn.count(pk) ? srcTurn[pk] : 0; srcTurn[pk] = turn + 1; const Spot& sp = srcSpot[i];
            if (sp.kind == 1) { int n = sp.a; auto nd = nodeDot[s.layer].find(n); if (nd != nodeDot[s.layer].end()) for (int d : nd->second) { Hit h; h.dot = d; h.phi = 0; hits.push_back(h); }
                const WGraph& G = graphs[s.layer]; std::vector<Inc> ways; for (const Inc& c : G.nodes[n].inc) if (!wallBlocked(s.layer, c.e, c.atA)) ways.push_back(c);
                std::stable_sort(ways.begin(), ways.end(), [&](const Inc& a, const Inc& b) { WP ta = G.edges[a.e].tangentOut(a.atA), tb = G.edges[b.e].tangentOut(b.atA); return std::atan2(ta.y, ta.x) < std::atan2(tb.y, tb.x); });
                if (!ways.empty()) { const Inc& c = ways[(size_t)turn % ways.size()]; bangs.push_back(newBang(s.layer, c.e, c.atA ? 1 : -1, c.atA ? 0 : G.edges[c.e].len)); } }
            else if (sp.kind == 2) { if (isWalled(s.layer, graphs[s.layer].edges[sp.a].point(sp.s))) continue; bangs.push_back(newBang(s.layer, sp.a, turn % 2 == 0 ? 1 : -1, sp.s)); }
        }
        pending.clear();
        std::vector<Bang> next; std::map<int, std::vector<TrailPoint>> trails; std::vector<Bang> cur = bangs;
        for (Bang g : cur) {
            if (g.fresh) { g.fresh = false; trails[g.id] = {{graphs[g.layer].edges[g.edge].point(g.s), g.layer, false}}; }
            else { g.age++; if (g.age > maxAge) continue; std::vector<TrailPoint> trail; size_t first = hits.size(); bool alive = advance(g, hits, trail); double v = homeDistance(g); for (size_t k = first; k < hits.size(); k++) hits[k].v = v; if (!alive) continue; trails[g.id] = trail; }
            next.push_back(g);
        }
        bangs = next; lastTrails = trails;
        std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.phi < b.phi; });
        struct Cand { Hit h; int d; int floor; std::vector<int> notes; uint8_t vel; }; std::vector<Cand> cands; std::set<int> sounded;
        for (const Hit& h : hits) if (sounded.insert(h.dot).second && h.dot < (int)dots.size()) cands.push_back({h, h.dot, dots[h.dot].layer, notesForDot(h.dot, h.shift, h.oct), velocityForDot(h.dot, h)});
        std::vector<Cand> kept; std::set<int> floorsHit; for (auto& c : cands) floorsHit.insert(c.floor);
        for (int z : floorsHit) { std::vector<Cand> mine; for (auto& c : cands) if (c.floor == z) mine.push_back(c); int limit = fs(z).voices;
            if (limit > 0) { int budget = limit; std::vector<Cand> take; std::vector<Cand> sorted = mine;
                std::stable_sort(sorted.begin(), sorted.end(), [](const Cand& a, const Cand& b) { if (a.vel != b.vel) return a.vel > b.vel; return -a.h.phi > -b.h.phi; });
                for (Cand c : sorted) { if (budget <= 0) break; if ((int)c.notes.size() > budget) c.notes.resize(budget); budget -= (int)c.notes.size(); take.push_back(c); } mine = take; }
            kept.insert(kept.end(), mine.begin(), mine.end()); }
        std::stable_sort(kept.begin(), kept.end(), [](const Cand& a, const Cand& b) { return a.h.phi < b.h.phi; });
        lastHits.clear(); std::set<int> ccFloors;
        for (const Cand& c : kept) {
            int d = c.d, z = c.floor; uint8_t ch = channelForDot(d); uint8_t sub = (uint8_t)std::max(0, std::min(127, (int)std::round(c.h.phi * 127)));
            notesOut.insert(notesOut.end(), {0xF9, sub, 0});
            if (fs(z).modTarget >= 2 && ccFloors.insert(z).second) { double sum = 0; int cnt = 0; for (auto& k : kept) if (k.floor == z && std::fabs(k.h.phi - c.h.phi) < 0.0001) { sum += k.h.v; cnt++; }
                uint8_t mb[3]; int mv; if (modMessage(fs(z), sum / cnt, mb, mv)) notesOut.insert(notesOut.end(), {mb[0], mb[1], mb[2]}); }
            for (int m : c.notes) { uint8_t n = (uint8_t)std::max(0, std::min(127, m));
                bool has = false; for (auto& o : offs) if (o.note == n && o.ch == ch) { has = true; break; }
                if (has) { notesOut.insert(notesOut.end(), {(uint8_t)(0x80 | ch), n, 0}); offs.erase(std::remove_if(offs.begin(), offs.end(), [&](const Off& o) { return o.note == n && o.ch == ch; }), offs.end()); }
                int limit = fs(z).voices;
                while (limit > 0) { int cnt = 0; int oldest = -1; for (size_t i = 0; i < offs.size(); i++) if (offs[i].floor == z) { cnt++; if (oldest < 0) oldest = (int)i; } if (cnt < limit || oldest < 0) break;
                    notesOut.insert(notesOut.end(), {(uint8_t)(0x80 | offs[oldest].ch), offs[oldest].note, 0}); offs.erase(offs.begin() + oldest); }
                notesOut.insert(notesOut.end(), {(uint8_t)(0x90 | ch), n, c.vel}); offs.push_back({tick + std::max(1, fs(z).gate), n, ch, sub, z}); }
            if (d < (int)dotFlash.size()) dotFlash[d] = 0; lastHits.push_back({d, c.h.phi});
        }
        tick++; head.insert(head.end(), notesOut.begin(), notesOut.end()); return head;
    }
};

}  // namespace wv
