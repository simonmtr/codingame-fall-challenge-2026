// bot4: bot3's plan as the starting point, improved by local search that simulates the turn with the engine
// (real house ownership, surround kills, captures) against a predicted opponent move (bot3's logic from their side).
// With SEARCH=0 it plays exactly like bot3. Build the single-file submission with tools/inline.py.
#include "../sim/engine.h"
#define BOT3_NO_MAIN
#include "bot3.cpp"
#include <array>
#include <chrono>
#include <iostream>

namespace planner {
static double envd(const char *k, double d) { const char *v = getenv(k); return v ? atof(v) : d; }
static const int SEARCH = envd("SEARCH", 1);
static const int OPP_MODEL = envd("OPP_MODEL", 1);  // 1: opponent plays bot3 logic, 0: opponent stands still
static const double BUDGET_MS = envd("BUDGET_MS", 35);
// local machines are much faster than CodinGame (measured about 7x with the O3 pragma); the simulator sets SPEEDUP=7
// so that local games get the search work of an online turn
static const double SPEEDUP = envd("SPEEDUP", 1);
static const double MARGIN = envd("MARGIN", 2);  // minimum eval gain to deviate from the current plan
static const double W_TRI = envd("W_TRI", 10), W_UNIT = envd("W_UNIT", 12), W_HOUSE = envd("W_HOUSE", 2),
                    W_CORNER = envd("W_CORNER", 1.5), W_OPP = envd("W_OPP", 1), W_RISK = envd("W_RISK", 8),
                    W_SCORE = envd("W_SCORE", 1);

static const int PATHS = envd("PATHS", 1), PATH_OPTS = envd("PATH_OPTS", 12);  // path commands, max ADD_PATH options per triangle

static Game base;
static vector<pair<int, int>> linkable;  // possible new paths this turn (only listed in leagues with path commands)
static bool pathsOn = false;

static double evaluate(const Game &g) {
    double v = W_SCORE * (g.score[0] - g.score[1]);
    v += W_TRI * (g.ownedTris(0) - g.ownedTris(1));
    v += W_UNIT * (g.totalUnits(0) - g.totalUnits(1));
    int own[NODE_COUNT];
    int houses = 0;
    for (int i = 0; i < g.n; i++) {
        own[i] = g.nodeOwner(i);
        if (own[i] == 0) houses++; else if (own[i] == 1) houses--;
    }
    v += W_HOUSE * houses;
    for (auto &t : g.tri) {
        int c[3] = {t.a, t.b, t.c};
        if (t.owner != 0 && t.can[0]) { int k = 0; for (int x : c) k += own[x] == 0; v += W_CORNER * k * k; }
        if (t.owner != 1 && t.can[1]) { int k = 0; for (int x : c) k += own[x] == 1; v -= W_OPP * W_CORNER * k * k; }
    }
    // my units that one more opponent step could surround: every neighbour already held by the opponent or empty and next to them
    for (int h = 0; h < g.n; h++) {
        if (g.units[0][h] == 0 || g.nb[h].empty()) continue;
        bool exposed = true;
        for (int w : g.nb[h]) {
            if (g.units[1][w] > g.units[0][w]) continue;
            bool reachable = g.units[0][w] == 0 && g.units[1][w] == 0;
            if (reachable) { reachable = false; for (int z : g.nb[w]) if (g.units[1][z] > 0) reachable = true; }
            if (!reachable) { exposed = false; break; }
        }
        if (exposed) v -= W_RISK * g.units[0][h];
    }
    return v;
}

// kind 0: unit (opts = destination house), 1: triangle
// (opts: -1 none, c spawn on c, 1000+t attack t, 20000+100*c+x add path c-x, 30000+100*c+x remove path c-x)
struct Var { int kind; int house; int tri; vector<int> opts; int cur; };

static vector<Game::Task> build(const vector<Var> &vars) {
    vector<Game::Task> tasks;
    map<pair<int, int>, int> mv;
    for (auto &v : vars) {
        int o = v.opts[v.cur];
        if (v.kind == 0) { if (o != v.house) mv[{v.house, o}]++; continue; }
        if (o == -1) continue;
        auto &t = base.tri[v.tri];
        Game::Task k; k.player = 0;
        if (o < 1000) {
            int others[2], m = 0;
            for (int c : {t.a, t.b, t.c}) if (c != o) others[m++] = c;
            k.type = 2; k.a = o; k.b = others[0]; k.c = others[1];
        } else if (o < 20000) { k.type = 0; k.a = t.a; k.b = t.b; k.c = t.c; k.d = o - 1000; }
        else {
            int from = (o % 10000) / 100, others[2], m = 0;
            for (int c : {t.a, t.b, t.c}) if (c != from) others[m++] = c;
            k.type = o < 30000 ? 3 : 4; k.a = from; k.b = others[0]; k.c = others[1]; k.d = o % 100;
            if (k.type == 3) k.cost = base.dist2(k.a, k.d);
        }
        tasks.push_back(k);
    }
    for (auto &m : mv) { Game::Task k; k.type = 1; k.player = 0; k.a = m.first.first; k.b = m.first.second; k.d = m.second; tasks.push_back(k); }
    return tasks;
}

static string toCommands(const vector<Game::Task> &tasks) {
    string out;
    for (auto &k : tasks) {
        if (!out.empty()) out += ";";
        if (k.type == 1) out += "MOVE " + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.d);
        else if (k.type == 2) out += "SPAWN " + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.c);
        else if (k.type == 0) out += "ATTACK " + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.c) + " " + to_string(k.d);
        else out += string(k.type == 3 ? "ADD_PATH " : "REMOVE_PATH ") + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.c) + " " + to_string(k.d);
    }
    return out.empty() ? "WAIT" : out;
}

