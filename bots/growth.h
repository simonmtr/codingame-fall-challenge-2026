#pragma once
// growth: the growth loop of our ladder bot (bot3 logic with GROWTH on, as in bot9 / ref-ladder's base plan), as a
// class with per-instance state so it can run in the arena and batch engine (many games per process).
// Generated from bot3.cpp by a script (wrap the mutable globals in struct Planner); do not edit by hand, regenerate.
// Use: Planner pl; pl.init(<initial input>); string cmds = pl.turn(<one turn of input, any player's view>, turn);
// growthTasks() turns those commands into engine tasks for the given player.
#include "../sim/engine.h"
#include <queue>

namespace growth {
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
#define BOT3_GROWTH_DEFAULT 1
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
struct Planner {
vector<Node> nodes;
vector<int> distSig;  // paths of the last distance computation
mt19937 rng{0};
int mutLimit = 0;  // > 0: overrides MUTATIONS for this planner (opening rollouts)
int rnd(int n) { return rng() % n; }

bool ccw(const Node &a, const Node &b, const Node &c) { return (c.y - a.y) * (b.x - a.x) > (b.y - a.y) * (c.x - a.x); }
bool isCrossing(int a1, int b1, int a2, int b2) {
    int s[4] = {a1, b1, a2, b2};
    sort(s, s + 4);
    if (unique(s, s + 4) - s < 4) return false;
    auto &A = nodes[a1], &B = nodes[b1], &C = nodes[a2], &D = nodes[b2];
    return ccw(A, C, D) != ccw(B, C, D) && ccw(A, B, A) != ccw(A, B, D);
}
bool canConnect(int a, int to) {
    double dx = nodes[a].x - nodes[to].x, dy = nodes[a].y - nodes[to].y;
    if (sqrt(dx * dx + dy * dy) > 400) return false;
    for (auto &n2a : nodes) for (int n2b : n2a.nb) if (isCrossing(a, to, n2a.id, n2b)) return false;
    return true;
}
string move(int from, int target) {
    if (from == target) return "";
    int best = -1;
    for (int v : nodes[from].nb) if (best < 0 || nodes[v].dist[target] < nodes[best].dist[target]) best = v;
    return "MOVE " + to_string(from) + " " + to_string(best) + " 1";
}
double score(const vector<Tri> &tris, const vector<int> &moveTo) {
    double r = 0; int cnt[50] = {};
    for (int t : moveTo) cnt[t]++;
    for (auto &t : tris) {
        if (t.meCan && cnt[t.c[0]] > 0 && cnt[t.c[1]] > 0 && cnt[t.c[2]] > 0) r++;
        else if (t.owner != 0 && !t.meCan && cnt[t.c[0]] == 0 && cnt[t.c[1]] == 0 && cnt[t.c[2]] == 0) r += 0.5;
    }
    return r;
}

int n;

// Greedy formation: choose houses S to hold so that S plus the houses whose neighbours are all in S cover as many
// triangle corners as possible (sum of covered corners squared per triangle), per walking distance of the units.
// Assigns idle units (targets == -1) to the chosen houses.
// minimum-cost assignment of rows to distinct columns (rows <= cols), cost[r][c]; returns the column of each row
vector<int> hungarian(const vector<vector<int>> &cost) {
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
void targetPlan(const vector<Tri> &tris, const vector<int> &cells, vector<int> &moveFrom, vector<int> &moveTo) {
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

void formation(const vector<Tri> &tris, const vector<int> &cells, vector<int> &targets, const vector<char> &mustLeave) {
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

void bossInit(istream &cin) {
    cin >> n;
    nodes.resize(n);
    for (int i = 0; i < n; i++) { int id; cin >> id; nodes[id].id = id; cin >> nodes[id].x >> nodes[id].y; }
}
// one turn of the boss-derived logic: parses one turn of input from `cin`, returns the command line ("" at end of input)
string bossTurn(istream &cin, int turn) {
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
        {  // hop distances only when the paths changed (speed; same result)
            vector<int> sig; for (auto &nd : nodes) { sig.push_back(-1); sig.insert(sig.end(), nd.nb.begin(), nd.nb.end()); }
            if (sig != distSig) {
                distSig.swap(sig);
                int q[64];
                for (auto &nd : nodes) {
                    for (int i = 0; i < 50; i++) nd.dist[i] = 1000;
                    int qh = 0, qt = 0; q[qt++] = nd.id; nd.dist[nd.id] = 0;
                    while (qh < qt) { int c = q[qh++]; for (int v : nodes[c].nb) if (nd.dist[v] == 1000) { nd.dist[v] = nd.dist[c] + 1; q[qt++] = v; } }
                }
            }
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
        {  // incremental score(): only triangles at the changed houses (speed; exact, same decisions)
            int cnt[50] = {};
            for (int t : targets) cnt[t]++;
            static thread_local vector<int> triAt[50];
            for (int h = 0; h < 50; h++) triAt[h].clear();
            for (int i = 0; i < (int)tris.size(); i++) for (int c : tris[i].c) triAt[c].push_back(i);
            auto val = [&](const Tri &t) -> double {
                if (t.meCan && cnt[t.c[0]] > 0 && cnt[t.c[1]] > 0 && cnt[t.c[2]] > 0) return 1;
                if (t.owner != 0 && !t.meCan && cnt[t.c[0]] == 0 && cnt[t.c[1]] == 0 && cnt[t.c[2]] == 0) return 0.5;
                return 0;
            };
            int touched[64], nt;
            for (int mut = 0; mut < (mutLimit > 0 ? mutLimit : MUTATIONS) && !targets.empty(); mut++) {
                int idx = rnd(targets.size());
                int backup = targets[idx];
                auto &nb = nodes[cells[idx]].nb;
                int r = rnd(nb.size() + (WANDER ? 0 : 1));
                int nw = r < (int)nb.size() ? nb[r] : cells[idx];
                targets[idx] = nw;
                double ns = sc;
                if (nw != backup) {
                    nt = 0;
                    for (int i : triAt[backup]) touched[nt++] = i;
                    for (int i : triAt[nw]) { bool dup = false; for (int k = 0; k < nt; k++) if (touched[k] == i) dup = true; if (!dup) touched[nt++] = i; }
                    double before = 0, after = 0;
                    for (int k = 0; k < nt; k++) before += val(tris[touched[k]]);
                    cnt[backup]--; cnt[nw]++;
                    for (int k = 0; k < nt; k++) after += val(tris[touched[k]]);
                    ns = sc + (after - before);
                }
                if (WANDER && !(GOALS && GOAL_STRICT) ? ns >= sc : ns > sc) sc = ns;
                else { targets[idx] = backup; if (nw != backup) { cnt[nw]--; cnt[backup]++; } }
            }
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
    void init(istream &in) { bossInit(in); }
    string turn(istream &in, int t) { return bossTurn(in, t); }
};

// commands of the planner for player p of g, as engine tasks (invalid commands are dropped by Game::parse)
inline vector<Game::Task> growthTasks(Game &g, int p, Planner &pl, int turn, bool first) {
    if (first) { istringstream init(g.input(p, true, g.league >= 3)); pl.init(init); }
    istringstream in(g.input(p, false, g.league >= 3));
    string line = pl.turn(in, turn), err;
    vector<Game::Task> ts;
    g.parse(p, line, ts, err);
    return ts;
}
}  // namespace growth
