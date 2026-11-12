// bot5: bot4 with a faster turn and the freed time used for more search. bot4: bot3's plan as the starting point, improved by local search that simulates the turn with the engine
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
// fast turn simulation; FASTCHECK compares it with the engine
static const int FAST = envd("FAST", 1), FASTCHECK = envd("FASTCHECK", 0);
// iterated local search after the first optimum: kick KICK random variables of the best plan, climb again, keep if better
static const int ILS = envd("ILS", 1), KICK = envd("KICK", 2);
#ifndef BOT5_KILLS_DEFAULT
#define BOT5_KILLS_DEFAULT 0
#endif
// KILLS 1: try group moves that surround an enemy stack (every neighbour of it held by more of our units)
static const int KILLS = envd("KILLS", BOT5_KILLS_DEFAULT);
#ifndef BOT5_DEFENCE_DEFAULT
#define BOT5_DEFENCE_DEFAULT 0
#endif
// DEFENCE 1: penalise stacks the opponent can surround next turn (W_THREAT per unit, replaces the W_RISK exposure term)
// and try escape and reinforcement group moves for them
static const int DEFENCE = envd("DEFENCE", BOT5_DEFENCE_DEFAULT);
static const double W_THREAT = envd("W_THREAT", 8);
#ifndef BOT5_EXPAND_DEFAULT
#define BOT5_EXPAND_DEFAULT 0
#endif
// EXPAND 1: for the first EXPAND_TURNS turns, value held houses more (+EXPAND_HOUSE) and my capturable corners more
// (x EXPAND_CORNER), so units spread out and claim ground early
static const int EXPAND = envd("EXPAND", BOT5_EXPAND_DEFAULT), EXPAND_TURNS = envd("EXPAND_TURNS", 40);
static const double EXPAND_HOUSE = envd("EXPAND_HOUSE", 4), EXPAND_CORNER = envd("EXPAND_CORNER", 2);
#ifndef BOT5_ENDGAME_DEFAULT
#define BOT5_ENDGAME_DEFAULT 0
#endif
// ENDGAME 1: over the last ENDGAME_TURNS turns, units (and threats to them) are worth less in proportion to the turns
// left, since a late unit cannot earn back the triangle income spent on it
static const int ENDGAME = envd("ENDGAME", BOT5_ENDGAME_DEFAULT), ENDGAME_TURNS = envd("ENDGAME_TURNS", 30);
static const double MARGIN = envd("MARGIN", 2);  // minimum eval gain to deviate from the current plan
static const double W_TRI = envd("W_TRI", 10), W_UNIT = envd("W_UNIT", 12), W_HOUSE = envd("W_HOUSE", 2),
                    W_CORNER = envd("W_CORNER", 1.5), W_OPP = envd("W_OPP", 1), W_RISK = envd("W_RISK", 8),
                    W_SCORE = envd("W_SCORE", 1);

static const int PATHS = envd("PATHS", 1), PATH_OPTS = envd("PATH_OPTS", 12);  // path commands, max ADD_PATH options per triangle

static Game base;
static vector<pair<int, int>> linkable;  // possible new paths this turn (only listed in leagues with path commands)
static bool pathsOn = false;

