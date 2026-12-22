// Tile patterns, straight-line routes, freehand smoothing and wall copy/paste: ported from WeaveGeo.swift (WeavePattern) and WeaveView.swift (gridRoute, smooth) + WeaveCore.swift (fill, copyWalls, pasteWalls).
#pragma once
#include "weave.hpp"

namespace wv {

enum Pattern { P_BRICK, P_STACK, P_DIAMOND, P_CHEVRON, P_HERRING, P_BASKET, P_HEXAGON, P_PICKET, P_TRIANGLE, P_FAN, P_OGEE, P_WAVE, P_ARABESQUE, P_PENNY, N_PATTERN };
inline const char* patternName(int p) { static const char* n[N_PATTERN] = {"Brick", "Stack", "Diamond", "Chevron", "Herring", "Basket", "Hexagon", "Picket", "Triangle", "Fan", "Ogee", "Wave", "Arabesque", "Penny"}; return n[p]; }
constexpr double BASE_TILE = 20.0;

struct Rect4 { double x0, y0, x1, y1; };
inline Rect4 snappedRect(int p, double x0, double y0, double x1, double y1, double T) {
    static const double su[N_PATTERN][2] = {{2, 1}, {2, 2}, {2, 2}, {2, 1}, {2, 2}, {2, 2}, {2, 3}, {2, 5}, {2, 2}, {2, 1}, {2, 2}, {2, 2}, {3, 3}, {2, 2}};
    static const double ex[N_PATTERN][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 1}, {0, 0}, {0, 0}, {0, 1}, {0, 1}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}};
    double u = T / 2, sx = su[p][0] * u, sy = su[p][1] * u, exx = ex[p][0] * u, exy = ex[p][1] * u;
    double w = std::max(sx + exx, std::floor((std::fabs(x1 - x0) - exx) / sx) * sx + exx), h = std::max(sy + exy, std::floor((std::fabs(y1 - y0) - exy) / sy) * sy + exy);
    double lx = std::min(x0, x1), ly = std::min(y0, y1); return {lx, ly, std::min(WW, lx + w), std::min(WH, ly + h)};
}
inline std::vector<std::vector<WP>> clipPoly(const std::vector<WP>& pl, double x0, double y0, double x1, double y1) {
    std::vector<std::vector<WP>> res; std::vector<WP> cur;
    for (size_t i = 0; i + 1 < pl.size(); i++) {
        WP a = pl[i], b = pl[i + 1]; double dx = b.x - a.x, dy = b.y - a.y, t0 = 0, t1 = 1; bool ok = true;
        double P[4] = {-dx, dx, -dy, dy}, Q[4] = {a.x - x0, x1 - a.x, a.y - y0, y1 - a.y};
        for (int k = 0; k < 4; k++) { double pp = P[k], qq = Q[k];
            if (std::fabs(pp) < 1e-12) { if (qq < 0) { ok = false; break; } }
            else { double r = qq / pp; if (pp < 0) { if (r > t1) { ok = false; break; } if (r > t0) t0 = r; } else { if (r < t0) { ok = false; break; } if (r < t1) t1 = r; } } }
        if (!ok || t1 <= t0) { if (cur.size() > 1) res.push_back(cur); cur.clear(); continue; }
        WP p0{a.x + t0 * dx, a.y + t0 * dy}, p1{a.x + t1 * dx, a.y + t1 * dy};
        if (cur.empty()) cur = {p0, p1}; else if (pdist(cur.back(), p0) < 1e-6) cur.push_back(p1); else { if (cur.size() > 1) res.push_back(cur); cur = {p0, p1}; }
        if (t1 < 1) { if (cur.size() > 1) res.push_back(cur); cur.clear(); }
    }
    if (cur.size() > 1) res.push_back(cur); return res;
}
inline std::vector<std::vector<WP>> patternLines(int p, double rx0, double ry0, double rx1, double ry1, double T) {
    Rect4 r = snappedRect(p, rx0, ry0, rx1, ry1, T); double x0 = r.x0, y0 = r.y0, x1 = r.x1, y1 = r.y1, u = T / 2, w = x1 - x0, h = y1 - y0;
    std::vector<std::vector<WP>> out; typedef std::vector<std::pair<double, double>> PL;
    auto add = [&](const PL& pts) { std::vector<WP> v; for (auto& q : pts) v.push_back({q.first, q.second}); out.push_back(v); };
    auto ringf = [&](double cx, double cy, double rad, int n) { PL pts; for (int k = 0; k <= n; k++) { double a = (double)k / n * 2 * M_PI; pts.push_back({cx + rad * std::cos(a), cy + rad * std::sin(a)}); } add(pts); };
    auto wavef = [&](bool horizontal, double c, double amp, double wl, double phase, double from, double to) { PL pts; double t = from; while (t <= to + 1e-9) { double d = amp * std::sin(2 * M_PI * (t - from) / wl + phase); pts.push_back(horizontal ? std::make_pair(t, c + d) : std::make_pair(c + d, t)); t += 1; } add(pts); };
    auto poly = [&](const PL& up, double ox, double oy) { PL pts; for (auto& q : up) pts.push_back({ox + q.first * u, oy + q.second * u}); add(pts); };
    int nx = (int)(w / u) + 3, ny = (int)(h / u) + 3;
    switch (p) {
        case P_STACK: { double x = 0; while (x <= w + 1e-6) { add({{x0 + x, y0}, {x0 + x, y1}}); x += 2 * u; } double y = 0; while (y <= h + 1e-6) { add({{x0, y0 + y}, {x1, y0 + y}}); y += 2 * u; } } break;
        case P_BRICK: { int row = 0; while ((double)row * u <= h + 1e-6) { double y = y0 + row * u; add({{x0, y}, {x1, y}}); double x = row % 2 == 0 ? 0.0 : u; while (x <= w + 1e-6) { add({{x0 + x, y}, {x0 + x, y + u}}); x += 2 * u; } row++; } } break;
        case P_DIAMOND: for (int j = -1; j <= ny / 2 + 1; j++) for (int i = -1; i <= nx / 2 + 1; i++) { double vx = x0 + i * 2 * u + (std::abs(j) % 2) * u, vy = y0 + j * 2 * u; add({{vx, vy}, {vx + u, vy + 2 * u}}); add({{vx, vy}, {vx - u, vy + 2 * u}}); } break;
        case P_CHEVRON: { int row = -1; while ((double)row * u <= h + u) { PL pts; int k = 0; while ((double)k * u <= w + 2 * u) { pts.push_back({x0 + k * u, y0 + row * u + (k % 2) * u}); k++; } add(pts); row++;
                double cx = 0; while (cx <= w + 1e-6) { add({{x0 + cx, y0 + (row - 1) * u}, {x0 + cx, y0 + (row - 1) * u + u}}); cx += 2 * u; } } } break;
        case P_HERRING: { int n = std::max(nx, ny) + 4; auto tr = [&](double x, double y) { return std::make_pair(x0 + (x + y) * u, y0 + (y - x) * u + n * u); };
            for (int i = -n; i <= n; i++) for (int j = -n; j <= n; j++) { double ox = i + 2 * j, oy = i - 2 * j;
                PL hr = {tr(ox, oy), tr(ox + 2, oy), tr(ox + 2, oy + 1), tr(ox, oy + 1), tr(ox, oy)}, vr = {tr(ox, oy + 1), tr(ox + 1, oy + 1), tr(ox + 1, oy + 3), tr(ox, oy + 3), tr(ox, oy + 1)};
                for (const PL* rc : {&hr, &vr}) { bool any = false; for (auto& q : *rc) if (q.first >= x0 - 2 * u && q.first <= x1 + 2 * u && q.second >= y0 - 2 * u && q.second <= y1 + 2 * u) any = true; if (any) add(*rc); } } } break;
        case P_BASKET: for (int j = 0; j <= (int)(h / (2 * u)); j++) for (int i = 0; i <= (int)(w / (2 * u)); i++) { double x = x0 + i * 2 * u, y = y0 + j * 2 * u;
                add({{x, y}, {x + 2 * u, y}, {x + 2 * u, y + 2 * u}, {x, y + 2 * u}, {x, y}}); if ((i + j) % 2 == 0) add({{x, y + u}, {x + 2 * u, y + u}}); else add({{x + u, y}, {x + u, y + 2 * u}}); } break;
        case P_HEXAGON: for (int j = -1; j <= ny / 3 + 1; j++) for (int i = -1; i <= nx / 2 + 1; i++) { double ox = x0 + i * 2 * u + (std::abs(j) % 2) * u, oy = y0 + j * 3 * u; poly({{1, 0}, {2, 1}, {2, 3}, {1, 4}, {0, 3}, {0, 1}, {1, 0}}, ox, oy); } break;
        case P_PICKET: for (int j = -1; j <= ny / 5 + 1; j++) for (int i = -1; i <= nx / 2 + 1; i++) { double ox = x0 + i * 2 * u + (std::abs(j) % 2) * u, oy = y0 + j * 5 * u; poly({{1, 0}, {2, 1}, {2, 5}, {1, 6}, {0, 5}, {0, 1}, {1, 0}}, ox, oy); } break;
        case P_TRIANGLE: for (int rr = -1; rr <= ny / 2 + 1; rr++) for (int i = -(rr / 2 + 2); i <= nx / 2 + 2; i++) { double px = x0 + i * 2 * u + rr * u, py = y0 + rr * 2 * u;
                add({{px, py}, {px + 2 * u, py}}); add({{px, py}, {px + u, py + 2 * u}}); add({{px + 2 * u, py}, {px + u, py + 2 * u}}); } break;
        case P_FAN: { int row = 0; while ((double)row * u <= h + 2 * u) { double cy = y0 + row * u + u; int i = -1; while ((double)i * 2 * u <= w + 2 * u) { double cx = x0 + i * 2 * u + u + (row % 2 == 1 ? u : 0);
                    PL pts; for (int k = 0; k <= 36; k++) { double a = M_PI + (double)k / 36 * M_PI; pts.push_back({cx + u * std::cos(a), cy + u * std::sin(a)}); } add(pts); i++; } row++; } } break;
        case P_OGEE: { int j = 0; while ((double)j * 2 * u <= h + 2 * u) { wavef(true, y0 + j * 2 * u, u, 4 * u, j % 2 == 0 ? 0 : M_PI, x0, x1); j++; } int i = 0; while ((double)i * 2 * u <= w + 2 * u) { wavef(false, x0 + i * 2 * u, u, 4 * u, i % 2 == 0 ? 0 : M_PI, y0, y1); i++; } } break;
        case P_WAVE: { int j = 0; while ((double)j * 2 * u <= h + 2 * u) { wavef(true, y0 + j * 2 * u, u, 4 * u, 0, x0, x1); j++; } } break;
        case P_ARABESQUE: for (int j = 0; j <= (int)(h / (3 * u)) + 1; j++) for (int i = 0; i <= (int)(w / (3 * u)) + 1; i++) ringf(x0 + i * 3 * u, y0 + j * 3 * u, 2 * u, 72); break;
        case P_PENNY: for (int j = 0; j <= (int)(h / (2 * u)) + 1; j++) for (int i = 0; i <= (int)(w / (2 * u)) + 1; i++) ringf(x0 + i * 2 * u, y0 + j * 2 * u, u, 48); break;
    }
    std::vector<std::vector<WP>> clipped; for (auto& pl : out) { auto c = clipPoly(pl, x0, y0, x1, y1); clipped.insert(clipped.end(), c.begin(), c.end()); }
    double g = WGRID; auto onGrid = [&](WP q) { return WP{std::round(q.x / g) * g, std::round(q.y / g) * g}; };
    for (auto& l : clipped) { if (l.empty()) continue; WP f = l.front(); if (pdist(f, onGrid(f)) < g * 0.5) l[0] = onGrid(f); WP e = l.back(); if (pdist(e, onGrid(e)) < g * 0.5) l.back() = onGrid(e); }
    return clipped;
}

