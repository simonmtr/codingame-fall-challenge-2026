#pragma once
// Top-style planner: imitates the economy of the top ladder players (player20 and co., see topgames/):
// - single units, every unit free to step each turn (no stacks, few idle units),
// - spawn from every usable triangle, then clear its corners the next turn so it resets, walk back, recapture, spawn
//   again (a 3-5 turn cycle per triangle),
// - kills by surrounding instead of attacks.
// One-turn coordinate descent in the engine over one variable per unit (stay or a neighbour) and per usable triangle
// (no spawn or a corner), opponent idle, with a cycle-aware evaluation. Used as a bot (bots/top.cpp) and as an
// opponent model of the bot9 search (C).
#include "../sim/engine.h"
#include <random>

namespace topstyle {
struct Cfg {
    double wTri = 10, wUnit = 14, wHouse = 1.5, wCorner = 1.5, wBlocked = 4, wStack = 0, wRisk = 6, wOppTri = 10;
    int spawnEnd = 8;  // no spawns in the last spawnEnd turns
};

// p's view of g as player 0
inline Game asPlayer0(const Game &g, int p) {
    if (p == 0) return g;
    Game h = g;
    for (int v = 0; v < g.n; v++) {
        h.units[0][v] = g.units[1][v]; h.units[1][v] = g.units[0][v];
        h.rem[0][v] = g.rem[1][v]; h.rem[1][v] = g.rem[0][v];
    }
    swap(h.score[0], h.score[1]);
    for (auto &t : h.tri) {
        if (t.owner >= 0) t.owner = 1 - t.owner;
        if (t.initialOwner >= 0) t.initialOwner = 1 - t.initialOwner;
        swap(t.can[0], t.can[1]);
    }
    return h;
}

struct Planner {
    Cfg cfg;
    // returns player p's tasks for this turn (g: state at the start of the turn); evals: engine evaluations allowed
    // start: p's tasks to start the descent from (else stay / leave blocked corners); opp: predicted tasks of the
    // other player (else idle)
    vector<Game::Task> plan(const Game &g0, int p, int turn, long evals, mt19937 &rng,
                            const vector<Game::Task> *start = nullptr, const vector<Game::Task> *opp = nullptr) {
        Game g = asPlayer0(g0, p);
        vector<Game::Task> oppT;
        if (opp) for (auto t : *opp) { t.player = 1; oppT.push_back(t); }
        int n = g.n;
        vector<char> wasBlocked(g.tri.size());
        for (size_t i = 0; i < g.tri.size(); i++) wasBlocked[i] = g.tri[i].owner == -1 && !g.tri[i].can[0];
        // variables
        struct Var { int house, tri; vector<int> opts; int cur; };
        vector<Var> vars;
        for (int h = 0; h < n; h++)
            for (int u = 0; u < g.rem[0][h]; u++) {
                Var v{h, -1, {h}, 0};
                for (int w : g.nb[h]) v.opts.push_back(w);
                vars.push_back(v);
            }
        bool spawnOk = turn <= 200 - cfg.spawnEnd;
        for (size_t i = 0; i < g.tri.size(); i++) {
            auto &t = g.tri[i];
            if (!g.canUse(t, 0, 0)) continue;
            Var v{-1, (int)i, {-1, t.a, t.b, t.c}, 0};
            if (spawnOk) {  // start: the corner with the most free outside neighbours
                int bv = INT_MIN;
                for (int k = 1; k <= 3; k++) {
                    int c = v.opts[k], f = 0;
                    for (int w : g.nb[c]) if (!g.triHasNode(t, w)) f += g.units[1][w] ? -2 : g.units[0][w] ? 0 : 1;
                    if (f > bv) { bv = f; v.cur = k; }
                }
            }
            vars.push_back(v);
        }
        // start for units: leave corners of blocked triangles, otherwise stay
        for (auto &v : vars) {
            if (v.tri >= 0) continue;
            bool onBlocked = false;
            for (size_t i = 0; i < g.tri.size(); i++) if (wasBlocked[i] && g.triHasNode(g.tri[i], v.house)) onBlocked = true;
            if (!onBlocked) continue;
            for (int o = 1; o < (int)v.opts.size(); o++) {
                int w = v.opts[o]; bool bad = g.units[1][w] > 0;
                for (size_t i = 0; i < g.tri.size() && !bad; i++) if (wasBlocked[i] && g.triHasNode(g.tri[i], w)) bad = true;
                if (!bad) { v.cur = o; break; }
            }
        }
        if (start) {  // moves: first step toward the target, one unit at a time; spawns: that corner
            for (auto &t : *start) {
                if (t.type == 1) {
                    int step = -1; auto d = g.bfs(t.b);
                    for (int nx : g.nb[t.a]) if (d[nx] < d[t.a]) { step = nx; break; }
                    if (step < 0) continue;
                    int left = t.d;
                    for (auto &v : vars) {
                        if (left <= 0) break;
                        if (v.tri >= 0 || v.house != t.a || v.cur != 0) continue;
                        for (int o = 1; o < (int)v.opts.size(); o++) if (v.opts[o] == step) { v.cur = o; left--; break; }
                    }
                } else if (t.type == 2) {
                    for (auto &v : vars) {
                        if (v.tri < 0) continue;
                        auto &u = g.tri[v.tri];
                        if (!(g.triHasNode(u, t.a) && g.triHasNode(u, t.b) && g.triHasNode(u, t.c))) continue;
                        for (int o = 1; o <= 3; o++) if (v.opts[o] == t.a) v.cur = o;
                    }
                }
            }
        }
        auto build = [&]() {
            vector<Game::Task> ts;
            map<pair<int, int>, int> mv;
            for (auto &v : vars) {
                int d = v.opts[v.cur];
                if (v.tri >= 0) {
                    if (d < 0) continue;
                    auto &t = g.tri[v.tri]; int o[3] = {t.a, t.b, t.c}; int k = d == t.a ? 0 : d == t.b ? 1 : 2;
                    Game::Task s; s.type = 2; s.player = 0; s.a = o[k]; s.b = o[(k + 1) % 3]; s.c = o[(k + 2) % 3];
                    ts.push_back(s);
                } else if (d != v.house) mv[{v.house, d}]++;
            }
            for (auto &m : mv) { Game::Task s; s.type = 1; s.player = 0; s.a = m.first.first; s.b = m.first.second; s.d = m.second; ts.push_back(s); }
            return ts;
        };
        long used = 0;
        auto score = [&]() {
            used++;
            Game h = g;
            auto ts = build();
            ts.insert(ts.end(), oppT.begin(), oppT.end());
            h.runTasks(ts);
            while (h.finalizeTurn()) {}
            return evaluate(h, wasBlocked, turn);
        };
        double best = score();
        vector<int> order(vars.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = i;
        bool improved = true;
        while (improved && used < evals) {
            improved = false;
            shuffle(order.begin(), order.end(), rng);
            for (int i : order) {
                auto &v = vars[i];
                if (v.tri >= 0 && !spawnOk) continue;
                int keep = v.cur;
                for (int o = 0; o < (int)v.opts.size() && used < evals; o++) {
                    if (o == keep) continue;
                    v.cur = o;
                    double s = score();
                    if (s > best + 1e-9) { best = s; keep = o; improved = true; }
                }
                v.cur = keep;
                if (used >= evals) break;
            }
        }
        auto ts = build();
        for (auto &t : ts) t.player = p;
        return ts;
    }

    double evaluate(const Game &g, const vector<char> &wasBlocked, int turn) {
        double late = min(1.0, (201.0 - turn) / 30.0);  // units and cycles lose value near the end
        double v = cfg.wTri * g.ownedTris(0) - cfg.wOppTri * g.ownedTris(1);
        v += cfg.wUnit * late * (g.totalUnits(0) - g.totalUnits(1));
        int own[NODE_COUNT], houses = 0;
        for (int i = 0; i < g.n; i++) { own[i] = g.nodeOwner(i); houses += own[i] == 0 ? 1 : own[i] == 1 ? -1 : 0; }
        v += cfg.wHouse * houses;
        for (size_t i = 0; i < g.tri.size(); i++) {
            auto &t = g.tri[i];
            if (t.owner != 0 && t.can[0]) { int k = (own[t.a] == 0) + (own[t.b] == 0) + (own[t.c] == 0); v += cfg.wCorner * k * k; }
            if (wasBlocked[i] && t.owner == -1 && !t.can[0]) v -= cfg.wBlocked * late;
        }
        for (int h = 0; h < g.n; h++) {
            int u = g.units[0][h];
            if (!u) continue;
            if (u > 1) v -= cfg.wStack * (u - 1);
            // surroundable next turn: every neighbour enemy-advantaged, or empty of us and next to an enemy unit
            bool exposed = !g.nb[h].empty();
            for (int w : g.nb[h]) {
                if (g.units[1][w] > g.units[0][w]) continue;
                bool reach = false;
                if (g.units[0][w] == 0) for (int z : g.nb[w]) if (z != h && g.units[1][z] > 0) reach = true;
                if (!reach) { exposed = false; break; }
            }
            if (exposed) v -= cfg.wRisk * late * u;
        }
        return v;
    }
};

inline string commands(const vector<Game::Task> &ts) {
    string s;
    for (auto &t : ts) {
        if (!s.empty()) s += ';';
        if (t.type == 2) s += "SPAWN " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.c);
        else if (t.type == 1) s += "MOVE " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.d);
    }
    return s.empty() ? "WAIT" : s;
}
}  // namespace topstyle
