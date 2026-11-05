#pragma GCC optimize("O3")
#define ONLINE
#include <cstdlib>
static const int arena_params_ = (setenv("LEAGUE", "2", 0), 0);  // arena strategy ref-ladder
#pragma GCC optimize("O3")
// bot_v2_bossplan_refine_macros: bot_v2_bossplan_refine whose refinement also varies triangle actions (spawn corner,
// attack, nothing), tries kill and defence group moves, and spends the rest of the turn on random kicks.
#define BOT_V2_BOSSPLAN 1
#define BOT_V2_REFINE 1
#define BOT_V2_MACROS 1
// bot_v2: written from scratch. Each turn the whole army picks one of a few plans (hivemind) by looking 3 turns ahead:
// a tree whose branches are whole-army plans from 5 generators, the opponent answering every turn with its
// capture-with-spawning plan, and a position evaluation at the leaves. Rules as in sim/engine.h (replay-verified).
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <vector>
using namespace std;

#ifndef BOT_V2_BOSSPLAN
#define BOT_V2_BOSSPLAN 0
#endif
#ifndef BOT_V2_REFINE
#define BOT_V2_REFINE 0
#endif
#if BOT_V2_BOSSPLAN  // bot_v2_bossplan: bot9's base plan (bot3 with goals and growth) as one more generator
#define BOT3_NO_MAIN
#define BOT3_GROWTH_DEFAULT 1
// bot3: starts from the Bronze boss logic (referee/config/level3/Boss.cs) with tunable parameters (env vars) for experiments.
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <map>
#include <queue>
#include <random>
#include <sstream>
#include <string>
#include <vector>
using namespace std;
namespace boss {
static double envd(const char *k, double d) { const char *v = getenv(k); return v ? atof(v) : d; }
static const int ATK_UNITS = envd("ATK_UNITS", 10), ATK_OPP = envd("ATK_OPP", 5), SPAWN_CAP = envd("SPAWN_CAP", 50), ATK_MULTI = envd("ATK_MULTI", 3);
// spawning: keep at least SPAWN_MIN_TRIS owned triangles unspent, no spawns from SPAWN_STOP_TURN on
static const int SPAWN_MIN_TRIS = envd("SPAWN_MIN_TRIS", 0), SPAWN_STOP_TURN = envd("SPAWN_STOP_TURN", 201);
// movement: WANDER 1 = boss behaviour (idle units walk randomly), 0 = idle units stay; SAFE 1 = re-route units that would be surrounded
static const int WANDER = envd("WANDER", 1), SAFE = envd("SAFE", 1);
// GOALS 1 = idle units walk to the nearest house that needs units (capturable corner or enemy-held house) instead of randomly,
// and always leave corners of used triangles so those can be recaptured
#ifndef BOT3_GOALS_DEFAULT
#define BOT3_GOALS_DEFAULT 1
#endif
// GOALS 2 = formation: first send idle units to houses chosen so that few units own many houses (an empty house is owned
// when all its neighbours are held), then GOALS 1 for the rest
#ifndef BOT3_ZONES_DEFAULT
#define BOT3_ZONES_DEFAULT 0
#endif
// ZONES 1: houses with an enemy unit 1-2 steps away are contested (an enemy 3+ steps away cannot capture, surround or
// attack there within 2 turns). Contested corners of my triangles get guards (enemy units on or next to the corner + 1)
// if the units within one step can cover it, else they are given up; captures prefer safe triangles; an enemy stack that
// could take a corner of my triangle is attacked from ZONE_ATK units.
static const int ZONES = envd("ZONES", BOT3_ZONES_DEFAULT), ZONE_ATK = envd("ZONE_ATK", 3), ZONE_GUARDS = envd("ZONE_GUARDS", 1), ZONE_GUARD_SUM = envd("ZONE_GUARD_SUM", 1), ZONE_PREFER = envd("ZONE_PREFER", 1);
#ifndef BOT3_GROWTH_DEFAULT
#define BOT3_GROWTH_DEFAULT 0
#endif
// growth: GROWTH_SPAWN spawns on the corner nearest the next capturable corner (the new unit moves next turn);
// GROWTH_MULTI plans complete captures (all three corners) for as many triangles as the free units allow, not just one
static const int GROWTH_SPAWN = envd("GROWTH_SPAWN", BOT3_GROWTH_DEFAULT), GROWTH_MULTI = envd("GROWTH_MULTI", BOT3_GROWTH_DEFAULT);
#ifndef BOT3_TARGET_DEFAULT
#define BOT3_TARGET_DEFAULT 0
#endif
// TARGET 1: plan a target state each turn instead of one capture: choose triangles greedily by triangles per unit per
// turn of travel (shared corners are only paid once), then assign units to the corner slots with the Hungarian method
static const int TARGET = envd("TARGET", BOT3_TARGET_DEFAULT), TARGET_AVOID = envd("TARGET_AVOID", 1), TARGET_METRIC = envd("TARGET_METRIC", 0);  // METRIC 1: closest triangle first  // AVOID: no slots on corners of used triangles
static int MUTATIONS = 10000;  // drift steps of the plan; bot_v2_bossplan lowers it deeper in its tree
static const int GOALS = envd("GOALS", BOT3_GOALS_DEFAULT), GOAL_ENEMY = envd("GOAL_ENEMY", 1), GOAL_STRICT = envd("GOAL_STRICT", 0);  // strict acceptance lost 44% in the simulator

struct Node { int id, x, y; vector<int> nb; int my = 0, opp = 0; int dist[50]; };
struct Tri { int c[3]; int owner; bool meCan, oppCan; };
static vector<Node> nodes;
static mt19937 rng(0);
static int rnd(int n) { return rng() % n; }

static bool ccw(const Node &a, const Node &b, const Node &c) { return (c.y - a.y) * (b.x - a.x) > (b.y - a.y) * (c.x - a.x); }
static bool isCrossing(int a1, int b1, int a2, int b2) {
    int s[4] = {a1, b1, a2, b2};
    sort(s, s + 4);
    if (unique(s, s + 4) - s < 4) return false;
    auto &A = nodes[a1], &B = nodes[b1], &C = nodes[a2], &D = nodes[b2];
    return ccw(A, C, D) != ccw(B, C, D) && ccw(A, B, A) != ccw(A, B, D);
}
static bool canConnect(int a, int to) {
    double dx = nodes[a].x - nodes[to].x, dy = nodes[a].y - nodes[to].y;
    if (sqrt(dx * dx + dy * dy) > 400) return false;
    for (auto &n2a : nodes) for (int n2b : n2a.nb) if (isCrossing(a, to, n2a.id, n2b)) return false;
    return true;
}
static string move(int from, int target) {
    if (from == target) return "";
    int best = -1;
    for (int v : nodes[from].nb) if (best < 0 || nodes[v].dist[target] < nodes[best].dist[target]) best = v;
    return "MOVE " + to_string(from) + " " + to_string(best) + " 1";
}
static double score(const vector<Tri> &tris, const vector<int> &moveTo) {
    double r = 0; int cnt[50] = {};
    for (int t : moveTo) cnt[t]++;
    for (auto &t : tris) {
        if (t.meCan && cnt[t.c[0]] > 0 && cnt[t.c[1]] > 0 && cnt[t.c[2]] > 0) r++;
        else if (t.owner != 0 && !t.meCan && cnt[t.c[0]] == 0 && cnt[t.c[1]] == 0 && cnt[t.c[2]] == 0) r += 0.5;
    }
    return r;
}

static int n;

// Greedy formation: choose houses S to hold so that S plus the houses whose neighbours are all in S cover as many
// triangle corners as possible (sum of covered corners squared per triangle), per walking distance of the units.
// Assigns idle units (targets == -1) to the chosen houses.
// minimum-cost assignment of rows to distinct columns (rows <= cols), cost[r][c]; returns the column of each row
static vector<int> hungarian(const vector<vector<int>> &cost) {
    int R = cost.size(), C = R ? cost[0].size() : 0;
    const int INF = 1 << 29;
    vector<int> u(R + 1), v(C + 1), p(C + 1), way(C + 1);
    for (int i = 1; i <= R; i++) {
        p[0] = i;
        int j0 = 0;
        vector<int> minv(C + 1, INF);
        vector<char> used(C + 1, 0);
        do {
            used[j0] = 1;
            int i0 = p[j0], delta = INF, j1 = 0;
            for (int j = 1; j <= C; j++) if (!used[j]) {
                int cur = cost[i0 - 1][j - 1] - u[i0] - v[j];
                if (cur < minv[j]) { minv[j] = cur; way[j] = j0; }
                if (minv[j] < delta) { delta = minv[j]; j1 = j; }
            }
            for (int j = 0; j <= C; j++) if (used[j]) { u[p[j]] += delta; v[j] -= delta; } else minv[j] -= delta;
            j0 = j1;
        } while (p[j0] != 0);
        do { int j1 = way[j0]; p[j0] = p[j1]; j0 = j1; } while (j0);
    }
    vector<int> col(R, -1);
    for (int j = 1; j <= C; j++) if (p[j]) col[p[j] - 1] = j - 1;
    return col;
}

// Target state: which triangles to complete with the units in `cells`, then the best unit for every corner slot.
// Appends one (unit house, slot house) pair per assigned unit to moveFrom / moveTo.
static void targetPlan(const vector<Tri> &tris, const vector<int> &cells, vector<int> &moveFrom, vector<int> &moveTo) {
    int N = cells.size();
    if (N == 0) return;
    vector<int> slots(n, 0);  // units planned per house
    vector<char> chosen(tris.size(), 0);
    auto needAt = [&](int h) { return max(1, nodes[h].opp + 1); };
    auto nearest = [&](int h) { int d = 1000; for (int c : cells) d = min(d, nodes[h].dist[c]); return d; };
    vector<char> blocked(n, 0);  // corners of triangles I used and cannot recapture until their corners are empty
    if (TARGET_AVOID) for (auto &t : tris) if (t.owner != 0 && !t.meCan) for (int c : t.c) blocked[c] = 1;
    int budget = N;
    while (budget > 0) {
        int bi = -1, bneed = 0; double bgain = 0;
        for (size_t t = 0; t < tris.size(); t++) {
            if (chosen[t] || tris[t].owner == 0 || !tris[t].meCan) continue;
            int need = 0, tmax = 0;
            bool bad = false;
            for (int c : tris[t].c) { bad |= blocked[c] != 0; if (slots[c] == 0) { need += needAt(c); tmax = max(tmax, nearest(c)); } }
            if (bad) continue;
            if (need > budget || tmax >= 1000) continue;
            double gain = TARGET_METRIC ? 1.0 / (1 + tmax) - 1e-3 * need : 1.0 / ((1 + tmax) * max(0.5, (double)need));
            if (gain > bgain) { bgain = gain; bi = t; bneed = need; }
        }
        if (bi < 0) break;
        chosen[bi] = 1;
        for (int c : tris[bi].c) if (slots[c] == 0) slots[c] = needAt(c);
        budget -= bneed;
    }
    vector<int> slotHouse;
    for (int h = 0; h < n; h++) for (int k = 0; k < slots[h]; k++) slotHouse.push_back(h);
    if (slotHouse.empty()) return;
    vector<vector<int>> cost(slotHouse.size(), vector<int>(N));
    for (size_t r = 0; r < slotHouse.size(); r++) for (int c = 0; c < N; c++) cost[r][c] = min(nodes[slotHouse[r]].dist[cells[c]], 1000);
    vector<int> col = hungarian(cost);
    for (size_t r = 0; r < slotHouse.size(); r++) if (col[r] >= 0) { moveFrom.push_back(cells[col[r]]); moveTo.push_back(slotHouse[r]); }
}

static void formation(const vector<Tri> &tris, const vector<int> &cells, vector<int> &targets, const vector<char> &mustLeave) {
    vector<char> inS(n, 0), inO(n, 0);
    vector<int> missing(n);  // neighbours not in S
    for (int v = 0; v < n; v++) missing[v] = nodes[v].nb.size();
    vector<vector<int>> triOf(n);
    vector<int> k(tris.size(), 0);
    vector<char> counts(tris.size(), 0);
    for (size_t t = 0; t < tris.size(); t++) {
        counts[t] = tris[t].owner == 0 || tris[t].meCan;
        for (int c : tris[t].c) triOf[c].push_back(t);
    }
    auto addToO = [&](int v, vector<pair<int, int>> *undo) {
        if (inO[v]) return;
        inO[v] = 1;
        for (int t : triOf[v]) if (counts[t]) { if (undo) undo->push_back({t, k[t]}); k[t]++; }
    };
    auto addToS = [&](int h) {
        inS[h] = 1;
        addToO(h, nullptr);
        for (int w : nodes[h].nb) if (--missing[w] == 0 && !inS[w]) addToO(w, nullptr);
    };
    auto gainOf = [&](int h) {  // coverage gain of adding h to S, without changing state
        double g = 0;
        vector<int> joined;
        if (!inO[h]) joined.push_back(h);
        for (int w : nodes[h].nb) if (!inS[w] && !inO[w] && missing[w] == 1) joined.push_back(w);
        map<int, int> extra;
        for (int v : joined) for (int t : triOf[v]) if (counts[t]) extra[t]++;
        for (auto &e : extra) { int a = k[e.first], b = a + e.second; g += b * b - a * a; }
        return g;
    };
    // houses already targeted by planned moves are held
    for (size_t i = 0; i < targets.size(); i++) if (targets[i] >= 0 && !inS[targets[i]]) addToS(targets[i]);
    vector<int> idle;
    for (size_t i = 0; i < targets.size(); i++) if (targets[i] == -1) idle.push_back(i);
    while (!idle.empty()) {
        int bestH = -1; double bestScore = 0; vector<int> bestUnits;
        for (int h = 0; h < n; h++) {
            if (inS[h] || mustLeave[h] || nodes[h].nb.empty()) continue;
            int need = nodes[h].opp + 1;
            if (need > (int)idle.size()) continue;
            double g = gainOf(h);
            if (g <= 0) continue;
            vector<int> order(idle);
            nth_element(order.begin(), order.begin() + (need - 1), order.end(), [&](int a, int b) { return nodes[h].dist[cells[a]] < nodes[h].dist[cells[b]]; });
            double cost = 0;
            for (int j = 0; j < need; j++) cost += nodes[h].dist[cells[order[j]]];
            if (cost >= 1000) continue;
            double sc = g / (1.0 + cost);
            if (sc > bestScore) { bestScore = sc; bestH = h; bestUnits.assign(order.begin(), order.begin() + need); }
        }
        if (bestH < 0) break;
        addToS(bestH);
        for (int u : bestUnits) { targets[u] = bestH; idle.erase(find(idle.begin(), idle.end(), u)); }
    }
}

static void bossInit(istream &cin) {
    cin >> n;
    nodes.resize(n);
    for (int i = 0; i < n; i++) { int id; cin >> id; nodes[id].id = id; cin >> nodes[id].x >> nodes[id].y; }
}
// one turn of the boss-derived logic: parses one turn of input from `cin`, returns the command line ("" at end of input)
static string bossTurn(istream &cin, int turn) {
    {
        int s0, s1; if (!(cin >> s0 >> s1)) return "";
        for (auto &nd : nodes) { nd.nb.clear(); nd.my = nd.opp = 0; }
        for (int i = 0; i < n; i++) { int id; cin >> id; cin >> nodes[id].my >> nodes[id].opp; }
        int pc; cin >> pc;
        for (int i = 0; i < pc; i++) { int a, b; cin >> a >> b; nodes[a].nb.push_back(b); nodes[b].nb.push_back(a); }
        int tc; cin >> tc;
        vector<Tri> tris(tc);
        for (auto &t : tris) { int m, o; cin >> t.c[0] >> t.c[1] >> t.c[2] >> t.owner >> m >> o; t.meCan = m; t.oppCan = o; }
        int lc; cin >> lc; for (int i = 0; i < lc; i++) { int a, b; cin >> a >> b; }
        for (auto &nd : nodes) {
            for (int i = 0; i < 50; i++) nd.dist[i] = 1000;
            queue<int> q; q.push(nd.id); nd.dist[nd.id] = 0;
            while (!q.empty()) { int c = q.front(); q.pop(); for (int v : nodes[c].nb) if (nd.dist[v] == 1000) { nd.dist[v] = nd.dist[c] + 1; q.push(v); } }
        }
        vector<int> cells;
        for (auto &nd : nodes) for (int i = 0; i < nd.my; i++) cells.push_back(nd.id);
        vector<int> enemyDist(n, 1000);  // steps from the nearest enemy unit
        for (int e = 0; e < n; e++) if (nodes[e].opp > 0) for (int h = 0; h < n; h++) enemyDist[h] = min(enemyDist[h], nodes[e].dist[h]);
        auto contested = [&](int h) { return enemyDist[h] <= 2; };
        string solution;
        auto neighborsOf = [&](const Tri &t) { vector<int> r; for (int c : t.c) for (int v : nodes[c].nb) r.push_back(v); return r; };
        if ((int)cells.size() > ATK_UNITS || ZONES) {
            // candidate attacks: owned triangle with a unit on every corner, target = adjacent house with enough opponent units
            struct Atk { int ti, target, kill; };
            vector<Atk> cand;
            for (int i = 0; i < tc; i++) {
                if (!(tris[i].owner == 0 && nodes[tris[i].c[0]].my > 0 && nodes[tris[i].c[1]].my > 0 && nodes[tris[i].c[2]].my > 0)) continue;
                int bt = -1;
                for (int v : neighborsOf(tris[i])) if (bt < 0 || nodes[v].opp > nodes[bt].opp) bt = v;
                int thr = (int)cells.size() > ATK_UNITS ? ATK_OPP : 1000;
                if (ZONES && bt >= 0)  // the stack could take a corner of this triangle next turn
                    for (int c : tris[i].c) if (find(nodes[c].nb.begin(), nodes[c].nb.end(), bt) != nodes[c].nb.end() && nodes[bt].opp > nodes[c].my) thr = min(thr, ZONE_ATK);
                if (bt >= 0 && nodes[bt].opp >= thr) cand.push_back({i, bt, nodes[bt].opp});
            }
            sort(cand.begin(), cand.end(), [](const Atk &x, const Atk &y) { return x.kill > y.kill; });
            int used = 0; vector<int> hit, spent(n, 0);
            for (auto &c : cand) {
                if (used >= ATK_MULTI) break;
                if (find(hit.begin(), hit.end(), c.target) != hit.end()) continue;
                bool ok = true;
                for (int h : tris[c.ti].c) if (nodes[h].my - spent[h] < 1) ok = false;
                if (!ok) continue;
                for (int h : tris[c.ti].c) spent[h]++;
                hit.push_back(c.target); used++;
                solution += "ATTACK " + to_string(tris[c.ti].c[0]) + " " + to_string(tris[c.ti].c[1]) + " " + to_string(tris[c.ti].c[2]) + " " + to_string(c.target) + ";";
                tris[c.ti].owner = -1;
            }
            for (int h = 0; h < n; h++) for (int k = 0; k < spent[h]; k++) {
                auto it = find(cells.begin(), cells.end(), h);
                if (it != cells.end()) cells.erase(it);
                nodes[h].my--;
            }
        }
        // guards for contested corners of my triangles, taken out of the capture planning and the random drift
        vector<int> guardFrom, guardTo;
        if (ZONES && ZONE_GUARDS) {
            vector<int> need(n, 0);
            for (auto &t : tris) if (t.owner == 0)
                for (int c : t.c) if (contested(c)) {
                    int threat = nodes[c].opp;
                    for (int w : nodes[c].nb) threat = ZONE_GUARD_SUM ? threat + nodes[w].opp : max(threat, nodes[w].opp);
                    need[c] = max(need[c], threat + 1);
                }
            for (int c = 0; c < n; c++) {
                if (need[c] == 0) continue;
                int avail = count(cells.begin(), cells.end(), c);
                for (int w : nodes[c].nb) avail += count(cells.begin(), cells.end(), w);
                if (avail < need[c]) continue;  // cannot be held: give it up
                int left = need[c];
                vector<int> from = {c};
                for (int w : nodes[c].nb) from.push_back(w);
                for (int f : from) while (left > 0) {
                    auto it = find(cells.begin(), cells.end(), f);
                    if (it == cells.end()) break;
                    cells.erase(it); guardFrom.push_back(f); guardTo.push_back(c); left--;
                }
            }
        }
        int bestCost = 4000;  // 4 x max distance + contested corners (ZONES), lower is better
        vector<int> moveFrom, moveTo;
        if (TARGET) targetPlan(tris, cells, moveFrom, moveTo);
        else if (cells.size() >= 3) {
            for (auto &t : tris) {
                if (!(t.owner != 0 && t.meCan)) continue;
                int perms[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
                for (auto &pm : perms) {
                    vector<int> sources, free_(cells), corners = {t.c[pm[0]], t.c[pm[1]], t.c[pm[2]]};
                    int cur = 0;
                    for (int target : corners) {
                        int idx = 0;
                        for (size_t i = 1; i < free_.size(); i++) if (nodes[target].dist[free_[i]] < nodes[target].dist[free_[idx]]) idx = i;
                        sources.push_back(free_[idx]); free_.erase(free_.begin() + idx);
                        cur = max(cur, nodes[sources.back()].dist[target]);
                    }
                    int key = 4 * cur;
                    if (ZONES && ZONE_PREFER) for (int c : t.c) key += contested(c);
                    if (key < bestCost) { bestCost = key; moveFrom = sources; moveTo = corners; }
                }
            }
        }
        if (GROWTH_MULTI && !TARGET && !moveFrom.empty()) {
            vector<int> freeCells(cells);
            for (int f : moveFrom) { auto it = find(freeCells.begin(), freeCells.end(), f); if (it != freeCells.end()) freeCells.erase(it); }
            vector<char> planned(n, 0);
            for (int c : moveTo) planned[c] = 1;
            while (true) {
                int bestKey = 1 << 30; vector<int> bf, bt;
                for (auto &t : tris) {
                    if (!(t.owner != 0 && t.meCan)) continue;
                    vector<int> need;
                    for (int c : t.c) if (!planned[c]) need.push_back(c);
                    if (need.empty() || need.size() > freeCells.size()) continue;
                    vector<int> fr(freeCells), from;
                    int key = 0;
                    for (int c : need) {  // nearest free unit per missing corner
                        int idx = 0;
                        for (size_t i = 1; i < fr.size(); i++) if (nodes[c].dist[fr[i]] < nodes[c].dist[fr[idx]]) idx = i;
                        key = max(key, nodes[c].dist[fr[idx]]);
                        from.push_back(fr[idx]); fr.erase(fr.begin() + idx);
                    }
                    if (ZONES && ZONE_PREFER) key = 4 * key + (int)need.size();
                    if (key < bestKey && key < 1000) { bestKey = key; bf = from; bt = need; }
                }
                if (bf.empty()) break;
                for (size_t k = 0; k < bf.size(); k++) {
                    moveFrom.push_back(bf[k]); moveTo.push_back(bt[k]); planned[bt[k]] = 1;
                    freeCells.erase(find(freeCells.begin(), freeCells.end(), bf[k]));
                }
            }
        }
        // Mutate
        vector<int> targets(cells.size(), -1);
        for (size_t i = 0; i < moveFrom.size(); i++)
            for (size_t j = 0; j < targets.size(); j++) if (targets[j] == -1 && cells[j] == moveFrom[i]) { targets[j] = moveTo[i]; break; }
        if (GOALS) {
            // demand: units a house still needs (corner of a capturable triangle I don't hold, or enemy-held house)
            vector<int> demand(n, 0);
            vector<char> mustLeave(n, 0);  // corner of a used triangle that my units keep from being recaptured
            for (auto &t : tris) {
                if (t.owner != 0 && t.meCan)
                    for (int c : t.c) if (nodes[c].my <= nodes[c].opp) demand[c] = max(demand[c], nodes[c].opp - nodes[c].my + 1);
                if (t.owner != 0 && !t.meCan) for (int c : t.c) if (nodes[c].my > 0) mustLeave[c] = 1;
            }
            if (GOAL_ENEMY) for (int h = 0; h < n; h++) if (nodes[h].opp > nodes[h].my) demand[h] = max(demand[h], nodes[h].opp - nodes[h].my + 1);
            for (size_t i = 0; i < targets.size(); i++) if (targets[i] >= 0) demand[targets[i]]--;
            if (GOALS == 2) formation(tris, cells, targets, mustLeave);
            for (size_t i = 0; i < targets.size(); i++) {
                if (targets[i] != -1) continue;
                int from = cells[i], goal = -1;
                for (int h = 0; h < n; h++) {
                    if (demand[h] <= 0 || (h == from && mustLeave[from])) continue;
                    if (goal < 0 || nodes[h].dist[from] < nodes[goal].dist[from]) goal = h;
                }
                if (goal >= 0 && nodes[goal].dist[from] < 1000) { targets[i] = goal; demand[goal]--; }
                else if (mustLeave[from]) { auto &nb = nodes[from].nb; targets[i] = nb[rnd(nb.size())]; }
                else targets[i] = from;
            }
        }
        for (size_t i = 0; i < targets.size(); i++) if (targets[i] == -1) {
            auto &nb = nodes[cells[i]].nb;
            targets[i] = WANDER ? nb[rnd(nb.size())] : cells[i];
        }
        double sc = score(tris, targets);
        for (int mut = 0; mut < MUTATIONS && !targets.empty(); mut++) {
            int idx = rnd(targets.size());
            int backup = targets[idx];
            auto &nb = nodes[cells[idx]].nb;
            int r = rnd(nb.size() + (WANDER ? 0 : 1));
            targets[idx] = r < (int)nb.size() ? nb[r] : cells[idx];
            double ns = score(tris, targets);
            if (WANDER && !(GOALS && GOAL_STRICT) ? ns >= sc : ns > sc) sc = ns; else targets[idx] = backup;
        }
        if (SAFE) {
            // where each unit ends this turn; re-route units whose house would have every neighbour held by more opponent units
            auto hopOf = [&](int from, int target) {
                if (from == target) return from;
                int best = -1;
                for (int v : nodes[from].nb) if (best < 0 || nodes[v].dist[target] < nodes[best].dist[target]) best = v;
                return best;
            };
            vector<int> after(n, 0), hop(cells.size());
            for (size_t i = 0; i < cells.size(); i++) { hop[i] = hopOf(cells[i], targets[i]); after[hop[i]]++; }
            auto endangered = [&](int d) {
                if (nodes[d].nb.empty()) return false;
                for (int w : nodes[d].nb) if (!(nodes[w].opp > after[w])) return false;
                return true;
            };
            for (int pass = 0; pass < 2; pass++)
                for (size_t i = 0; i < cells.size(); i++) {
                    if (!endangered(hop[i])) continue;
                    vector<int> alts = {cells[i]};
                    for (int v : nodes[cells[i]].nb) alts.push_back(v);
                    for (int c : alts) {
                        after[hop[i]]--; after[c]++;
                        if (!endangered(c)) { hop[i] = c; targets[i] = c; break; }
                        after[c]--; after[hop[i]]++;
                    }
                }
        }
        for (size_t i = 0; i < cells.size(); i++) solution += (i ? ";" : "") + move(cells[i], targets[i]);
        for (size_t i = 0; i < guardFrom.size(); i++) solution += ";" + move(guardFrom[i], guardTo[i]);
        int unitCount = cells.size();
        // spend the most threatened triangles first, keep SPAWN_MIN_TRIS of the safest ones
        vector<int> owned;
        for (int i = 0; i < tc; i++) if (tris[i].owner == 0) owned.push_back(i);
        auto danger = [&](int ti) { int d = 0; for (int v : neighborsOf(tris[ti])) d += nodes[v].opp; return d; };
        stable_sort(owned.begin(), owned.end(), [&](int a, int b) { return danger(a) > danger(b); });
        int spendable = turn < SPAWN_STOP_TURN ? max(0, (int)owned.size() - SPAWN_MIN_TRIS) : 0;
        for (int k = 0; k < spendable; k++) {
            auto &t = tris[owned[k]];
            if (unitCount++ < SPAWN_CAP) {
                vector<int> corners = {t.c[0], t.c[1], t.c[2]};
                stable_sort(corners.begin(), corners.end(), [&](int a, int b) {
                    int ca = count(targets.begin(), targets.end(), a), cb = count(targets.begin(), targets.end(), b);
                    if (ca != cb) return ca < cb;
                    return nodes[a].nb.size() > nodes[b].nb.size();
                });
                double best = -1e9; int spawn = corners[0], bestNext = 1 << 30;
                for (int c : corners) {
                    targets.push_back(c); double ts = score(tris, targets); targets.pop_back();
                    int next = 0;
                    if (GROWTH_SPAWN) {  // steps to the nearest corner of a triangle I can capture and do not hold
                        next = 1000;
                        for (auto &u : tris) if (u.owner != 0 && u.meCan) for (int x : u.c) if (nodes[x].my <= nodes[x].opp) next = min(next, nodes[x].dist[c]);
                    }
                    if (next < bestNext || (next == bestNext && ts > best)) { bestNext = next; best = ts; spawn = c; }
                }
                int o[2], m = 0; for (int c : t.c) if (c != spawn) o[m++] = c;
                solution += ";SPAWN " + to_string(spawn) + " " + to_string(o[0]) + " " + to_string(o[1]);
                targets.push_back(spawn);
            }
        }
        if (solution.empty()) solution = "WAIT";
        return solution;
    }
}
}  // namespace boss

#ifndef BOT3_NO_MAIN
int main() {
    boss::bossInit(cin);
    for (int turn = 1;; turn++) {
        string out = boss::bossTurn(cin, turn);
        if (out.empty()) break;
        cout << out << endl;
    }
}
#endif
#endif

// ---- parameters: every magic number of the bot, each overridable by an environment variable of the same name ----
#define PARAMS(X)                                                                                                     \
    X(DEPTH, 3)            /* turns looked ahead */                                                                  \
    X(BUDGET_MS, 35)       /* time per turn (online); the first turn gets FIRST_TURN_MS */                           \
    X(FIRST_TURN_MS, 500)                                                                                            \
    X(SPEEDUP, 1)          /* local runs are about 7x faster than CodinGame; sim/sim sets SPEEDUP=7 */              \
    X(W_SCORE, 1)          /* score difference */                                                                    \
    X(W_TRI, 10)           /* owned triangle difference */                                                           \
    X(W_UNIT, 12)          /* unit difference */                                                                     \
    X(W_CORNER, 1.5)       /* capturable triangle with k of its corners held: k*k */                                 \
    X(W_CORNER_OPP, 1.5)   /* same for the opponent, subtracted */                                                   \
    X(W_HOUSE, 2)          /* owned house difference */                                                              \
    X(W_THREAT, 8)         /* per unit of mine the opponent can surround next turn */                                \
    X(W_THREAT_OPP, 4)     /* per opponent unit I can surround next turn */                                          \
    X(W_INVADE, 1)         /* per opponent unit on my half of the map */                                             \
    X(W_PUSH, 0)           /* per unit of mine on the opponent's half */                                            \
    X(ENDGAME_TURNS, 30)   /* units count less over the last ENDGAME_TURNS turns, in proportion to turns left */    \
    X(ATK_MIN, 5)          /* attack an adjacent stack of at least this many units */                               \
    X(SPAWN_CAP, 60)       /* no spawning above this many units */                                                   \
    X(WIN_VALUE, 100000)   /* value of a won (or minus a lost) position */                                      \
    X(BOSS_DEPTH, 2)       /* bossplan: offered in the first BOSS_DEPTH turns of the tree */                        \
    X(BOSS_STEPS_ROOT, 10000) /* bossplan drift steps at the root */                                                \
    X(BOSS_STEPS_DEEP, 1000)  /* bossplan drift steps deeper in the tree */                                         \
    X(OPP_BOSS, 1)         /* bossplan: the opponent's first turn is predicted with the same logic from their side */ \
    X(ONLY_BOSS, 0)        /* debug: play the bossplan only (no tree) */                                           \
    X(TREE_SHARE, 0.3)     /* refine: share of the turn budget for the tree, the rest refines the chosen plan */     \
    X(REFINE_KICK, 2)      /* macros: random variables changed per iterated-local-search kick */                    \
    X(REFINE_MARGIN, 2)    /* refine: minimum evaluation gain to change a unit's step */                             \
    X(REFINE_DEPTH, 0)     /* refine: extra turns played with capture-with-spawning plans before evaluating */

#define DECLARE(name, value) static double name = value;
PARAMS(DECLARE)
static void loadParams() {
#define LOAD(name, value) if (const char *v = getenv(#name)) name = atof(v);
    PARAMS(LOAD)
}

static const int N = 50, MT = 160, MAX_TURNS = 200;

// ---- static map of the current turn ----
static int n, T;
static int hx[N], hy[N];
static uint64_t nbm[N];
static vector<int> nb[N];
static int dist_[N][N];
static signed char hop[N][N];   // next house from a toward b (referee: first neighbour by id on a shortest path)
static int tc[MT][3];
static uint64_t tnb[MT];        // houses adjacent to a corner (attack targets)
static int myHalf[N];           // 1 if the house is on my half of the map
static int myStartLeft = -1;

struct State {
    int u[2][N], rem[2][N];
    signed char own[MT], init[MT];
    bool can[2][MT];
    int score[2];
    int turn;
    bool killed;
};
struct Act { int type, p, a, b, c, d, tri; };  // type 0 attack (tri, target d), 1 move (a -> b, d units), 2 spawn (tri, on a)

// ---- rules (fast, fixed graph) ----
static inline bool canUse(const State &s, int t, int p, int cost) {
    return s.own[t] == p && s.init[t] == p && s.rem[p][tc[t][0]] >= cost && s.rem[p][tc[t][1]] >= cost && s.rem[p][tc[t][2]] >= cost;
}
static inline bool strict(const State &s, const Act &x) {
    if (x.type == 1) return x.a != x.b && s.rem[x.p][x.a] > 0;
    if (x.type == 2) return canUse(s, x.tri, x.p, 0);
    return canUse(s, x.tri, x.p, 1) && (tnb[x.tri] >> x.d & 1);
}
static inline void useTri(State &s, int t, int cost) {
    int p = s.own[t];
    for (int k = 0; k < 3; k++) { int v = tc[t][k]; int take = min(cost, s.u[p][v]); s.u[p][v] -= take; s.rem[p][v] -= take; }
    s.can[p][t] = false; s.own[t] = -1;
}
static inline void applyAct(State &s, const Act &x) {
    int p = x.p;
    if (x.type == 1) {
        int amount = min(x.d, s.rem[p][x.a]);
        int nx = hop[x.a][x.b];
        if (amount <= 0 || nx < 0) return;
        s.u[p][x.a] -= amount; s.rem[p][x.a] -= amount; s.u[p][nx] += amount;
    } else if (x.type == 2) {
        useTri(s, x.tri, 0); s.u[p][x.a]++;
    } else {
        useTri(s, x.tri, 1); s.u[1 - p][x.d] = 0; s.rem[1 - p][x.d] = 0;
    }
}
static inline uint64_t advMask(const State &s, int i) {
    uint64_t m = 0;
    for (int v = 0; v < n; v++) if (s.u[i][v] > s.u[1 - i][v]) m |= 1ULL << v;
    return m;
}
static inline int houseOwner(const State &s, int v, uint64_t a0, uint64_t a1) {
    if (nbm[v]) { if ((nbm[v] & ~a0) == 0) return 0; if ((nbm[v] & ~a1) == 0) return 1; }
    if (s.u[0][v] > s.u[1][v]) return 0;
    if (s.u[1][v] > s.u[0][v]) return 1;
    return -1;
}
static bool finalizeOnce(State &s) {
    memcpy(s.rem, s.u, sizeof s.u);
    for (int t = 0; t < T; t++) for (int i = 0; i < 2; i++) {
        if (s.own[t] != -1) s.can[i][t] = s.own[t] != i;
        else s.can[i][t] = s.can[i][t] || (s.u[i][tc[t][0]] == 0 && s.u[i][tc[t][1]] == 0 && s.u[i][tc[t][2]] == 0);
    }
    if (!s.killed) {
        s.killed = true;
        uint64_t a[2] = {advMask(s, 0), advMask(s, 1)};
        bool any = false;
        for (int i = 0; i < 2; i++) for (int v = 0; v < n; v++)
            if (s.u[i][v] > 0 && nbm[v] && (nbm[v] & ~a[1 - i]) == 0) { s.u[i][v] = 0; any = true; }
        if (any) return true;
    }
    uint64_t a0 = advMask(s, 0), a1 = advMask(s, 1);
    int own[N];
    for (int v = 0; v < n; v++) own[v] = houseOwner(s, v, a0, a1);
    bool any = false;
    for (int t = 0; t < T; t++) {
        int old = s.own[t];
        for (int p = 0; p < 2; p++)
            if (s.can[p][t] && own[tc[t][0]] == p && own[tc[t][1]] == p && own[tc[t][2]] == p) s.own[t] = p;
        if (s.own[t] != old) any = true;
    }
    if (any) return true;
    for (int t = 0; t < T; t++) { if (s.own[t] != -1) s.score[s.own[t]]++; s.init[t] = s.own[t]; }
    return false;
}
// one game turn: both players' actions, then surround kills, captures and scoring (referee order)
static void runTurn(State &s, vector<Act> tasks) {
    s.killed = false;
    vector<Act> keep, group, rest, toApply, leftover;
    while (true) {
        keep.clear();
        for (auto &x : tasks) if (strict(s, x)) keep.push_back(x);
        if (keep.empty()) break;
        int prio = 99;
        for (auto &x : keep) prio = min(prio, x.type);
        group.clear(); rest.clear();
        for (auto &x : keep) (x.type == prio ? group : rest).push_back(x);
        toApply.clear(); leftover.clear();
        for (int p = 0; p < 2; p++) {
            bool stop = false;
            for (auto &x : group) {
                if (x.p != p) continue;
                if (stop) { leftover.push_back(x); continue; }
                if (!strict(s, x)) continue;
                toApply.push_back(x);
                if (prio == 0) stop = true;  // one attack per player per frame
            }
        }
        for (auto &x : toApply) { if (prio != 0 && !strict(s, x)) continue; applyAct(s, x); }
        tasks = rest;
        tasks.insert(tasks.end(), leftover.begin(), leftover.end());
    }
    while (finalizeOnce(s)) {}
    s.turn++;
}

// units of player p that player q could surround next turn (each neighbour of their house checked on its own)
static int threatened(const State &s, int p) {
    const int *u0 = s.u[p], *u1 = s.u[1 - p];
    int total = 0;
    for (int h = 0; h < n; h++) {
        if (u0[h] == 0 || !nbm[h]) continue;
        bool all = true;
        for (uint64_t m = nbm[h]; m && all; m &= m - 1) {
            int w = __builtin_ctzll(m);
            if (u1[w] > u0[w]) continue;
            int need = u0[w] - u1[w] + 1, avail = 0;
            for (uint64_t z = nbm[w]; z; z &= z - 1) { int x = __builtin_ctzll(z); if (x != h) avail += u1[x]; }
            if (avail < need) all = false;
        }
        if (all) total += u0[h];
    }
    return total;
}

// ---- plan generators: one whole-army plan for player p ----
enum Mode { SPAWN = 1, ADVANCE = 2, KILL = 4, DEFEND = 8 };

static vector<Act> plan(const State &s, int p, int mode) {
    int q = 1 - p;
    vector<Act> acts;
    int freeU[N];
    for (int v = 0; v < n; v++) freeU[v] = s.u[p][v];
    vector<char> triUsed(T, 0);
    uint64_t a0 = advMask(s, 0), a1 = advMask(s, 1);
    int own[N];
    for (int v = 0; v < n; v++) own[v] = houseOwner(s, v, a0, a1);
    auto move = [&](int from, int to, int k) { if (from != to && k > 0) acts.push_back({1, p, from, to, 0, k, -1}); };

    // attacks: an owned triangle kills the largest adjacent enemy stack if big enough
    for (int t = 0; t < T; t++) {
        if (!canUse(s, t, p, 1)) continue;
        int best = -1;
        for (uint64_t m = tnb[t]; m; m &= m - 1) { int w = __builtin_ctzll(m); if (best < 0 || s.u[q][w] > s.u[q][best]) best = w; }
        if (best >= 0 && s.u[q][best] >= ATK_MIN) {
            acts.push_back({0, p, tc[t][0], tc[t][1], tc[t][2], best, t});
            triUsed[t] = 1;
            for (int k = 0; k < 3; k++) freeU[tc[t][k]] = max(0, freeU[tc[t][k]] - 1);
        }
    }

    // kill: take the majority on every neighbour of the largest enemy stack we can surround this turn
    if (mode & KILL) {
        vector<int> order;
        for (int e = 0; e < n; e++) if (s.u[q][e] > 0 && nbm[e]) order.push_back(e);
        sort(order.begin(), order.end(), [&](int x, int y) { return s.u[q][x] > s.u[q][y]; });
        for (int e : order) {
            int f[N]; memcpy(f, freeU, sizeof f);
            vector<Act> mv;
            bool ok = true;
            for (int w : nb[e]) {
                int need = s.u[q][w] + 1;
                int here = min(f[w], need); f[w] -= here; need -= here;
                for (int z : nb[w]) {
                    if (need == 0) break;
                    if (z == e || (nbm[e] >> z & 1) || f[z] == 0) continue;
                    int take = min(f[z], need); f[z] -= take; need -= take;
                    mv.push_back({1, p, z, w, 0, take, -1});
                }
                if (need > 0) { ok = false; break; }
            }
            if (!ok) continue;
            memcpy(freeU, f, sizeof f);
            acts.insert(acts.end(), mv.begin(), mv.end());
            break;
        }
    }

    // defend: my stacks the opponent can surround next turn step to the neighbour where they are strongest
    if (mode & DEFEND) {
        State one = s;
        for (int h = 0; h < n; h++) {
            if (freeU[h] == 0 || !nbm[h]) continue;
            memset(one.u[p], 0, sizeof one.u[p]);
            one.u[p][h] = s.u[p][h];
            for (int w : nb[h]) one.u[p][w] = s.u[p][w];
            if (threatened(one, p) == 0) continue;
            int bestX = -1, bestMargin = -1000;
            for (int x : nb[h]) { int margin = freeU[h] + s.u[p][x] - s.u[q][x]; if (margin > bestMargin) { bestMargin = margin; bestX = x; } }
            if (bestX >= 0) { move(h, bestX, freeU[h]); freeU[h] = 0; }
        }
    }

    // captures: complete as many capturable triangles as free units allow, nearest first
    vector<char> planned(n, 0);
    while (true) {
        int bt = -1, bestKey = 1 << 30;
        vector<pair<int, int>> bestTake;  // (from, to) per unit
        for (int t = 0; t < T; t++) {
            if (s.own[t] == p || !s.can[p][t] || triUsed[t]) continue;
            int f[N]; memcpy(f, freeU, sizeof f);
            vector<pair<int, int>> take;
            int key = 0; bool ok = true;
            for (int k = 0; k < 3 && ok; k++) {
                int c = tc[t][k];
                if (planned[c]) continue;
                if (own[c] == p && s.u[p][c] == 0) continue;  // held through its neighbours
                int need = s.u[q][c] + 1;
                int here = min(f[c], need); f[c] -= here; need -= here;
                while (need > 0) {
                    int bu = -1;
                    for (int v = 0; v < n; v++) if (f[v] > 0 && dist_[v][c] < 1000 && (bu < 0 || dist_[v][c] < dist_[bu][c])) bu = v;
                    if (bu < 0) { ok = false; break; }
                    f[bu]--; need--;
                    take.push_back({bu, c});
                    key = max(key, dist_[bu][c]);
                }
            }
            if (!ok) continue;
            key = key * 8 + (int)take.size();
            if (key < bestKey) { bestKey = key; bt = t; bestTake = take; }
        }
        if (bt < 0) break;
        for (int k = 0; k < 3; k++) {
            int c = tc[bt][k];
            if (planned[c]) continue;
            planned[c] = 1;
            int keepHere = min(freeU[c], s.u[q][c] + 1);
            freeU[c] -= keepHere;
        }
        for (auto &m : bestTake) { freeU[m.first]--; move(m.first, m.second, 1); }
        if (bestTake.empty()) break;  // only free captures left (already held): stop
    }

    // idle units: leave corners of used triangles (they block recapture), advance, or stay
    vector<char> leave(n, 0);
    for (int t = 0; t < T; t++) if ((s.own[t] == -1 && !s.can[p][t]) || triUsed[t]) for (int k = 0; k < 3; k++) leave[tc[t][k]] = 1;
    int enemyNear[N];
    for (int v = 0; v < n; v++) {
        enemyNear[v] = -1;
        for (int e = 0; e < n; e++) if (s.u[q][e] > 0 && dist_[v][e] < 1000 && (enemyNear[v] < 0 || dist_[v][e] < dist_[v][enemyNear[v]])) enemyNear[v] = e;
    }
    for (int v = 0; v < n; v++) {
        if (freeU[v] == 0) continue;
        if (leave[v] && !planned[v]) {
            int to = -1;
            for (int w : nb[v]) if (!leave[w]) { to = w; break; }
            if (to < 0 && !nb[v].empty()) to = nb[v][0];
            if (to >= 0) { move(v, to, freeU[v]); freeU[v] = 0; continue; }
        }
        if ((mode & ADVANCE) && enemyNear[v] >= 0 && enemyNear[v] != v) { move(v, enemyNear[v], freeU[v]); freeU[v] = 0; }
    }

    // spawns: every usable triangle, on the corner nearest a capturable corner I do not hold
    if (mode & SPAWN) {
        int units = 0;
        for (int v = 0; v < n; v++) units += s.u[p][v];
        for (int t = 0; t < T && units < SPAWN_CAP; t++) {
            if (triUsed[t] || !canUse(s, t, p, 0)) continue;
            int best = tc[t][0], bestD = 1 << 30;
            for (int k = 0; k < 3; k++) {
                int c = tc[t][k], d = 1000;
                for (int u = 0; u < T; u++) if (s.own[u] != p && s.can[p][u]) for (int j = 0; j < 3; j++) if (own[tc[u][j]] != p) d = min(d, dist_[c][tc[u][j]]);
                if (d < bestD) { bestD = d; best = c; }
            }
            acts.push_back({2, p, best, 0, 0, 0, t});
            triUsed[t] = 1;
            units++;
        }
    }
    return acts;
}

// ---- evaluation from my side (player 0) ----
static double evaluate(const State &s) {
    int tris[2] = {0, 0}, units[2] = {0, 0};
    for (int t = 0; t < T; t++) if (s.own[t] >= 0) tris[s.own[t]]++;
    for (int v = 0; v < n; v++) { units[0] += s.u[0][v]; units[1] += s.u[1][v]; }
    for (int p = 0; p < 2; p++) if ((units[p] == 0 && tris[p] == 0) || tris[1 - p] >= T * 0.8) return p == 0 ? -WIN_VALUE : WIN_VALUE;
    int left = MAX_TURNS - s.turn;
    double unitScale = min(1.0, max(0.0, (double)left) / ENDGAME_TURNS);
    double v = W_SCORE * (s.score[0] - s.score[1]) + W_TRI * (tris[0] - tris[1]) + W_UNIT * unitScale * (units[0] - units[1]);
    uint64_t a0 = advMask(s, 0), a1 = advMask(s, 1);
    int own[N], houses = 0, invade = 0, push = 0;
    for (int h = 0; h < n; h++) {
        own[h] = houseOwner(s, h, a0, a1);
        houses += own[h] == 0 ? 1 : own[h] == 1 ? -1 : 0;
        if (myHalf[h]) invade += s.u[1][h]; else push += s.u[0][h];
    }
    v += W_HOUSE * houses - W_INVADE * invade + W_PUSH * push;
    for (int t = 0; t < T; t++) {
        const int *c = tc[t];
        if (s.own[t] != 0 && s.can[0][t]) { int k = (own[c[0]] == 0) + (own[c[1]] == 0) + (own[c[2]] == 0); v += W_CORNER * k * k; }
        if (s.own[t] != 1 && s.can[1][t]) { int k = (own[c[0]] == 1) + (own[c[1]] == 1) + (own[c[2]] == 1); v -= W_CORNER_OPP * k * k; }
    }
    v -= W_THREAT * unitScale * threatened(s, 0);
    v += W_THREAT_OPP * unitScale * threatened(s, 1);
    return v;
}

// ---- 3-turn tree: my plans as branches, the opponent answers with its capture-with-spawning plan ----
static const int MODES[] = {SPAWN, 0, SPAWN | KILL, SPAWN | DEFEND, SPAWN | ADVANCE};
static const int NMODES = sizeof MODES / sizeof MODES[0];  // option NMODES is the bossplan (bot_v2_bossplan)
static vector<short> triIdx;  // sorted corners a*2500+b*50+c -> triangle index

#if BOT_V2_BOSSPLAN
// the position as the referee would send it to player p, for bot3's planner
static string render(const State &s, int p) {
    ostringstream o;
    o << s.score[p] << " " << s.score[1 - p] << "\n";
    for (int v = 0; v < n; v++) o << v << " " << s.u[p][v] << " " << s.u[1 - p][v] << "\n";
    int pc = 0;
    for (int v = 0; v < n; v++) for (int w : nb[v]) pc += w > v;
    o << pc << "\n";
    for (int v = 0; v < n; v++) for (int w : nb[v]) if (w > v) o << v << " " << w << "\n";
    o << T << "\n";
    for (int t = 0; t < T; t++)
        o << tc[t][0] << " " << tc[t][1] << " " << tc[t][2] << " " << (s.own[t] == -1 ? -1 : s.own[t] == p ? 0 : 1) << " " << s.can[p][t] << " " << s.can[1 - p][t] << "\n";
    o << "0\n";
    return o.str();
}
static int triOf(int a, int b, int c) {
    if (a > b) swap(a, b); if (b > c) swap(b, c); if (a > b) swap(a, b);
    return triIdx[a * 2500 + b * 50 + c];
}
static vector<Act> bossPlan(const State &s, int p, int steps) {
    boss::MUTATIONS = steps;
    istringstream in(render(s, p));
    string line = boss::bossTurn(in, s.turn), cmd;
    vector<Act> acts;
    stringstream ss(line);
    while (getline(ss, cmd, ';')) {
        istringstream cs(cmd); string k; cs >> k;
        int a, b, c, d;
        if (k == "MOVE" && cs >> a >> b >> d) acts.push_back({1, p, a, b, 0, d, -1});
        else if (k == "SPAWN" && cs >> a >> b >> c) { int t = triOf(a, b, c); if (t >= 0) acts.push_back({2, p, a, b, c, 0, t}); }
        else if (k == "ATTACK" && cs >> a >> b >> c >> d) { int t = triOf(a, b, c); if (t >= 0) acts.push_back({0, p, a, b, c, d, t}); }
    }
    return acts;
}
#endif
static vector<Act> rootBossMine, rootBossOpp;  // bossplan at the root, computed once per turn
static chrono::steady_clock::time_point t0;
static double budgetMs;
static bool timeUp;
static long long nodes;
static int bestMode;  // index into MODES of the chosen root plan (debug)

static bool sameActs(const vector<Act> &x, const vector<Act> &y) {
    if (x.size() != y.size()) return false;
    for (size_t i = 0; i < x.size(); i++)
        if (x[i].type != y[i].type || x[i].a != y[i].a || x[i].b != y[i].b || x[i].d != y[i].d || x[i].tri != y[i].tri) return false;
    return true;
}
static double search(const State &s, int depth, int ply, vector<Act> *bestOut) {
    if (depth == 0 || s.turn > MAX_TURNS) return evaluate(s);
    if (chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count() > budgetMs) { timeUp = true; return evaluate(s); }
    vector<Act> opp = BOT_V2_BOSSPLAN && OPP_BOSS && ply == 0 ? rootBossOpp : plan(s, 1, SPAWN);
    vector<vector<Act>> tried;
    double best = -1e18;
    int options = NMODES + (BOT_V2_BOSSPLAN && ply < BOSS_DEPTH ? 1 : 0);
    for (int mi = 0; mi < options; mi++) {
        vector<Act> mine;
        if (mi < NMODES) mine = plan(s, 0, MODES[mi]);
#if BOT_V2_BOSSPLAN
        else mine = ply == 0 ? rootBossMine : bossPlan(s, 0, BOSS_STEPS_DEEP);
#endif
        bool dup = false;
        for (auto &t : tried) dup |= sameActs(t, mine);
        if (dup) continue;
        tried.push_back(mine);
        State c = s;
        vector<Act> all = mine;
        all.insert(all.end(), opp.begin(), opp.end());
        runTurn(c, all);
        nodes++;
        double v = search(c, depth - 1, ply + 1, nullptr);
        if (v > best) { best = v; if (bestOut) { *bestOut = mine; bestMode = mi; } }
        if (timeUp) break;
    }
    return best;
}

#if BOT_V2_REFINE
// unit-by-unit refinement of the chosen plan: every unit's step (stay or a neighbour) can change; each change is scored
// by simulating the turn against the predicted opponent move (plus REFINE_DEPTH turns of capture-with-spawning plans)
static long long refineChanges;
#ifndef BOT_V2_MACROS
#define BOT_V2_MACROS 0
#endif
// with BOT_V2_MACROS the refinement also varies triangle actions, tries kill and defence group moves and spends the
// rest of the time on random kicks (iterated local search)
struct RVar { int kind, house, tri; vector<int> opts; int cur; };  // kind 0 unit (opts: destination), 1 triangle
                                                                     // (opts: -1 none, corner = spawn, 1000+w attack w)
static vector<Act> refine(const State &s, const vector<Act> &start, const vector<Act> &opp, double endMs) {
    vector<Act> fixedActs;
    int assigned[N][N] = {};  // units sent from house a to neighbour b by the plan
    int triAct[MT];
    for (int t = 0; t < T; t++) triAct[t] = -1;
    for (auto &x : start) {
        if (x.type == 1) { int nx = hop[x.a][x.b]; if (nx >= 0) assigned[x.a][nx] += x.d; }
        else if (BOT_V2_MACROS) triAct[x.tri] = x.type == 2 ? x.a : 1000 + x.d;
        else fixedActs.push_back(x);
    }
    vector<RVar> vars;
    for (int h = 0; h < n; h++) {
        int left[N]; for (int w = 0; w < n; w++) left[w] = assigned[h][w];
        for (int k = 0; k < s.rem[0][h]; k++) {
            int dest = h;
            for (int w : nb[h]) if (left[w] > 0) { left[w]--; dest = w; break; }
            RVar v{0, h, -1, {h}, 0};
            for (int w : nb[h]) v.opts.push_back(w);
            v.cur = find(v.opts.begin(), v.opts.end(), dest) - v.opts.begin();
            vars.push_back(v);
        }
    }
    if (BOT_V2_MACROS)
        for (int t = 0; t < T; t++) {
            if (!canUse(s, t, 0, 0)) continue;
            RVar v{1, -1, t, {-1, tc[t][0], tc[t][1], tc[t][2]}, 0};
            if (canUse(s, t, 0, 1))
                for (uint64_t m = tnb[t]; m; m &= m - 1) { int w = __builtin_ctzll(m); if (s.u[1][w] > 0) v.opts.push_back(1000 + w); }
            for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == triAct[t]) v.cur = o;
            vars.push_back(v);
        }
    auto build = [&]() {
        vector<Act> acts = fixedActs;
        int cnt[N][N] = {};
        for (auto &v : vars) {
            int o = v.opts[v.cur];
            if (v.kind == 0) { if (o != v.house) cnt[v.house][o]++; }
            else if (o >= 1000) acts.push_back({0, 0, tc[v.tri][0], tc[v.tri][1], tc[v.tri][2], o - 1000, v.tri});
            else if (o >= 0) acts.push_back({2, 0, o, 0, 0, 0, v.tri});
        }
        for (int a = 0; a < n; a++) for (int w : nb[a]) if (cnt[a][w]) acts.push_back({1, 0, a, w, 0, cnt[a][w], -1});
        return acts;
    };
    auto score = [&]() {
        State c = s;
        vector<Act> all = build();
        all.insert(all.end(), opp.begin(), opp.end());
        runTurn(c, all);
        for (int k = 0; k < REFINE_DEPTH && c.turn <= MAX_TURNS; k++) {
            vector<Act> next = plan(c, 0, SPAWN), o = plan(c, 1, SPAWN);
            next.insert(next.end(), o.begin(), o.end());
            runTurn(c, next);
        }
        return evaluate(c);
    };
    auto timeLeft = [&]() { return chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count() < endMs; };
    static mt19937 rng(11);
    vector<int> order(vars.size());
    for (size_t i = 0; i < order.size(); i++) order[i] = i;
    auto climb = [&](double &cur) {  // first-improvement passes until no change or time is up
        bool improved = true;
        while (improved && timeLeft()) {
            improved = false;
            shuffle(order.begin(), order.end(), rng);
            for (int i : order) {
                if (!timeLeft()) return;
                int keep = vars[i].cur, bestOpt = keep;
                double bv = cur;
                for (int o = 0; o < (int)vars[i].opts.size(); o++) {
                    if (o == keep) continue;
                    vars[i].cur = o;
                    double v = score();
                    if (v > bv + REFINE_MARGIN) { bv = v; bestOpt = o; }
                }
                vars[i].cur = bestOpt;
                if (bestOpt != keep) { cur = bv; improved = true; refineChanges++; }
            }
        }
    };
    double best = score();
    climb(best);
    if (!BOT_V2_MACROS || vars.empty()) return build();
    // group moves: surround an enemy stack, or escape / reinforce for a stack of mine the opponent can surround
    auto macros = [&]() {
        vector<vector<pair<int, int>>> out;  // (var, option)
        int after[N] = {};
        for (auto &v : vars) if (v.kind == 0) after[v.opts[v.cur]]++;
        auto optOf = [&](const RVar &v, int dest) { for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == dest) return o; return -1; };
        for (int e = 0; e < n; e++) {  // kill e
            if (s.u[1][e] == 0 || !nbm[e]) continue;
            vector<pair<int, int>> m; vector<char> used(vars.size(), 0); bool ok = true;
            for (int w : nb[e]) {
                int deficit = s.u[1][w] + 1 - after[w];
                for (size_t i = 0; i < vars.size() && deficit > 0; i++) {
                    auto &v = vars[i];
                    int d = v.kind == 0 ? v.opts[v.cur] : -1;
                    if (v.kind != 0 || used[i] || d == w || (nbm[e] >> d & 1) || d == e) continue;
                    int o = optOf(v, w);
                    if (o >= 0) { m.push_back({(int)i, o}); used[i] = 1; deficit--; }
                }
                if (deficit > 0) { ok = false; break; }
            }
            if (ok && !m.empty()) out.push_back(m);
        }
        State one = s;
        for (int h = 0; h < n; h++) {  // defend my stack at h (after the plan)
            if (after[h] == 0 || !nbm[h]) continue;
            memset(one.u[0], 0, sizeof one.u[0]);
            one.u[0][h] = after[h];
            for (int w : nb[h]) one.u[0][w] = after[w];
            if (threatened(one, 0) == 0) continue;
            for (int x : nb[h]) {  // escape to x
                vector<pair<int, int>> m;
                for (size_t i = 0; i < vars.size(); i++) {
                    auto &v = vars[i];
                    if (v.kind != 0 || v.opts[v.cur] != h) continue;
                    int o = optOf(v, v.house == h ? x : v.house);
                    if (o >= 0) m.push_back({(int)i, o});
                }
                if (!m.empty()) out.push_back(m);
            }
            for (int w : nb[h]) {  // reinforce w
                int avail = 0;
                for (int z : nb[w]) if (z != h) avail += s.u[1][z];
                int deficit = s.u[1][w] + avail + 1 - after[w];
                if (deficit <= 0) continue;
                vector<pair<int, int>> m;
                for (size_t i = 0; i < vars.size() && deficit > 0; i++) {
                    auto &v = vars[i];
                    if (v.kind != 0) continue;
                    int d = v.opts[v.cur];
                    if (d == w || d == h || (nbm[h] >> d & 1)) continue;
                    int o = optOf(v, w);
                    if (o >= 0) { m.push_back({(int)i, o}); deficit--; }
                }
                if (deficit == 0) out.push_back(m);
            }
        }
        return out;
    };
    vector<int> saved(vars.size());
    for (auto &m : macros()) {
        if (!timeLeft()) break;
        for (size_t i = 0; i < vars.size(); i++) saved[i] = vars[i].cur;
        for (auto &a : m) vars[a.first].cur = a.second;
        double v = score();
        if (v > best + REFINE_MARGIN) { best = v; climb(best); }
        else for (size_t i = 0; i < vars.size(); i++) vars[i].cur = saved[i];
    }
    vector<int> bestCur(vars.size());
    for (size_t i = 0; i < vars.size(); i++) bestCur[i] = vars[i].cur;
    while (timeLeft()) {  // iterated local search: kick, climb, keep if better
        auto ms = rng() % 2 ? macros() : vector<vector<pair<int, int>>>();
        if (!ms.empty()) for (auto &a : ms[rng() % ms.size()]) vars[a.first].cur = a.second;
        else for (int k = 0; k < REFINE_KICK; k++) { auto &v = vars[rng() % vars.size()]; v.cur = rng() % v.opts.size(); }
        double cur = score();
        climb(cur);
        if (cur > best + REFINE_MARGIN) { best = cur; for (size_t i = 0; i < vars.size(); i++) bestCur[i] = vars[i].cur; }
        for (size_t i = 0; i < vars.size(); i++) vars[i].cur = bestCur[i];
    }
    return build();
}
#endif