// a straight run between two grid points, in horizontal, vertical and 45-degree steps
inline std::vector<WP> gridRoute(WP a, WP b) {
    double g = WGRID; int x = (int)std::round(a.x / g), y = (int)std::round(a.y / g), x1 = (int)std::round(b.x / g), y1 = (int)std::round(b.y / g);
    std::vector<WP> pts{{x * g, y * g}}; int n = 0;
    while ((x != x1 || y != y1) && n < 200) { int dx = x1 - x, dy = y1 - y, ax = std::abs(dx), ay = std::abs(dy); auto sg = [](int v) { return v > 0 ? 1 : (v < 0 ? -1 : 0); };
        if (ay * 2 < ax) x += sg(dx); else if (ax * 2 < ay) y += sg(dy); else { x += sg(dx); y += sg(dy); } pts.push_back({x * g, y * g}); n++; }
    std::vector<WP> out{pts[0]};
    for (size_t i = 1; i < std::max<size_t>(1, pts.size()); i++) { if (i == pts.size() - 1) { out.push_back(pts[i]); continue; } WP d1 = pts[i] - pts[i - 1], d2 = pts[i + 1] - pts[i]; if (std::fabs(d1.x - d2.x) > 1e-6 || std::fabs(d1.y - d2.y) > 1e-6) out.push_back(pts[i]); }
    return out;
}
// a freehand stroke made smooth: averaged, then thinned so points are at least 3 units apart
inline std::vector<WP> smoothStroke(const std::vector<WP>& raw) {
    std::vector<WP> p = raw;
    for (int k = 0; k < 3 && p.size() > 2; k++) { std::vector<WP> q{p[0]}; for (size_t i = 1; i + 1 < p.size(); i++) q.push_back({(p[i - 1].x + 2 * p[i].x + p[i + 1].x) / 4, (p[i - 1].y + 2 * p[i].y + p[i + 1].y) / 4}); q.push_back(p.back()); p = q; }
    std::vector<WP> out{p[0]}; for (size_t i = 1; i < p.size(); i++) if (pdist(out.back(), p[i]) >= 3) out.push_back(p[i]); if (!(out.back() == p.back())) out.push_back(p.back()); return out;
}

