// "Holder" benchmark opponent, modelled on strong ladder players (e.g. player3): keeps its triangles, guards their corners,
// moves free units in stacks toward the cheapest capturable triangle, spawns from only a few triangles per turn.
#include "engine.h"
#include <array>
#include <iostream>

static double envd(const char *k, double d) { const char *v = getenv(k); return v ? atof(v) : d; }
static const int SPAWN_PER_TURN = envd("H_SPAWN", 1), SPAWN_CAP = envd("H_CAP", 40), ATK_MIN = envd("H_ATK", 4);
static const int EARLY_UNITS = envd("H_EARLY", 20);  // spawn from every triangle until this many units, then hold
static const double STICKY = envd("H_STICKY", 4);  // cost discount for last turn's target

static Game g;
static int D[NODE_COUNT][NODE_COUNT];

static bool readTurn(int n) {
    if (!(cin >> g.score[0] >> g.score[1])) return false;
    for (int i = 0; i < n; i++) { int id; cin >> id; cin >> g.units[0][id] >> g.units[1][id]; g.nb[id].clear(); }
    memcpy(g.rem, g.units, sizeof g.units);
    int pc; cin >> pc;
    for (int i = 0; i < pc; i++) { int a, b; cin >> a >> b; g.nb[a].push_back(b); g.nb[b].push_back(a); }
    for (int i = 0; i < n; i++) sort(g.nb[i].begin(), g.nb[i].end());
    int tc; cin >> tc;
    g.tri.assign(tc, Tri());
    for (auto &t : g.tri) { int o, mc, oc; cin >> t.a >> t.b >> t.c >> o >> mc >> oc; t.owner = o; t.can[0] = mc; t.can[1] = oc; t.initialOwner = o; }
    int lc; cin >> lc; for (int i = 0; i < lc; i++) { int a, b; cin >> a >> b; }
    return true;
}

int main() {
    int n; cin >> n; g.n = n;
    for (int i = 0; i < n; i++) { int id; cin >> id; cin >> g.X[id] >> g.Y[id]; }
    int lastTarget = -1;  // packed corners of last turn's main target
    for (int turn = 1; readTurn(n); turn++) {
        for (int s = 0; s < n; s++) { auto d = g.bfs(s); for (int i = 0; i < n; i++) D[s][i] = d[i] >= NODE_COUNT ? 99 : d[i]; }
        int own[NODE_COUNT];
        for (int i = 0; i < n; i++) own[i] = g.nodeOwner(i);
        int *my = g.units[0], *op = g.units[1];
        vector<string> cmds;

        // attack: kill an opponent stack next to one of my triangles when it threatens a corner
        for (auto &t : g.tri) {
            if (!g.canUse(t, 0, 1)) continue;
            int best = -1;
            for (int c : {t.a, t.b, t.c}) for (int w : g.nb[c]) if (op[w] >= ATK_MIN && (best < 0 || op[w] > op[best])) best = w;
            if (best >= 0) {
                cmds.push_back("ATTACK " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.c) + " " + to_string(best));
                for (int c : {t.a, t.b, t.c}) { my[c]--; }
                op[best] = 0;
                t.owner = -1;
                break;
            }
        }

        // guards: keep enough units on corners of my triangles to keep them against adjacent opponent stacks
        vector<int> freeU(n);
        for (int h = 0; h < n; h++) freeU[h] = my[h];
        for (auto &t : g.tri) if (t.owner == 0)
            for (int c : {t.a, t.b, t.c}) {
                int threat = op[c];
                for (int w : g.nb[c]) threat = max(threat, op[w]);
                int keep = min(my[c], threat + 1);
                freeU[c] = min(freeU[c], my[c] - keep);
            }

        // expand: greedy cheapest capturable triangles, free units move as stacks
        vector<char> claimed(g.tri.size(), 0), planned(n, 0);  // planned: corner a stack is already heading to
        int mainTarget = -1;
        int rounds = 1 + g.totalUnits(0) / 5;
        for (int round = 0; round < rounds; round++) {
            int bi = -1; double bc = 1e9;
            vector<array<int, 3>> bestMoves;
            for (int ti = 0; ti < (int)g.tri.size(); ti++) {
                auto &t = g.tri[ti];
                if (claimed[ti] || t.owner == 0 || !t.can[0]) continue;
                vector<int> tmp(freeU);
                vector<array<int, 3>> moves;
                double cost = 0; bool ok = true;
                // units already holding a corner of this target stay there
                for (int c : {t.a, t.b, t.c}) if (own[c] == 0) tmp[c] -= min(tmp[c], op[c] + 1);
                for (int c : {t.a, t.b, t.c}) {
                    if (own[c] == 0 || planned[c]) continue;
                    int need = max(1, op[c] - my[c] + 1);
                    int here = min(tmp[c], need); tmp[c] -= here; need -= here;
                    while (need > 0) {
                        int bu = -1;
                        for (int u = 0; u < n; u++) if (tmp[u] > 0 && (bu < 0 || D[u][c] < D[bu][c])) bu = u;
                        if (bu < 0 || D[bu][c] >= 99) { ok = false; break; }
                        int take = min(tmp[bu], need);
                        tmp[bu] -= take; need -= take;
                        cost += D[bu][c] * take;
                        moves.push_back({bu, c, take});
                    }
                    if (!ok) break;
                }
                if (!ok) continue;
                int key = t.a * 2500 + t.b * 50 + t.c;
                if (key == lastTarget) cost /= STICKY;
                if (cost < bc) { bc = cost; bi = ti; bestMoves = moves; }
            }
            if (bi < 0) break;
            claimed[bi] = 1;
            for (int c : {g.tri[bi].a, g.tri[bi].b, g.tri[bi].c}) planned[c] = 1;
            if (mainTarget < 0) { auto &t = g.tri[bi]; mainTarget = t.a * 2500 + t.b * 50 + t.c; }
            for (auto &m : bestMoves) {
                freeU[m[0]] -= m[2];
                cmds.push_back("MOVE " + to_string(m[0]) + " " + to_string(m[1]) + " " + to_string(m[2]));
            }
        }
        lastTarget = mainTarget;

        // spawn from a few triangles: the most threatened first (likely lost anyway)
        int total = g.totalUnits(0);
        vector<pair<int, int>> owned;
        for (int ti = 0; ti < (int)g.tri.size(); ti++) {
            auto &t = g.tri[ti];
            if (!g.canUse(t, 0, 0)) continue;
            int threat = 0;
            for (int c : {t.a, t.b, t.c}) for (int w : g.nb[c]) threat += op[w];
            owned.push_back({-threat, ti});
        }
        sort(owned.begin(), owned.end());
        int spawned = 0;
        for (auto &p : owned) {
            if ((total >= EARLY_UNITS && spawned >= SPAWN_PER_TURN) || total >= SPAWN_CAP || turn > 185) break;
            auto &t = g.tri[p.second];
            int c = t.a;  // spawn on the corner with most free neighbours (best launch point)
            for (int x : {t.b, t.c}) if (g.nb[x].size() > g.nb[c].size()) c = x;
            int o[2], m = 0; for (int x : {t.a, t.b, t.c}) if (x != c) o[m++] = x;
            cmds.push_back("SPAWN " + to_string(c) + " " + to_string(o[0]) + " " + to_string(o[1]));
            spawned++; total++;
        }

        string out;
        for (auto &c : cmds) out += (out.empty() ? "" : ";") + c;
        cout << (out.empty() ? "WAIT" : out) << endl;
    }
}