static bool readTurn(string &text, int n) {
    text.clear();
    string line;
    auto take = [&]() { if (!getline(cin, line)) return false; text += line + "\n"; return true; };
    if (!take()) return false;
    for (int i = 0; i < n; i++) take();
    take(); int pc = stoi(line); for (int i = 0; i < pc; i++) take();
    take(); int tc = stoi(line); for (int i = 0; i < tc; i++) take();
    take(); int lc = stoi(line); for (int i = 0; i < lc; i++) take();
    return true;
}

static void parseState(const string &text) {
    istringstream in(text);
    int n = base.n;
    in >> base.score[0] >> base.score[1];
    for (int i = 0; i < n; i++) { int id; in >> id; in >> base.units[0][id] >> base.units[1][id]; base.nb[id].clear(); }
    memcpy(base.rem, base.units, sizeof base.units);
    int pc; in >> pc;
    for (int i = 0; i < pc; i++) { int a, b; in >> a >> b; base.nb[a].push_back(b); base.nb[b].push_back(a); }
    for (int i = 0; i < n; i++) sort(base.nb[i].begin(), base.nb[i].end());
    int tc; in >> tc;
    base.tri.assign(tc, Tri());
    for (auto &t : base.tri) {
        int o, mc, oc; in >> t.a >> t.b >> t.c >> o >> mc >> oc;
        t.owner = o; t.can[0] = mc; t.can[1] = oc; t.initialOwner = o;
    }
    int lc; in >> lc;
    linkable.assign(lc, {0, 0});
    for (auto &l : linkable) in >> l.first >> l.second;
    if (lc > 0) pathsOn = true;
    base.killedSurrounded = false;
}