// ---- input, setup, output ----
static void setupStatic(const State &s) {
    for (int v = 0; v < n; v++) { nbm[v] = 0; for (int w : nb[v]) nbm[v] |= 1ULL << w; }
    for (int b = 0; b < n; b++) {
        int d[N]; for (int i = 0; i < n; i++) d[i] = 1000;
        int q[N], qh = 0, qt = 0; q[qt++] = b; d[b] = 0;
        while (qh < qt) { int x = q[qh++]; for (int w : nb[x]) if (d[w] == 1000) { d[w] = d[x] + 1; q[qt++] = w; } }
        for (int a = 0; a < n; a++) {
            dist_[a][b] = d[a];
            hop[a][b] = -1;
            for (int w : nb[a]) if (d[w] < d[a]) { hop[a][b] = w; break; }
        }
    }
    triIdx.assign(N * 2500, -1);
    for (int t = 0; t < T; t++) {
        tnb[t] = nbm[tc[t][0]] | nbm[tc[t][1]] | nbm[tc[t][2]];
        int k[3] = {tc[t][0], tc[t][1], tc[t][2]}; sort(k, k + 3);
        triIdx[k[0] * 2500 + k[1] * 50 + k[2]] = t;
    }
    if (myStartLeft < 0) {  // my half: the side where my first units stand
        double cx = 0, mx = 0; int k = 0;
        for (int v = 0; v < n; v++) { cx += hx[v]; if (s.u[0][v] > 0) { mx += hx[v]; k++; } }
        cx /= n; myStartLeft = k && mx / k < cx;
        for (int v = 0; v < n; v++) myHalf[v] = myStartLeft ? hx[v] < cx : hx[v] >= cx;
    }
}

