// frontier: a pressure-and-survivability strategy.
// It builds a territorial front by repeatedly making the best single-unit move
// according to marginal triangle pressure, node control and surround risk.
#include "api.h"

#define X(name, def) #name "=" #def " "
#define FRONTIER_PARAMS \
    X(S_SPREAD, 0)  /* prioritize high degree expansion nodes */ \
    X(S_DENIAL, 0)  /* disrupt hostile triangle completion */ \
    X(S_RAID, 0)    /* attack enemy income before neutral expansion */ \
    X(S_FORTIFY, 0) /* consolidate on supported neighboring nodes */ \
    X(S_FORK, 0)    /* favor corners shared by many triangle routes */ \
    X(S_HYBRID, 0)  /* blend territorial, denial and tactical objectives */

namespace frontier {

struct Bot : BotBase {
    Game g;
    bool first = true;
    int turnNo = 0;
    int campaignKey = -1;
    int S_SPREAD = 0, S_DENIAL = 0, S_RAID = 0, S_FORTIFY = 0, S_FORK = 0, S_HYBRID = 0;
    explicit Bot(const ParamGet &get) {
#define READ_FLAG(name) if (const char *p = get(#name)) name = atoi(p)
        READ_FLAG(S_SPREAD); READ_FLAG(S_DENIAL); READ_FLAG(S_RAID);
        READ_FLAG(S_FORTIFY); READ_FLAG(S_FORK); READ_FLAG(S_HYBRID);
#undef READ_FLAG
    }

    static int nodeControl(const Game &s, int p, int v) {
        if (s.units[p][v] > s.units[1-p][v]) return 2;
        if (s.units[p][v] < s.units[1-p][v]) return -2;
        if (s.nb[v].empty()) return 0;
        int ours = 0, theirs = 0;
        for (int w : s.nb[v]) {
            if (s.units[p][w] > s.units[1-p][w]) ++ours;
            if (s.units[p][w] < s.units[1-p][w]) ++theirs;
        }
        if (ours == (int)s.nb[v].size()) return 1;
        if (theirs == (int)s.nb[v].size()) return -1;
        return 0;
    }

    static double evaluate(const Game &s) {
        double value = 2.0 * (s.score[0] - s.score[1]);
        vector<int> ctl(s.n);
        for (int v = 0; v < s.n; ++v) {
            ctl[v] = nodeControl(s, 0, v);
            int u = s.units[0][v], e = s.units[1][v];
            value += 0.30 * min(u, 4) - 0.22 * min(e, 4);
            if (u > e && !s.nb[v].empty()) {
                int safe = 0;
                for (int w : s.nb[v]) if (s.units[0][w] >= s.units[1][w]) ++safe;
                // The all-neighbours surround rule makes the last escape route valuable.
                if (safe == 0) value -= 3.0 * min(u, 5);
                else if (safe == 1) value -= 0.7 * min(u, 5);
            }
        }
        for (const auto &t : s.tri) {
            int c[3] = {ctl[t.a], ctl[t.b], ctl[t.c]};
            int ours = 0, theirs = 0;
            for (int x : c) { ours += x > 0; theirs += x < 0; }
            double weight = t.owner == 1 ? 1.35 : 1.0;
            if (t.owner == 0) value += 0.8;
            value += weight * (ours * ours - theirs * theirs) * 0.72;
            if (ours == 3) value += 2.2 * weight;
            if (theirs == 3) value -= 2.2 * weight;
        }
        // A held hostile triangle can erase a neighbouring stack with one
        // attack. Treat that as immediate danger rather than waiting for a
        // later turn to expose the loss in the score.
        for (const auto &t : s.tri) if (t.owner == 1 && t.initialOwner == 1 &&
                s.units[1][t.a] > 0 && s.units[1][t.b] > 0 && s.units[1][t.c] > 0) {
            for (int v = 0; v < s.n; ++v) if (s.units[0][v] > 0 && s.triHasNeighbor(t, v))
                value -= 7.0 * min(s.units[0][v], 4);
        }
        // Reward a broad, supported front; avoid piling units where they cannot
        // add control or protect a triangle corner.
        for (int v = 0; v < s.n; ++v) if (s.units[0][v] > 0) {
            int useful = 0;
            for (int w : s.nb[v]) if (ctl[w] <= 0) ++useful;
            value += 0.10 * min(s.units[0][v], 2) * useful;
            if (s.units[0][v] > 2 && ctl[v] > 0) value -= 0.16 * (s.units[0][v] - 2);
        }
        return value;
    }

