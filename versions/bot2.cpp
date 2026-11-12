// Fall Challenge 2026 (TryAngle Catch) - v2: hill-climbing over one-turn action sets, scored by simulating the turn with the engine.
// Build the single-file submission with ./build.sh (inlines sim/engine.h).
#include "../sim/engine.h"
#include <chrono>
#include <iostream>

static double envd(const char *k, double def) { const char *v = getenv(k); return v ? atof(v) : def; }
static const double W_TRI = envd("W_TRI", 24), W_UNIT = envd("W_UNIT", 60), W_CORNER = envd("W_CORNER", 3),
                    W_PROX = envd("W_PROX", 1.5), W_OPP = envd("W_OPP", 1.0), W_SCORE = envd("W_SCORE", 1.0);
static const double BUDGET_MS = envd("BUDGET_MS", 28);

static Game base;
static vector<vector<int>> D;  // all-pairs distances on the current graph

static void computeDist() {
    D.assign(base.n, vector<int>(base.n, 99));
    for (int s = 0; s < base.n; s++) {
        auto d = base.bfs(s);
        for (int i = 0; i < base.n; i++) D[s][i] = d[i] >= NODE_COUNT ? 99 : d[i];
    }
}

static double evaluate(const Game &g, int turnsLeft) {
    int me = 0, op = 1;
    double v = 0;
    int tm = g.ownedTris(me), to = g.ownedTris(op);
    v += W_SCORE * (g.score[me] - g.score[op]);
    v += W_TRI * (tm - to) * min(turnsLeft, 40) / 20.0;
    v += W_UNIT * (g.totalUnits(me) - g.totalUnits(op));
    // distance of every house to nearest own / opponent unit
    static int dm[NODE_COUNT], dopp[NODE_COUNT];
    int own[NODE_COUNT];
    for (int i = 0; i < g.n; i++) {
        dm[i] = dopp[i] = 99;
        own[i] = g.nodeOwner(i);
        for (int j = 0; j < g.n; j++) {
            if (g.units[0][j] > 0) dm[i] = min(dm[i], D[j][i]);
            if (g.units[1][j] > 0) dopp[i] = min(dopp[i], D[j][i]);
        }
    }
    for (auto &t : g.tri) {
        int c[3] = {t.a, t.b, t.c};
        if (t.owner != me && t.can[me]) {
            int k = 0; double prox = 0;
            for (int x : c) { if (own[x] == me) k++; else prox += 1.0 / (1 + dm[x]); }
            v += W_CORNER * k * k + W_PROX * prox;
        }
        if (t.owner != op && t.can[op]) {
            int k = 0;
            for (int x : c) if (own[x] == op) k++;
            v -= W_OPP * W_CORNER * k * k;
        }
    }
    // my units at risk of being surrounded next turn
    for (int h = 0; h < g.n; h++) if (g.units[0][h] > 0 && !g.nb[h].empty()) {
        int bad = 0;
        for (int w : g.nb[h]) if (g.units[1][w] >= g.units[0][w] && g.units[1][w] > 0) bad++;
        if (bad == (int)g.nb[h].size()) v -= W_UNIT * g.units[0][h];
    }
    return v;
}