static string commands(const vector<Act> &acts) {
    string out;
    for (auto &x : acts) {
        if (!out.empty()) out += ";";
        if (x.type == 1) out += "MOVE " + to_string(x.a) + " " + to_string(x.b) + " " + to_string(x.d);
        else if (x.type == 2) {
            int o[2], m = 0; for (int k = 0; k < 3; k++) if (tc[x.tri][k] != x.a) o[m++] = tc[x.tri][k];
            out += "SPAWN " + to_string(x.a) + " " + to_string(o[0]) + " " + to_string(o[1]);
        } else out += "ATTACK " + to_string(tc[x.tri][0]) + " " + to_string(tc[x.tri][1]) + " " + to_string(tc[x.tri][2]) + " " + to_string(x.d);
    }
    return out.empty() ? "WAIT" : out;
}

int main() {
    loadParams();
    cin >> n;
    for (int i = 0; i < n; i++) { int id; cin >> id; cin >> hx[id] >> hy[id]; }
#if BOT_V2_BOSSPLAN
    {
        ostringstream o; o << n << "\n";
        for (int i = 0; i < n; i++) o << i << " " << hx[i] << " " << hy[i] << "\n";
        istringstream in(o.str()); boss::bossInit(in);
    }
#endif
    for (int turn = 1;; turn++) {
        State s{};
        if (!(cin >> s.score[0] >> s.score[1])) break;
        t0 = chrono::steady_clock::now();
        for (int i = 0; i < n; i++) { int id; cin >> id; cin >> s.u[0][id] >> s.u[1][id]; nb[id].clear(); }
        memcpy(s.rem, s.u, sizeof s.u);
        int pc; cin >> pc;
        for (int i = 0; i < pc; i++) { int a, b; cin >> a >> b; nb[a].push_back(b); nb[b].push_back(a); }
        for (int i = 0; i < n; i++) sort(nb[i].begin(), nb[i].end());
        cin >> T;
        for (int t = 0; t < T; t++) {
            int o, mc, oc; cin >> tc[t][0] >> tc[t][1] >> tc[t][2] >> o >> mc >> oc;
            if (t < MT) { s.own[t] = o; s.init[t] = o; s.can[0][t] = mc; s.can[1][t] = oc; }
        }
        T = min(T, MT);
        int lc; cin >> lc; for (int i = 0; i < lc; i++) { int a, b; cin >> a >> b; }
        s.turn = turn;
        setupStatic(s);
        double turnMs = (turn == 1 ? FIRST_TURN_MS : BUDGET_MS) / SPEEDUP;
        budgetMs = BOT_V2_REFINE ? turnMs * TREE_SHARE : turnMs;
        vector<Act> best = plan(s, 0, SPAWN), found;
#if BOT_V2_BOSSPLAN
        rootBossMine = bossPlan(s, 0, BOSS_STEPS_ROOT);
        if (OPP_BOSS) rootBossOpp = bossPlan(s, 1, BOSS_STEPS_ROOT);
        best = rootBossMine;
        if (ONLY_BOSS) { cout << commands(best) << endl; continue; }
#endif
        nodes = 0;
        for (int depth = 1; depth <= DEPTH; depth++) {  // iterative deepening: keep the deepest finished result
            timeUp = false;
            search(s, depth, 0, &found);
            if (timeUp) break;
            best = found;
        }
#if BOT_V2_REFINE
        {
            vector<Act> opp = BOT_V2_BOSSPLAN && OPP_BOSS ? rootBossOpp : plan(s, 1, SPAWN);
            best = refine(s, best, opp, turnMs);
        }
#endif
#ifdef CG_DEBUG
        cerr << "turn " << turn << " mode " << bestMode << " nodes " << nodes << " ms " << chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count() << endl;
#endif
        cout << commands(best) << endl;
    }
}