    static double forecastValue(const Game &state) {
        Game projected = state;
        for (int guard = 0; guard < 8 && projected.finalizeTurn(); ++guard) {}
        return evaluate(projected);
    }

    static vector<Game::Task> spawning(const Game &s) {
        vector<Game::Task> ts;
        for (const auto &t : s.tri) if (t.owner == 0 && t.initialOwner == 0) {
            // Spawn on the corner that best supports an unfinished triangle front.
            int c[3] = {t.a, t.b, t.c}, best = c[0];
            double bv = -1e30;
            for (int v : c) {
                double x = 0;
                for (const auto &q : s.tri) if (q.a == v || q.b == v || q.c == v) {
                    int own = (nodeControl(s, 0, q.a) > 0) + (nodeControl(s, 0, q.b) > 0) + (nodeControl(s, 0, q.c) > 0);
                    x += (q.owner == 1 ? 1.3 : 1.0) * (own < 3 ? 1.0 : 0.15);
                }
                x -= 0.15 * s.units[0][v];
                if (x > bv) bv = x, best = v;
            }
            Game::Task a; a.type = 2; a.player = 0;
            a.a = t.a; a.b = t.b; a.c = t.c;
            // spawn task applies at the first corner; rotate the triangle to place
            // the unit at the selected node.
            if (best == t.b) a.a = t.b, a.b = t.c, a.c = t.a;
            if (best == t.c) a.a = t.c, a.b = t.a, a.c = t.b;
            ts.push_back(a);
        }
        return ts;
    }