// my units the opponent could surround next turn: every neighbour of their house is opponent-held already, or could get
// an opponent majority from opponent units one step away (each neighbour checked on its own)
static int threatenedUnits(const int *u0, const int *u1, const uint64_t *nbm, int n) {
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

static double wHouse, wCorner, wUnit, wThreat;  // this turn's weights (see EXPAND and ENDGAME)

static double evaluate(const Game &g) {
    double v = W_SCORE * (g.score[0] - g.score[1]);
    v += W_TRI * (g.ownedTris(0) - g.ownedTris(1));
    v += wUnit * (g.totalUnits(0) - g.totalUnits(1));
    int own[NODE_COUNT];
    int houses = 0;
    for (int i = 0; i < g.n; i++) {
        own[i] = g.nodeOwner(i);
        if (own[i] == 0) houses++; else if (own[i] == 1) houses--;
    }
    v += wHouse * houses;
    for (auto &t : g.tri) {
        int c[3] = {t.a, t.b, t.c};
        if (t.owner != 0 && t.can[0]) { int k = 0; for (int x : c) k += own[x] == 0; v += wCorner * k * k; }
        if (t.owner != 1 && t.can[1]) { int k = 0; for (int x : c) k += own[x] == 1; v -= W_OPP * W_CORNER * k * k; }
    }
    if (DEFENCE) {
        uint64_t nbm[NODE_COUNT];
        for (int v = 0; v < g.n; v++) { nbm[v] = 0; for (int w : g.nb[v]) nbm[v] |= 1ULL << w; }
        return v - wThreat * threatenedUnits(g.units[0], g.units[1], nbm, g.n);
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


// ---- fast turn simulation for the search: MOVE, SPAWN and ATTACK on a graph that stays fixed during the turn.
// Same rules as Game::runTasks + finalizeTurn + evaluate (checked with FASTCHECK=1); path commands use the full engine.
static const int MAXT = 160;
struct FastStatic {
    int n, T;
    uint64_t nbm[NODE_COUNT];
    signed char hop[NODE_COUNT][NODE_COUNT];  // next house from a toward b (referee rule), -1 if none
    int tc[MAXT][3];
    uint64_t tnb[MAXT];                        // houses adjacent to a corner (attack targets)
    vector<short> idx;                         // sorted corners a*2500+b*50+c -> triangle index
    int triOf(int a, int b, int c) const {
        if (a > b) swap(a, b); if (b > c) swap(b, c); if (a > b) swap(a, b);
        return idx[a * 2500 + b * 50 + c];
    }
};
static FastStatic FS;
struct FastState {
    int units[2][NODE_COUNT], rem[2][NODE_COUNT];
    signed char owner[MAXT], init[MAXT];
    bool can[2][MAXT];
    int score[2];
    bool killed;
};
static FastState FB;  // the current turn's state

static bool fastSetup() {
    const Game &g = base;
    if ((int)g.tri.size() > MAXT) return false;
    FS.n = g.n; FS.T = g.tri.size();
    FS.idx.assign(50 * 2500, -1);
    for (int v = 0; v < g.n; v++) { FS.nbm[v] = 0; for (int w : g.nb[v]) FS.nbm[v] |= 1ULL << w; }
    for (int b = 0; b < g.n; b++) {
        auto d = g.bfs(b);
        for (int a = 0; a < g.n; a++) {
            FS.hop[a][b] = -1;
            for (int nx : g.nb[a]) if (d[nx] < d[a]) { FS.hop[a][b] = nx; break; }
        }
    }
    for (int t = 0; t < FS.T; t++) {
        auto &tr = g.tri[t];
        FS.tc[t][0] = tr.a; FS.tc[t][1] = tr.b; FS.tc[t][2] = tr.c;
        FS.tnb[t] = FS.nbm[tr.a] | FS.nbm[tr.b] | FS.nbm[tr.c];
        int k[3] = {tr.a, tr.b, tr.c}; sort(k, k + 3);
        FS.idx[k[0] * 2500 + k[1] * 50 + k[2]] = t;
        FB.owner[t] = tr.owner; FB.init[t] = tr.initialOwner; FB.can[0][t] = tr.can[0]; FB.can[1][t] = tr.can[1];
    }
    memcpy(FB.units, g.units, sizeof FB.units);
    memcpy(FB.rem, g.rem, sizeof FB.rem);
    FB.score[0] = g.score[0]; FB.score[1] = g.score[1];
    FB.killed = g.killedSurrounded;
    return true;
}

struct FTask { int type, player, a, b, c, d, tri; };
static inline bool fCanUse(const FastState &s, int t, int p, int u) {
    return s.owner[t] == p && s.init[t] == p && s.rem[p][FS.tc[t][0]] >= u && s.rem[p][FS.tc[t][1]] >= u && s.rem[p][FS.tc[t][2]] >= u;
}
static inline bool fStrict(const FastState &s, const FTask &t) {
    if (t.type == 1) return t.a != t.b && s.rem[t.player][t.a] > 0;
    if (t.tri < 0) return false;
    if (t.type == 2) return fCanUse(s, t.tri, t.player, 0);
    return fCanUse(s, t.tri, t.player, 1) && (FS.tnb[t.tri] >> t.d & 1);
}
static inline void fUse(FastState &s, int t, int u) {
    int p = s.owner[t];
    for (int k = 0; k < 3; k++) { int v = FS.tc[t][k]; int take = min(u, s.units[p][v]); s.units[p][v] -= take; s.rem[p][v] -= take; }
    s.can[p][t] = false; s.owner[t] = -1;
}
static inline void fApply(FastState &s, const FTask &t) {
    int p = t.player;
    if (t.type == 1) {
        int amount = min(t.d, s.rem[p][t.a]);
        if (amount <= 0) return;
        int nx = FS.hop[t.a][t.b];
        if (nx < 0) return;
        s.units[p][t.a] -= amount; s.rem[p][t.a] -= amount; s.units[p][nx] += amount;
    } else if (t.type == 2) {
        fUse(s, t.tri, 0); s.units[p][t.a]++;
    } else {
        fUse(s, t.tri, 1); s.units[1 - p][t.d] = 0; s.rem[1 - p][t.d] = 0;
    }
}
static void fRun(FastState &s, vector<FTask> tasks) {
    s.killed = false;  // reset every turn, as in the referee
    vector<FTask> keep, group, rest, toApply, leftover;
    while (true) {
        keep.clear();
        for (auto &t : tasks) if (fStrict(s, t)) keep.push_back(t);
        if (keep.empty()) return;
        int prio = 99;
        for (auto &t : keep) prio = min(prio, t.type);
        group.clear(); rest.clear();
        for (auto &t : keep) (t.type == prio ? group : rest).push_back(t);
        s.killed = false;
        toApply.clear(); leftover.clear();
        for (int p = 0; p < 2; p++) {
            bool stop = false;
            for (auto &t : group) {
                if (t.player != p) continue;
                if (stop) { leftover.push_back(t); continue; }
                if (!fStrict(s, t)) continue;
                toApply.push_back(t);
                if (prio == 0) stop = true;
            }
        }
        for (auto &t : toApply) {
            if (prio != 0 && !fStrict(s, t)) continue;
            fApply(s, t);
        }
        tasks = rest;
        tasks.insert(tasks.end(), leftover.begin(), leftover.end());
    }
}
static inline uint64_t advMask(const FastState &s, int i) {
    uint64_t m = 0;
    for (int v = 0; v < FS.n; v++) if (s.units[i][v] > s.units[1 - i][v]) m |= 1ULL << v;
    return m;
}
static inline int fOwner(const FastState &s, int v, uint64_t a0, uint64_t a1) {
    uint64_t nb = FS.nbm[v];
    if (nb) { if ((nb & ~a0) == 0) return 0; if ((nb & ~a1) == 0) return 1; }
    if (s.units[0][v] > s.units[1][v]) return 0;
    if (s.units[1][v] > s.units[0][v]) return 1;
    return -1;
}
static bool fFinalize(FastState &s) {
    memcpy(s.rem, s.units, sizeof s.units);
    for (int t = 0; t < FS.T; t++) for (int i = 0; i < 2; i++) {
        if (s.owner[t] != -1) s.can[i][t] = s.owner[t] != i;
        else s.can[i][t] = s.can[i][t] || (s.units[i][FS.tc[t][0]] == 0 && s.units[i][FS.tc[t][1]] == 0 && s.units[i][FS.tc[t][2]] == 0);
    }
    if (!s.killed) {  // surround kills, once per turn
        s.killed = true;
        uint64_t a[2] = {advMask(s, 0), advMask(s, 1)};
        bool any = false;
        for (int i = 0; i < 2; i++) for (int v = 0; v < FS.n; v++)
            if (s.units[i][v] > 0 && FS.nbm[v] && (FS.nbm[v] & ~a[1 - i]) == 0) { s.units[i][v] = 0; any = true; }
        if (any) return true;
    }
    uint64_t a0 = advMask(s, 0), a1 = advMask(s, 1);
    int own[NODE_COUNT];
    for (int v = 0; v < FS.n; v++) own[v] = fOwner(s, v, a0, a1);
    bool any = false;
    for (int t = 0; t < FS.T; t++) {
        int old = s.owner[t];
        for (int p = 0; p < 2; p++)
            if (s.can[p][t] && own[FS.tc[t][0]] == p && own[FS.tc[t][1]] == p && own[FS.tc[t][2]] == p) s.owner[t] = p;
        if (s.owner[t] != old) any = true;
    }
    if (any) return true;
    for (int t = 0; t < FS.T; t++) { if (s.owner[t] != -1) s.score[s.owner[t]]++; s.init[t] = s.owner[t]; }
    return false;
}
static double fEvaluate(const FastState &s) {
    int tris[2] = {0, 0}, units[2] = {0, 0};
    for (int t = 0; t < FS.T; t++) if (s.owner[t] != -1) tris[s.owner[t]]++;
    for (int v = 0; v < FS.n; v++) { units[0] += s.units[0][v]; units[1] += s.units[1][v]; }
    double v = W_SCORE * (s.score[0] - s.score[1]) + W_TRI * (tris[0] - tris[1]) + wUnit * (units[0] - units[1]);
    uint64_t a0 = advMask(s, 0), a1 = advMask(s, 1);
    int own[NODE_COUNT], houses = 0;
    uint64_t present1 = 0, empty = 0;
    for (int h = 0; h < FS.n; h++) {
        own[h] = fOwner(s, h, a0, a1);
        houses += own[h] == 0 ? 1 : own[h] == 1 ? -1 : 0;
        if (s.units[1][h] > 0) present1 |= 1ULL << h;
        if (s.units[0][h] == 0 && s.units[1][h] == 0) empty |= 1ULL << h;
    }
    v += wHouse * houses;
    for (int t = 0; t < FS.T; t++) {
        const int *c = FS.tc[t];
        if (s.owner[t] != 0 && s.can[0][t]) { int k = (own[c[0]] == 0) + (own[c[1]] == 0) + (own[c[2]] == 0); v += wCorner * k * k; }
        if (s.owner[t] != 1 && s.can[1][t]) { int k = (own[c[0]] == 1) + (own[c[1]] == 1) + (own[c[2]] == 1); v -= W_OPP * W_CORNER * k * k; }
    }
    if (DEFENCE) return v - wThreat * threatenedUnits(s.units[0], s.units[1], FS.nbm, FS.n);
    // exposed: every neighbour is opponent-held, or empty and next to an opponent unit
    uint64_t reach = 0;
    for (int w = 0; w < FS.n; w++) if ((empty >> w & 1) && (FS.nbm[w] & present1)) reach |= 1ULL << w;
    for (int h = 0; h < FS.n; h++)
        if (s.units[0][h] > 0 && FS.nbm[h] && (FS.nbm[h] & ~(a1 | reach)) == 0) v -= W_RISK * s.units[0][h];
    return v;
}
static vector<FTask> toFast(const vector<Game::Task> &tasks) {
    vector<FTask> r;
    r.reserve(tasks.size());
    for (auto &t : tasks) {
        FTask f{t.type, t.player, t.a, t.b, t.c, t.d, -1};
        if (t.type == 0 || t.type == 2) f.tri = FS.triOf(t.a, t.b, t.c);
        r.push_back(f);
    }
    return r;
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
        bool early = EXPAND && turn <= EXPAND_TURNS;
        wHouse = W_HOUSE + (early ? EXPAND_HOUSE : 0);
        wCorner = W_CORNER * (early ? EXPAND_CORNER : 1);
        double unitScale = ENDGAME ? min(1.0, (201.0 - turn) / ENDGAME_TURNS) : 1.0;
        wUnit = W_UNIT * unitScale;
        wThreat = W_THREAT * unitScale;
        string mine;
        { istringstream in(text); mine = boss::bossTurn(in, turn); }
        double msMine = chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count();
        if (!SEARCH) { cout << mine << endl; continue; }

        // predicted opponent move: the same logic from their side
        vector<Game::Task> oppTasks;
        if (OPP_MODEL) {
            istringstream in(base.input(1, false, false));
            string oppLine = boss::bossTurn(in, turn), err;
            base.parse(1, oppLine, oppTasks, err);
        }
        double msOpp = chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count() - msMine;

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
        bool fastOk = FAST && fastSetup();
        vector<FTask> oppFast = fastOk ? toFast(oppTasks) : vector<FTask>();
        auto slowScore = [&](const vector<Game::Task> &mineTasks) {
            Game g = base;
            vector<Game::Task> tasks = mineTasks;
            tasks.insert(tasks.end(), oppTasks.begin(), oppTasks.end());
            g.runTasks(tasks);
            while (g.finalizeTurn()) {}
            return evaluate(g);
        };
        auto score = [&]() {
            evals++;
            vector<Game::Task> mineTasks = build(vars);
            bool paths = false;
            for (auto &t : mineTasks) paths |= t.type >= 3;
            if (!fastOk || paths) return slowScore(mineTasks);
            FastState st = FB;
            vector<FTask> all = toFast(mineTasks);
            all.insert(all.end(), oppFast.begin(), oppFast.end());
            fRun(st, all);
            while (fFinalize(st)) {}
            double v = fEvaluate(st);
            if (FASTCHECK) {
                double ref = slowScore(mineTasks);
                if (fabs(ref - v) > 1e-6) { static int bad = 0; if (bad++ < 20) cerr << "FASTCHECK mismatch turn " << turn << " fast " << v << " engine " << ref << endl; }
            }
            return v;
        };
        double best = score();
        double budget = (turn == 1 ? 500 : BUDGET_MS) / SPEEDUP;
        vector<int> order(vars.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = i;
        bool timeUp = false;
        auto elapsed = [&]() { return chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count(); };
        auto climb = [&](double &cur) {  // first-improvement passes over all variables until no change or time is up
            bool improved = true;
            while (improved && !timeUp) {
                improved = false;
                shuffle(order.begin(), order.end(), rng);
                for (int i : order) {
                    if (elapsed() > budget) { timeUp = true; break; }
                    int keep = vars[i].cur, bestOpt = keep;
                    double bv = cur;
                    for (int o = 0; o < (int)vars[i].opts.size(); o++) {
                        if (o == keep) continue;
                        vars[i].cur = o;
                        double v = score();
                        if (v > bv + MARGIN) { bv = v; bestOpt = o; }
                    }
                    vars[i].cur = bestOpt;
                    if (bestOpt != keep) { cur = bv; improved = true; }
                }
            }
        };
        climb(best);
        // kill moves: per enemy stack, the unit reassignments that give us the majority on every neighbouring house
        auto genKills = [&]() {
            vector<vector<pair<int, int>>> macros;  // (var, option) assignments
            int after[NODE_COUNT] = {};
            for (auto &v : vars) if (v.kind == 0) after[v.opts[v.cur]]++;
            for (int e = 0; e < n; e++) {
                if (base.units[1][e] == 0 || base.nb[e].empty()) continue;
                vector<pair<int, int>> m;
                vector<char> used(vars.size(), 0);
                bool ok = true;
                for (int w : base.nb[e]) {
                    int deficit = base.units[1][w] + 1 - after[w];
                    for (size_t i = 0; i < vars.size() && deficit > 0; i++) {
                        auto &v = vars[i];
                        if (v.kind != 0 || used[i] || v.opts[v.cur] == w) continue;
                        int d = v.opts[v.cur];
                        bool needed = false;  // don't pull a unit off another neighbour of e
                        for (int x : base.nb[e]) needed |= d == x;
                        if (needed) continue;
                        for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == w) { m.push_back({(int)i, o}); used[i] = 1; deficit--; break; }
                    }
                    if (deficit > 0) { ok = false; break; }
                }
                if (ok && !m.empty()) macros.push_back(m);
            }
            return macros;
        };
        // defence moves: for my stacks the opponent could surround next turn, step the stack to each neighbouring house,
        // or send other units to a neighbouring house so the opponent cannot take it
        auto genDefence = [&]() {
            vector<vector<pair<int, int>>> macros;
            int after[NODE_COUNT] = {};
            for (auto &v : vars) if (v.kind == 0) after[v.opts[v.cur]]++;
            uint64_t nbm[NODE_COUNT];
            for (int x = 0; x < n; x++) { nbm[x] = 0; for (int w : base.nb[x]) nbm[x] |= 1ULL << w; }
            const int *u1 = base.units[1];
            for (int h = 0; h < n; h++) {
                if (after[h] == 0 || base.nb[h].empty()) continue;
                int one[NODE_COUNT] = {};  // threat check for this stack only
                one[h] = after[h];
                for (int w : base.nb[h]) one[w] = after[w];
                if (threatenedUnits(one, u1, nbm, n) == 0) continue;
                for (int x : base.nb[h]) {  // escape to x
                    vector<pair<int, int>> m;
                    for (size_t i = 0; i < vars.size(); i++) {
                        auto &v = vars[i];
                        if (v.kind != 0 || v.opts[v.cur] != h) continue;
                        int want = v.house == h ? x : v.house;
                        for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == want) { m.push_back({(int)i, o}); break; }
                    }
                    if (!m.empty()) macros.push_back(m);
                }
                for (int w : base.nb[h]) {  // reinforce w
                    int avail = 0;
                    for (int z : base.nb[w]) if (z != h) avail += u1[z];
                    int deficit = u1[w] + avail + 1 - after[w];
                    if (deficit <= 0) continue;
                    vector<pair<int, int>> m;
                    for (size_t i = 0; i < vars.size() && deficit > 0; i++) {
                        auto &v = vars[i];
                        int d = v.opts[v.cur];
                        if (v.kind != 0 || d == w || d == h) continue;
                        bool guard = false;
                        for (int x : base.nb[h]) guard |= d == x;
                        if (guard) continue;
                        for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == w) { m.push_back({(int)i, o}); deficit--; break; }
                    }
                    if (deficit == 0) macros.push_back(m);
                }
            }
            return macros;
        };
        auto genMacros = [&]() {
            vector<vector<pair<int, int>>> all;
            if (KILLS) all = genKills();
            if (DEFENCE) { auto d = genDefence(); all.insert(all.end(), d.begin(), d.end()); }
            return all;
        };
        if (KILLS || DEFENCE) {
            for (auto &m : genMacros()) {
                if (elapsed() > budget) { timeUp = true; break; }
                vector<int> saved(vars.size());
                for (size_t i = 0; i < vars.size(); i++) saved[i] = vars[i].cur;
                for (auto &a : m) vars[a.first].cur = a.second;
                double v = score();
                if (v > best + MARGIN) { best = v; climb(best); }
                else for (size_t i = 0; i < vars.size(); i++) vars[i].cur = saved[i];
            }
        }
        if (ILS && !vars.empty()) {
            vector<int> bestCur(vars.size());
            for (size_t i = 0; i < vars.size(); i++) bestCur[i] = vars[i].cur;
            while (!timeUp && elapsed() < budget) {
                vector<vector<pair<int, int>>> macros;
                if ((KILLS || DEFENCE) && rng() % 2) macros = genMacros();
                if (!macros.empty()) for (auto &a : macros[rng() % macros.size()]) vars[a.first].cur = a.second;
                else for (int k = 0; k < KICK; k++) { auto &v = vars[rng() % vars.size()]; v.cur = rng() % v.opts.size(); }
                double cur = score();
                climb(cur);
                if (cur > best + MARGIN) { best = cur; for (size_t i = 0; i < vars.size(); i++) bestCur[i] = vars[i].cur; }
                for (size_t i = 0; i < vars.size(); i++) vars[i].cur = bestCur[i];
            }
        }
        cout << toCommands(build(vars)) << endl;
#ifdef CG_DEBUG
        double msAll = chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count();
        cerr << "evals " << evals << " vars " << vars.size() << " ms " << msAll << " mine " << msMine << " opp " << msOpp << " search " << msAll - msMine - msOpp << endl;
#endif
    }
}
}  // namespace planner

int main() { planner::run(); }