struct Var { int kind; int house; vector<int> opts; };  // kind 0 unit (opts = target houses, -1 stay), kind 1 triangle (opts encoded)
int main() {
    int n; cin >> n;
    base.n = n;
    for (int i = 0; i < n; i++) { int id; cin >> id; cin >> base.X[id] >> base.Y[id]; }
    int turn = 0;
    mt19937 rng(12345);
    while (true) {
        auto t0 = chrono::steady_clock::now();
        turn++;
        int ms, os;
        if (!(cin >> ms >> os)) break;
        base.score[0] = ms; base.score[1] = os;
        for (int i = 0; i < n; i++) { int id; cin >> id; cin >> base.units[0][id] >> base.units[1][id]; base.nb[id].clear(); }
        memcpy(base.rem, base.units, sizeof base.units);
        int pc; cin >> pc;
        for (int i = 0; i < pc; i++) { int a, b; cin >> a >> b; base.nb[a].push_back(b); base.nb[b].push_back(a); }
        for (int i = 0; i < n; i++) sort(base.nb[i].begin(), base.nb[i].end());
        int tc; cin >> tc;
        base.tri.assign(tc, Tri());
        for (auto &t : base.tri) {
            int o, mc, oc; cin >> t.a >> t.b >> t.c >> o >> mc >> oc;
            t.owner = o; t.can[0] = mc; t.can[1] = oc; t.initialOwner = o;
        }
        int lc; cin >> lc;
        for (int i = 0; i < lc; i++) { int a, b; cin >> a >> b; }
        base.killedSurrounded = false;
        computeDist();
        int turnsLeft = 201 - turn;

        // variables
        vector<Var> vars;
        for (int h = 0; h < n; h++) for (int u = 0; u < base.units[0][h]; u++) {
            Var v; v.kind = 0; v.house = h; v.opts.push_back(-1);
            for (int w : base.nb[h]) v.opts.push_back(w);
            vars.push_back(v);
        }
        for (int ti = 0; ti < (int)base.tri.size(); ti++) {
            auto &t = base.tri[ti];
            if (t.owner != 0) continue;
            Var v; v.kind = 1; v.house = ti; v.opts.push_back(-1);
            for (int c : {t.a, t.b, t.c}) v.opts.push_back(c);                         // spawn on corner c
            set<int> targets;
            for (int c : {t.a, t.b, t.c}) for (int w : base.nb[c]) if (base.units[1][w] > 0) targets.insert(w);
            for (int w : targets) v.opts.push_back(1000 + w);                            // attack house w
            vars.push_back(v);
        }
        vector<int> cur(vars.size(), 0);  // index into opts

        auto build = [&](const vector<int> &sel) {
            vector<Game::Task> tasks;
            map<pair<int, int>, int> mv;
            for (size_t i = 0; i < vars.size(); i++) {
                int o = vars[i].opts[sel[i]];
                if (o == -1) continue;
                if (vars[i].kind == 0) mv[{vars[i].house, o}]++;
                else {
                    auto &t = base.tri[vars[i].house];
                    Game::Task k; k.player = 0;
                    if (o < 1000) {  // spawn
                        int x = o, y = t.a == o ? t.b : t.a, z = (t.a == o || t.b == o) ? ((t.a != o && t.b != o) ? t.b : (t.a == o ? t.c : t.c)) : t.b;
                        (void)y; (void)z;
                        int others[2], m = 0; for (int c : {t.a, t.b, t.c}) if (c != x) others[m++] = c;
                        k.type = 2; k.a = x; k.b = others[0]; k.c = others[1];
                    } else { k.type = 0; k.a = t.a; k.b = t.b; k.c = t.c; k.d = o - 1000; }
                    tasks.push_back(k);
                }
            }
            for (auto &m : mv) { Game::Task k; k.type = 1; k.player = 0; k.a = m.first.first; k.b = m.first.second; k.d = m.second; tasks.push_back(k); }
            return tasks;
        };
        auto score = [&](const vector<int> &sel) {
            Game g = base;
            g.runTasks(build(sel));
            while (g.finalizeTurn()) {}
            return evaluate(g, turnsLeft);
        };

        double best = score(cur);
        double budget = turn == 1 ? 900 : BUDGET_MS;
        vector<int> order(vars.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = i;
        bool improved = true;
        while (improved) {
            improved = false;
            shuffle(order.begin(), order.end(), rng);
            for (int i : order) {
                if (chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count() > budget) { improved = false; goto done; }
                int keep = cur[i];
                int bestOpt = keep; double bv = best;
                for (int o = 0; o < (int)vars[i].opts.size(); o++) {
                    if (o == keep) continue;
                    cur[i] = o;
                    double v = score(cur);
                    if (v > bv + 1e-9) { bv = v; bestOpt = o; }
                }
                cur[i] = bestOpt;
                if (bestOpt != keep) { best = bv; improved = true; }
            }
        }
    done:;
        auto tasks = build(cur);
        string out;
        for (auto &k : tasks) {
            if (!out.empty()) out += ";";
            if (k.type == 1) out += "MOVE " + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.d);
            else if (k.type == 2) out += "SPAWN " + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.c);
            else if (k.type == 0) out += "ATTACK " + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.c) + " " + to_string(k.d);
        }
        if (out.empty()) out = "WAIT";
        cout << out << endl;
    }
}