inline int fillPattern(Engine& e, int z, int pattern, double tile, double x0, double y0, double x1, double y1) {
    auto l = patternLines(pattern, std::min(x0, x1), std::min(y0, y1), std::max(x0, x1), std::max(y0, y1), tile); int n = 0;
    for (auto& s : l) { if (s.size() < 2) continue; for (auto& run : e.openRuns(z, s)) if (run.size() >= 2) { e.strokes[z].push_back(run); n++; } } return n;
}
inline WallClip copyWalls(const Engine& e, int z, WP a, WP b) {
    int x0 = (int)std::round(std::min(a.x, b.x) / WGRID), x1 = (int)std::round(std::max(a.x, b.x) / WGRID), y0 = (int)std::round(std::min(a.y, b.y) / WGRID), y1 = (int)std::round(std::max(a.y, b.y) / WGRID);
    WallClip c; c.w = std::max(0, x1 - x0); c.h = std::max(0, y1 - y0); if (c.w <= 0 || c.h <= 0 || z < 0 || z >= (int)e.walls.size()) return c;
    for (int cy = y0; cy < y1; cy++) for (int cx = x0; cx < x1; cx++) c.cells.push_back(cx >= 0 && cy >= 0 && cx < COLS && cy < ROWS && e.walls[z].count(cy * COLS + cx)); return c;
}
inline void pasteWalls(Engine& e, int z, const WallClip& c, WP p) {
    if (z < 0 || z >= e.layers || c.w <= 0 || c.h <= 0 || (int)c.cells.size() != c.w * c.h) return; while ((int)e.walls.size() < e.layers) e.walls.emplace_back();
    int ox = (int)std::round(p.x / WGRID), oy = (int)std::round(p.y / WGRID);
    for (int j = 0; j < c.h; j++) for (int i = 0; i < c.w; i++) { int cx = ox + i, cy = oy + j; if (cx < 0 || cy < 0 || cx >= COLS || cy >= ROWS) continue; int k = cy * COLS + cx; if (c.cells[j * c.w + i]) e.walls[z].insert(k); else e.walls[z].erase(k); }
}

}  // namespace wv