    // Experimental policies deliberately use different allocation rules. They
    // share only the referee model and command format, not another bot's plan.
    string variantTurn() {
        const bool hybrid = S_HYBRID;
        const bool spread = S_SPREAD;
        const bool denial = S_DENIAL;
        const bool raid = S_RAID;
        const bool fortify = S_FORTIFY;
        const bool fork = S_FORK;
        vector<Game::Task> outTasks, moves;

        // The spread policy grows along graph centrality; race/campaign values
        // complete triangle income; denial values enemy income disruption.
        auto triangleValue = [&](const Tri &t) {
            int cs[3] = {t.a, t.b, t.c};
            int own = 0, enemy = 0;
            for (int v : cs) { own += nodeControl(g, 0, v) > 0; enemy += nodeControl(g, 1, v) > 0; }
            double income = t.owner == 1 ? 1.7 : (t.owner == 0 ? 0.0 : 1.0);
            if (denial) return income * (1.0 + 0.65 * enemy) / (1.0 + 0.6 * own);
            if (raid) return (t.owner == 1 ? 2.5 : (t.owner == -1 ? 0.4 : 0.0)) * (1.0 + 0.7 * enemy) / (1.0 + own);
            if (fortify) return income * (1.0 + 0.2 * own) / (1.0 + 1.4 * enemy);
            if (fork) return income * (1.0 + 0.35 * own) * (1.0 + 0.18 * (g.nb[t.a].size() + g.nb[t.b].size() + g.nb[t.c].size())) / (1.0 + 0.7 * (3 - own));
            if (spread) return (1.0 + 0.22 * (g.nb[t.a].size() + g.nb[t.b].size() + g.nb[t.c].size())) / (1.0 + 0.8 * own);
            if (hybrid) return income * (1.0 + 0.35 * own + 0.3 * enemy) / (1.0 + 0.5 * (3 - own));
            return income * (1.0 + 0.55 * own) / (1.0 + 0.8 * (3 - own));
        };

        // One worker per usable triangle. The target corner policy differs:
        // spread prefers graph reach, denial prefers enemy-held corners, and
        // hybrid combines completion value with tactical exposure.
        for (const auto &t : g.tri) if (t.owner == 0 && t.initialOwner == 0 && g.rem[0][t.a] && g.rem[0][t.b] && g.rem[0][t.c]) {
            int cs[3] = {t.a, t.b, t.c}, best = cs[0]; double bv = -1e30;
            for (int v : cs) {
                int frontier = 0; for (int w : g.nb[v]) frontier += g.units[1][w] > g.units[0][w];
                double x = 1.0 / (1.0 + g.units[0][v]);
                if (spread) x += 0.14 * g.nb[v].size();
                if (denial) x += 0.8 * nodeControl(g, 1, v) + 0.3 * frontier;
                if (hybrid) x += 0.25 * triangleValue(t) + 0.25 * frontier - 0.08 * g.nb[v].size();
                if (x > bv) bv = x, best = v;
            }
            Game::Task a; a.type = 2; a.player = 0; a.a = best;
            int ix = best == t.a ? 0 : (best == t.b ? 1 : 2);
            int c[3] = {t.a, t.b, t.c}; a.b = c[(ix + 1) % 3]; a.c = c[(ix + 2) % 3]; outTasks.push_back(a);
        }

        // Choose a destination by a policy-specific global objective, then
        // send one reserve along a shortest safe step. Recomputed each turn,
        // this adapts to both players' evolving fronts.
        vector<vector<int>> d(g.n); for (int v = 0; v < g.n; ++v) d[v] = g.bfs(v);
        vector<int> sent(g.n, 0), staged(g.n, 0), usedSource(g.n, 0);
        for (int pass = 0; pass < g.n; ++pass) {
            int src = -1, dst = -1, step = -1; double best = 0;
            for (int s = 0; s < g.n; ++s) {
                bool income = false; for (const auto &t : g.tri) if (t.owner == 0 && (t.a == s || t.b == s || t.c == s)) income = true;
                if (usedSource[s] || g.units[0][s] - (income ? 1 : 0) - sent[s] <= 0) continue;
                for (int v = 0; v < g.n; ++v) if (v != s && d[v][s] > 0) {
                    int nxt = -1; for (int w : g.nb[s]) if (d[v][w] < d[v][s] && g.units[1][w] == 0 && !staged[w]) { nxt = w; break; }
                    if (nxt < 0) continue;
                    double val = 0;
                    for (const auto &t : g.tri) if (t.owner != 0 && (t.a == v || t.b == v || t.c == v)) val += triangleValue(t) / (1.0 + d[v][s]);
                    if (spread) val += 0.18 * g.nb[v].size() / (1.0 + d[v][s]);
                    if (denial) val += 0.9 * (nodeControl(g, 1, v) > 0) / (1.0 + d[v][s]);
                    if (raid) val += 1.1 * (nodeControl(g, 1, v) > 0) / (1.0 + d[v][s]);
                    if (fortify) {
                        int support = 0; for (int w : g.nb[v]) support += nodeControl(g, 0, w) > 0;
                        val += 0.28 * support / (1.0 + d[v][s]) - 0.15 * (nodeControl(g, 1, v) > 0);
                    }
                    if (fork) val += 0.1 * g.nb[v].size() / (1.0 + d[v][s]);
                    if (hybrid) {
                        for (const auto &t : g.tri) if (t.owner == 1 && (t.a == v || t.b == v || t.c == v)) val += 0.22 * triangleValue(t);
                        val += 0.12 * g.nb[v].size() / (1.0 + d[v][s]);
                    }
                    if (val > best) best = val, src = s, dst = v, step = nxt;
                }
            }
            if (src < 0) break;
            Game::Task m; m.type = 1; m.player = 0; m.a = src; m.b = dst; m.d = 1; moves.push_back(m);
            usedSource[src] = 1; ++sent[src]; staged[step] = 1;
        }

        // Denial prioritizes interrupting enemy income; the hybrid only uses
        // attacks when the removed force also threatens our triangle front.
        double av = 0; Game::Task attack{};
        for (const auto &t : g.tri) if (t.owner == 0 && t.initialOwner == 0 && g.rem[0][t.a] && g.rem[0][t.b] && g.rem[0][t.c]) {
            for (int v = 0; v < g.n; ++v) if (g.units[1][v] >= 2 && g.triHasNeighbor(t, v)) {
                double x = g.units[1][v] * ((denial || raid) ? 1.5 : 1.0);
                for (const auto &q : g.tri) if ((q.a == v || q.b == v || q.c == v) && q.owner == 1) x += (denial || raid) ? 2.2 : 0.8;
                if (hybrid && nodeControl(g, 0, v) > 0) x += 1.0;
                if (x > av) { av = x; attack.type = 0; attack.player = 0; attack.a = t.a; attack.b = t.b; attack.c = t.c; attack.d = v; }
            }
        }
        vector<Game::Task> chosen; if (av > 0) chosen.push_back(attack);
        chosen.insert(chosen.end(), moves.begin(), moves.end());
        chosen.insert(chosen.end(), outTasks.begin(), outTasks.end());
        string out;
        for (const auto &t : chosen) {
            string c = t.type == 2 ? "SPAWN " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.c)
                                   : "MOVE " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.d);
            if (!out.empty()) out += ';'; out += c;
        }
        return out.empty() ? "WAIT" : out;
    }

    string turn(istream &in) override {
        if (!readTurn(in, g, first)) return "";
        first = false; ++turnNo;
        if (S_SPREAD || S_DENIAL || S_RAID || S_FORTIFY || S_FORK || S_HYBRID) return variantTurn();
        vector<Game::Task> spawnTasks = spawning(g);
        vector<Game::Task> moves;
        vector<int> sent(g.n, 0), staged(g.n, 0);
        vector<vector<int>> dist(g.n);
        for (int v = 0; v < g.n; ++v) dist[v] = g.bfs(v);
        // Compare complete triangle campaigns instead of rewarding isolated
        // corner pressure. This creates a coherent income race: concentrate
        // enough movement to finish the best-value triangle, then reassess.
        int target = -1, bestFresh = -1;
        double targetScore = -1e30;
        for (int ti = 0; ti < (int)g.tri.size(); ++ti) {
            const auto &t = g.tri[ti];
            if (t.owner == 0) continue;
            int cs[3] = {t.a, t.b, t.c}, friendly = 0, hostile = 0;
            double cost = 0;
            for (int c : cs) {
                int own = nodeControl(g, 0, c), opp = nodeControl(g, 1, c);
                friendly += own > 0; hostile += opp > 0;
                if (own > 0) continue;
                int nearest = NODE_COUNT, gap = max(1, g.units[1][c] - g.units[0][c] + 1);
                for (int s = 0; s < g.n; ++s) {
                    bool guardsIncome = false;
                    for (const auto &owned : g.tri) if (owned.owner == 0 &&
                            (owned.a == s || owned.b == s || owned.c == s)) guardsIncome = true;
                    int reserve = guardsIncome ? 1 : 0;
                    if (s != c && g.units[0][s] > reserve && dist[c][s] < nearest) nearest = dist[c][s];
                }
                cost += (nearest >= NODE_COUNT ? 14.0 : 1.0 + 1.8 * nearest) + 1.8 * (gap - 1);
            }
            double reward = 6.0 + 1.2 * friendly + (t.owner == 1 ? 2.5 : 0.0) - 0.8 * hostile;
            double score = reward / (1.0 + cost);
            if (score > targetScore) targetScore = score, bestFresh = ti;
        }
        // Keep a campaign through several turns. Re-evaluating from scratch
        // after every one-edge movement caused the front to oscillate.
        if (campaignKey >= 0) for (int ti = 0; ti < (int)g.tri.size(); ++ti) {
            int a = g.tri[ti].a, b = g.tri[ti].b, c = g.tri[ti].c;
            int key = ((min(a, min(b, c)) * NODE_COUNT) + (a + b + c - min(a, min(b, c)) - max(a, max(b, c)))) * NODE_COUNT + max(a, max(b, c));
            int hostile = (nodeControl(g, 1, a) > 0) + (nodeControl(g, 1, b) > 0) + (nodeControl(g, 1, c) > 0);
            if (key == campaignKey && g.tri[ti].owner != 0 && hostile < 3) target = ti;
        }
        if (target < 0) target = bestFresh;
        campaignKey = -1;
        if (target >= 0 && g.tri[target].owner != 0) {
            int a = g.tri[target].a, b = g.tri[target].b, c = g.tri[target].c;
            int lo = min(a, min(b, c)), hi = max(a, max(b, c)), mid = a + b + c - lo - hi;
            campaignKey = (lo * NODE_COUNT + mid) * NODE_COUNT + hi;
        }
        vector<int> occupiedSource(g.n, 0);
        if (target >= 0) {
            const auto &t = g.tri[target]; int cs[3] = {t.a, t.b, t.c};
            for (int c : cs) {
                if (nodeControl(g, 0, c) > 0) continue;
                int source = -1, step = -1, bestDist = NODE_COUNT;
                for (int s = 0; s < g.n; ++s) {
                    bool guardsIncome = false;
                    for (const auto &owned : g.tri) if (owned.owner == 0 &&
                            (owned.a == s || owned.b == s || owned.c == s)) guardsIncome = true;
                    int available = g.units[0][s] - (guardsIncome ? 1 : 0) - sent[s];
                    if (s == c || occupiedSource[s] || staged[s] || available <= 0 || dist[c][s] >= bestDist) continue;
                    int next = -1;
                    for (int w : g.nb[s]) if (dist[c][w] < dist[c][s] && g.units[1][w] == 0 &&
                            (next < 0 || dist[c][w] < dist[c][next])) next = w;
                    if (next >= 0) source = s, step = next, bestDist = dist[c][s];
                }
                if (source >= 0) {
                    Game::Task m; m.type = 1; m.player = 0; m.a = source; m.b = c; m.d = 1;
                    moves.push_back(m); ++sent[source]; occupiedSource[source] = 1; staged[step] = 1;
                }
            }
        }

        // Spend an income triangle to remove a strategically relevant enemy
        // stack. Only one attack is affordable in a frame, so choose by units
        // removed and whether the target touches contested triangle corners.
        Game::Task attack{}; double attackValue = 0;
        for (const auto &t : g.tri) if (t.owner == 0 && t.initialOwner == 0 &&
                g.rem[0][t.a] > 0 && g.rem[0][t.b] > 0 && g.rem[0][t.c] > 0) {
            for (int v = 0; v < g.n; ++v) if (g.units[1][v] > 0 && g.triHasNeighbor(t, v)) {
                double x = 2.2 * g.units[1][v];
                for (const auto &q : g.tri) if (q.a == v || q.b == v || q.c == v) x += q.owner == 0 ? 1.4 : 0.5;
                if (g.units[1][v] >= 2 && x > attackValue) {
                    attackValue = x; attack = Game::Task(); attack.type = 0; attack.player = 0;
                    attack.a = t.a; attack.b = t.b; attack.c = t.c; attack.d = v;
                }
            }
        }

        string out;
        vector<Game::Task> chosen;
        if (attackValue > 0) chosen.push_back(attack);
        chosen.insert(chosen.end(), moves.begin(), moves.end());
        chosen.insert(chosen.end(), spawnTasks.begin(), spawnTasks.end());
        for (const auto &t : chosen) {
            string cmd;
            if (t.type == 2) cmd = "SPAWN " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.c);
            else cmd = "MOVE " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.d);
            if (!out.empty()) out += ';';
            out += cmd;
        }
        return out.empty() ? "WAIT" : out;
    }
};
}

BOT_MAIN("frontier", frontier::Bot, FRONTIER_PARAMS)
#undef FRONTIER_PARAMS
#undef X