static void run() {
    string line;
    getline(cin, line);
    int n = stoi(line);
    string init = line + "\n";
    base.n = n;
    for (int i = 0; i < n; i++) {
        getline(cin, line); init += line + "\n";
        istringstream ls(line); int id; ls >> id; ls >> base.X[id] >> base.Y[id];
    }
    { istringstream in(init); boss::bossInit(in); }
    mt19937 rng(7);
    string text;
    for (int turn = 1; readTurn(text, n); turn++) {
        auto t0 = chrono::steady_clock::now();
        parseState(text);
        string mine;
        { istringstream in(text); mine = boss::bossTurn(in, turn); }
        if (!SEARCH) { cout << mine << endl; continue; }

        // predicted opponent move: the same logic from their side
        vector<Game::Task> oppTasks;
        if (OPP_MODEL) {
            istringstream in(base.input(1, false, false));
            string oppLine = boss::bossTurn(in, turn), err;
            base.parse(1, oppLine, oppTasks, err);
        }

        // variables: one per unit, one per usable owned triangle; initialised from the bot3 plan
        vector<Var> vars;
        vector<int> firstVar(n, -1);
        for (int h = 0; h < n; h++) for (int u = 0; u < base.units[0][h]; u++) {
            Var v; v.kind = 0; v.house = h; v.tri = -1; v.opts.push_back(h); v.cur = 0;
            for (int w : base.nb[h]) v.opts.push_back(w);
            if (firstVar[h] < 0) firstVar[h] = vars.size();
            vars.push_back(v);
        }
        map<array<int, 3>, int> triVar;
        for (int ti = 0; ti < (int)base.tri.size(); ti++) {
            auto &t = base.tri[ti];
            if (!base.canUse(t, 0, 0)) continue;
            Var v; v.kind = 1; v.house = -1; v.tri = ti; v.opts.push_back(-1); v.cur = 0;
            for (int c : {t.a, t.b, t.c}) v.opts.push_back(c);
            if (base.canUse(t, 0, 1) && LEAGUE >= 2) {
                set<int> targets;
                for (int c : {t.a, t.b, t.c}) for (int w : base.nb[c]) if (base.units[1][w] > 0) targets.insert(w);
                for (int c : {t.a, t.b, t.c}) if (base.units[1][c] > 0) targets.insert(c);
                for (int w : targets) v.opts.push_back(1000 + w);
            }
            if (PATHS && pathsOn && base.canUse(t, 0, 1)) {
                vector<pair<int, int>> adds;  // (length², option), shortest first
                for (auto &l : linkable) for (int c : {t.a, t.b, t.c}) {
                    int x = l.first == c ? l.second : l.second == c ? l.first : -1;
                    if (x >= 0) adds.push_back({base.dist2(c, x), 20000 + 100 * c + x});
                }
                sort(adds.begin(), adds.end());
                for (int i = 0; i < (int)adds.size() && i < PATH_OPTS; i++) v.opts.push_back(adds[i].second);
                for (int c : {t.a, t.b, t.c}) for (int w : base.nb[c]) if (!base.triHasNode(t, w)) v.opts.push_back(30000 + 100 * c + w);
            }
            array<int, 3> key = {t.a, t.b, t.c}; sort(key.begin(), key.end());
            triVar[key] = vars.size();
            vars.push_back(v);
        }
        {
            vector<int> nextUnit(firstVar);
            stringstream ss(mine); string cmd;
            while (getline(ss, cmd, ';')) {
                istringstream cs(cmd); string k; cs >> k;
                if (k == "MOVE") {
                    int a, b, amt; cs >> a >> b >> amt;
                    for (int r = 0; r < amt && nextUnit[a] >= 0 && nextUnit[a] < (int)vars.size() && vars[nextUnit[a]].kind == 0 && vars[nextUnit[a]].house == a; r++) {
                        auto &v = vars[nextUnit[a]++];
                        for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == b) v.cur = o;
                    }
                } else if (k == "SPAWN" || k == "ATTACK") {
                    int a, b, c, d = -1; cs >> a >> b >> c; if (k == "ATTACK") cs >> d;
                    array<int, 3> key = {a, b, c}; sort(key.begin(), key.end());
                    if (!triVar.count(key)) continue;
                    auto &v = vars[triVar[key]];
                    int want = k == "SPAWN" ? a : 1000 + d;
                    for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == want) v.cur = o;
                }
            }
        }

        if (getenv("DEBUGFILE")) {
            static FILE *df = fopen(getenv("DEBUGFILE"), "w");
            int pathOpts = 0, triVars = 0;
            for (auto &v : vars) if (v.kind == 1) { triVars++; for (int o : v.opts) pathOpts += o >= 20000; }
            fprintf(df, "turn %d linkable %zu pathsOn %d triVars %d pathOpts %d\n", turn, linkable.size(), (int)pathsOn, triVars, pathOpts);
            fflush(df);
        }
        int evals = 0;
        auto score = [&]() {
            evals++;
            Game g = base;
            vector<Game::Task> tasks = build(vars);
            tasks.insert(tasks.end(), oppTasks.begin(), oppTasks.end());
            g.runTasks(tasks);
            while (g.finalizeTurn()) {}
            return evaluate(g);
        };
        double best = score();
        double budget = (turn == 1 ? 500 : BUDGET_MS) / SPEEDUP;
        vector<int> order(vars.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = i;
        bool improved = true, timeUp = false;
        while (improved && !timeUp) {
            improved = false;
            shuffle(order.begin(), order.end(), rng);
            for (int i : order) {
                if (chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count() > budget) { timeUp = true; break; }
                int keep = vars[i].cur, bestOpt = keep;
                double bv = best;
                for (int o = 0; o < (int)vars[i].opts.size(); o++) {
                    if (o == keep) continue;
                    vars[i].cur = o;
                    double v = score();
                    if (v > bv + MARGIN) { bv = v; bestOpt = o; }
                }
                vars[i].cur = bestOpt;
                if (bestOpt != keep) { best = bv; improved = true; }
            }
        }
        cout << toCommands(build(vars)) << endl;
        cerr << "evals " << evals << " vars " << vars.size() << " ms " << chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count() << endl;
    }
}
}  // namespace planner

int main() { planner::run(); }
