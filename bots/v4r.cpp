// v4r: v3 with our ladder bot's growth loop (bots/growth.h) as the base plan for both players (S_REFGROWTH), the
// v3 engine search refining it, and v3's strategy flags available (the 15 newer ones off by default, as v3-base).
//
// Turn: 1. base plan (heuristic strategy modules, each switched by an S_* flag) for both players, 2. local search
// that mutates our plan and scores it by playing the turn (plus ROLLOUT turns of base plans) in the replay-verified
// engine, 3. print the best plan. Runs online (stdin/stdout), as an arena plugin and in the batch engine (bots/api.h).
// stdout carries game commands only (opponents see it in replays).
#include "api.h"
#include "bot9.h"

namespace v4r {
// Parameters: X(NAME, default). S_* are strategy modules (0 = off, 1 = on); the rest are numbers the arena tunes
// (0/1 integers are never mutated). Online each value can be overridden by an environment variable of the same name.
#define V4R_PARAMS                                                                                                   \
    X(S_BOT9, 1)       /* whole turn from our ladder bot's logic (bot9: growth loop + engine search); S_SEARCH refines it */ \
    X(B9_EPI, 9)       /* bot9 search evaluations per ITERS (arena/batch budgets); online it uses its own time budget */ \
    X(S_PUMP, 0)       /* after a spawn, every unit leaves the used triangle's corners next turn, so it can be recaptured */ \
    X(S_PUMP_SPAWN, 0) /* spawn from every usable owned triangle (more units, fewer points per turn) */          \
    X(S_PUMP_BACK, 0)  /* units next to a vacated triangle step back onto its corners to recapture it */         \
    X(S_PUMP_KEEP, 0)  /* S_PUMP: never clear a corner that also belongs to a triangle we own */               \
    X(B9_W_UNIT, -1)   /* bot9 eval weights (-1: bot9 default): unit (12) */                                     \
    X(B9_W_TRI, -1)    /* owned triangle (10) */                                                                \
    X(B9_W_HOUSE, -1)  /* held house (2) */                                                                     \
    X(B9_W_CORNER, -1) /* capturable corner (1.5) */                                                            \
    X(B9_W_THREAT, -1) /* unit the opponent can surround next turn (8) */                                       \
    X(B9_MARGIN, -1)   /* eval gain needed to leave the growth plan (2) */                                      \
    X(B9_EXPAND, -1)   /* early expansion weights on/off (0) */                                                 \
    X(B9_ENDGAME_TURNS, -1) /* units lose value over the last N turns (30) */                                  \
    X(B9_W_BLOCKED, -1) /* B: per used triangle still blocked by own units one turn later (0) */            \
    X(B9_W_STACK, -1)  /* B: per unit beyond the first on a house (0) */                                     \
    X(B9_OPP_MIX, -1)  /* C: opponent models, bits 1 growth, 2 idle, 4 top-style (1) */                       \
    X(B9_OPP_WORST, -1) /* C: weight of the worst opponent model vs the average (0) */                        \
    X(B9_OPP_TOP_EVALS, -1) /* C: evaluations of the top-style opponent prediction (300) */                   \
    X(B9_BUDGET_MS, 28) /* bot9 online search time per turn (bot9 default 35; limit 50, timeouts seen at 35) */ \
    X(B9_ROLLOUT, -1)  /* 5: lookahead turns after the searched turn, both sides on a spawn/clear/recapture policy (0) */ \
    X(B9_ROLL_SPAWN, -1) /* 5: rollout policy also spawns (0) */                                             \
    X(B9_ROLL_OPP, -1) /* 5: the opponent also follows the rollout policy (0: idle) */                        \
    X(PUMP_END, 10)    /* S_PUMP_SPAWN: no extra spawns in the last PUMP_END turns */                            \
    X(S_REFGROWTH, 1)  /* base plan of both players at the root = ladder bot growth loop (else v3 base plan) */ \
    X(S_SPAWN, 1)      /* spawn units from owned triangles */                                                   \
    X(S_ATTACK, 1)     /* attack big enemy stacks next to owned triangles */                                    \
    X(S_DEFEND, 1)     /* held corners keep enough units against adjacent enemy stacks */                       \
    X(S_HUNT, 1)       /* free units go to surround enemy stacks */                                             \
    X(S_EXPAND, 1)     /* leftover units walk toward houses we do not own */                                    \
    X(S_CYCLE, 1)      /* leave the corners of used triangles so they can be captured again */                  \
    X(S_SEARCH, 0)     /* improve our base plan by local search in the engine (v3 search; off: plain bot9) */                                \
    X(S_OPP, 1)        /* search predicts the opponent with the base plan (off: idle) */                        \
    X(S_THIN, 0)       /* no units on houses we own through all their neighbours */                             \
    X(S_SPREAD, 0)     /* leftover stacks split one unit per neighbour instead of moving whole */               \
    X(S_SPAWN_FRONT, 0) /* spawn on the corner nearest the next target (off: first corner) */                   \
    X(S_RUSH, 0)       /* early turns: prefer triangles toward the middle of the map */                         \
    X(S_HOLD, 0)       /* stop spawning above HOLD_UNITS units: keep triangles for points */                    \
    X(S_ENDGAME, 0)    /* last END_TURNS turns: no spawning, no vacating, only reachable triangles */           \
    X(S_DOMINATE, 0)   /* owning DOM_FRAC of the triangles: hold everything, go for the rest (80% wins) */      \
    X(S_CONTEST, 0)    /* prefer triangles the opponent is also about to capture */                             \
    X(S_STEAL, 0)      /* prefer enemy triangles (W_STEAL) over neutral ones */                                 \
    X(S_SNIPE, 0)      /* attack the last enemy-held corner of a triangle and move in the same turn */          \
    X(S_GUARD_ATTACK, 0) /* attack enemy stacks that threaten corners of our triangles */                       \
    X(S_SAFE, 0)       /* never step onto a house where we would have no own neighbour next to enemies */       \
    X(S_BLOCK, 0)      /* put a unit on a corner of triangles the opponent just used */                         \
    X(S_PATH_ADD, 0)   /* league 3: add a path that creates triangles we own */                                 \
    X(S_PATH_CUT, 0)   /* league 3: remove a path that destroys enemy triangles */                              \
    X(ROLLOUT, 2)      /* extra turns of base plans before evaluating */                                        \
    X(KICK, 2)         /* plan changes per search candidate */                                                  \
    X(ATK_MIN, 4)      /* attack a stack of at least this many units */                                         \
    X(SPAWN_CAP, 25)   /* never spawn above this many units */                                                 \
    X(SPAWN_STOP, 15)  /* no spawning in the last SPAWN_STOP turns */                                           \
    X(HOLD_UNITS, 14)  /* S_HOLD: spawn only below this many units */                                           \
    X(END_TURNS, 20)   /* S_ENDGAME: length of the endgame */                                                   \
    X(DOM_FRAC, 0.65)  /* S_DOMINATE: share of triangles owned that starts it */                                \
    X(RUSH_TURNS, 20)  /* S_RUSH: length of the opening */                                                      \
    X(W_RUSH, 1.0)     /* S_RUSH: extra value of a triangle at the centre */                                    \
    X(W_CONTEST, 0.5)  /* S_CONTEST: extra value per corner the opponent already owns */                        \
    X(W_BLOCK, 0.7)    /* S_BLOCK: target value of a blocking corner */                                         \
    X(PATH_GAIN, 2)    /* paths: minimum triangles gained (the used triangle is lost) */                       \
    X(HUNT_MIN, 2)     /* hunt stacks of at least this many units */                                            \
    X(HUNT_NEED, 4)    /* ... when surrounding needs at most this many units */                                 \
    X(ENDGAME, 30)     /* units lose value over the last ENDGAME turns */                                       \
    X(TRI_PLANS, 6)    /* triangles planned per turn */                                                         \
    X(W_COST_UNITS, 0.5) /* triangle choice: cost per unit needed (per turn of distance: 1) */                  \
    X(W_SCORE, 1.0)    /* score difference */                                                                   \
    X(W_TRI, 10.0)     /* owned triangle difference (capped by turns left) */                                   \
    X(W_UNIT, 8.0)     /* unit difference */                                                                    \
    X(W_HOUSE, 1.5)    /* owned house difference */                                                             \
    X(W_NEAR, 1.5)     /* capturable triangle with k corners owned: k*k */                                      \
    X(W_EXPOSE, 5.0)   /* per own unit one house away from being surrounded */                                  \
    X(W_EXPOSE_OPP, 3.0) /* same for enemy units, added */                                                      \
    X(W_STEAL, 2.0)    /* S_STEAL: target value of an enemy triangle vs a neutral one */                        \
    X(W_HUNT, 0.5)     /* target value per hunted enemy unit */                                                 \
    X(ITERS, 0)        /* search iterations per turn; 0: use the time budget (online). Arena and batch set it */ \
    X(BUDGET_MS, 40)   /* time per turn online */                                                               \
    X(FIRST_TURN_MS, 500)                                                                                       \
    X(SPEEDUP, 1)      /* local machines are ~7x faster than CodinGame; the arena sets it */                    \
    X(SEED, 12345)     /* search random seed */                                                                 \
    X(DEBUG, 0)        /* 1: debug lines on stderr (compiled out of shipped files, which define ONLINE) */

static const double WIN = 1e6;

// triangle actions: 0 none, 1..3 spawn on corner act-1, 4 attack house tgt, 5 add path corner pc -> tgt,
// 6 remove path corner pc -> tgt
struct Plan {
    vector<vector<int>> mv;    // mv[v][k]: units moved from v to its k-th neighbour
    vector<int> act, tgt, pc;  // per triangle
};

static Plan emptyPlan(const Game &g) {
    Plan P; P.mv.resize(g.n);
    for (int v = 0; v < g.n; v++) P.mv[v].assign(g.nb[v].size(), 0);
    P.act.assign(g.tri.size(), 0); P.tgt.assign(g.tri.size(), -1); P.pc.assign(g.tri.size(), 0);
    return P;
}
static int corner(const Tri &t, int k) { return k == 0 ? t.a : k == 1 ? t.b : t.c; }
static bool usable(const Game &g, const Tri &t, int p) { return t.owner == p && t.initialOwner == p; }
// enemy house next to the triangle with the most enemy units (-1 if none or the triangle cannot pay)
static int attackTarget(const Game &g, const Tri &t, int p) {
    if (!g.canUse(t, p, 1)) return -1;
    int o = 1 - p, best = -1;
    for (int v = 0; v < g.n; v++)
        if (g.units[o][v] > 0 && g.triHasNeighbor(t, v) && (best < 0 || g.units[o][v] > g.units[o][best])) best = v;
    return best;
}
static void addMove(const Game &g, Plan &P, int s, int w, int amt) {
    for (size_t k = 0; k < g.nb[s].size(); k++) if (g.nb[s][k] == w) { P.mv[s][k] += amt; return; }
}
static bool emptyTriangle(const Game &g, int a, int b, int c) {
    for (int x = 0; x < g.n; x++) if (g.inside(x, a, b, c)) return false;
    return true;
}

// ------------------------------------------------------------------------------------------------ engine glue
static void addTasks(const Game &g, int p, const Plan &P, vector<Game::Task> &out) {
    for (size_t i = 0; i < g.tri.size(); i++) {
        int a = P.act[i];
        if (!a) continue;
        auto &t = g.tri[i];
        Game::Task k; k.player = p;
        if (a == 4) { k.type = 0; k.a = t.a; k.b = t.b; k.c = t.c; k.d = P.tgt[i]; }
        else {
            int s = a <= 3 ? a - 1 : P.pc[i];
            k.a = corner(t, s); k.b = corner(t, (s + 1) % 3); k.c = corner(t, (s + 2) % 3);
            if (a <= 3) k.type = 2;
            else { k.type = a == 5 ? 3 : 4; k.d = P.tgt[i]; if (k.type == 3) k.cost = g.dist2(k.a, k.d); }
        }
        out.push_back(k);
    }
    for (int v = 0; v < g.n; v++)
        for (size_t k = 0; k < g.nb[v].size(); k++)
            if (P.mv[v][k] > 0) { Game::Task m; m.type = 1; m.player = p; m.a = v; m.b = g.nb[v][k]; m.d = P.mv[v][k]; out.push_back(m); }
}
static void play(Game &h, const Plan &a, const Plan *b) {  // a: player 0, b: player 1 (null: idle)
    vector<Game::Task> ts;
    addTasks(h, 0, a, ts);
    if (b) addTasks(h, 1, *b, ts);
    h.runTasks(ts);
    while (h.finalizeTurn()) {}
}
static string commands(const Game &g, const Plan &P) {
    static const char *names[] = {"ATTACK", "MOVE", "SPAWN", "ADD_PATH", "REMOVE_PATH"};
    string s;
    vector<Game::Task> ts; addTasks(g, 0, P, ts);
    for (auto &t : ts) {
        if (!s.empty()) s += ';';
        s += names[t.type];
        if (t.type == 1) s += " " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.d);
        else {
            s += " " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.c);
            if (t.type != 2) s += " " + to_string(t.d);
        }
    }
    return s.empty() ? "WAIT" : s;
}

struct Bot : BotBase {
#define X(name, def) double name = def;
    V4R_PARAMS
#undef X
    int D[NODE_COUNT][NODE_COUNT];  // hop distances of the current graph
    mt19937 rng;
    Game g;
    int turnNo = 0;
    Budget budget;

    growth::Planner gp[2];  // ladder bot growth loop, one per player

    bot9::B9 b9;            // ladder bot turn logic

    // growth loop commands of player p as a Plan (moves become the engine's first step toward their target)
    Plan growthPlan(const Game &g0, int p, int turn) {
        Game g = g0;
        return fromTasks(g0, p, growth::growthTasks(g, p, gp[p], turn, turn == 1));
    }
    Plan fromTasks(const Game &g0, int p, const vector<Game::Task> &ts) {
        Plan P = emptyPlan(g0);
        vector<int> sent(g0.n, 0);
        for (auto &t : ts) {
            if (t.type == 1) {
                int amt = min(t.d, g0.rem[p][t.a] - sent[t.a]);
                if (amt <= 0) continue;
                auto d = g0.bfs(t.b);
                for (int nx : g0.nb[t.a]) if (d[nx] < d[t.a]) { addMove(g0, P, t.a, nx, amt); sent[t.a] += amt; break; }
                continue;
            }
            for (size_t i = 0; i < g0.tri.size(); i++) {
                auto &u = g0.tri[i];
                if (!(g0.triHasNode(u, t.a) && g0.triHasNode(u, t.b) && g0.triHasNode(u, t.c))) continue;
                int k = u.a == t.a ? 0 : u.b == t.a ? 1 : 2;
                if (t.type == 2) P.act[i] = 1 + k;
                else if (t.type == 0) { P.act[i] = 4; P.tgt[i] = t.d; }
                else { P.act[i] = t.type == 3 ? 5 : 6; P.pc[i] = k; P.tgt[i] = t.d; }
                break;
            }
        }
        return P;
    }

    Bot(const ParamGet &get) {
#define X(name, def) if (const char *v = get(#name)) name = atof(v);
        V4R_PARAMS
#undef X
        rng.seed((unsigned)SEED);
        if (B9_W_UNIT >= 0) b9.W_UNIT = B9_W_UNIT;
        if (B9_W_TRI >= 0) b9.W_TRI = B9_W_TRI;
        if (B9_W_HOUSE >= 0) b9.W_HOUSE = B9_W_HOUSE;
        if (B9_W_CORNER >= 0) b9.W_CORNER = B9_W_CORNER;
        if (B9_W_THREAT >= 0) b9.W_THREAT = B9_W_THREAT;
        if (B9_MARGIN >= 0) b9.MARGIN = B9_MARGIN;
        if (B9_EXPAND >= 0) b9.EXPAND = (int)B9_EXPAND;
        if (B9_ENDGAME_TURNS >= 0) b9.ENDGAME_TURNS = (int)B9_ENDGAME_TURNS;
        if (B9_ROLLOUT >= 0) b9.ROLLOUT = (int)B9_ROLLOUT;
        if (B9_ROLL_SPAWN >= 0) b9.ROLL_SPAWN = (int)B9_ROLL_SPAWN;
        if (B9_ROLL_OPP >= 0) b9.ROLL_OPP = (int)B9_ROLL_OPP;
        if (B9_BUDGET_MS >= 0) b9.BUDGET_MS = B9_BUDGET_MS;
        if (B9_W_BLOCKED >= 0) b9.W_BLOCKED = B9_W_BLOCKED;
        if (B9_W_STACK >= 0) b9.W_STACK = B9_W_STACK;
        if (B9_OPP_MIX >= 0) b9.OPP_MIX = (int)B9_OPP_MIX;
        if (B9_OPP_WORST >= 0) b9.OPP_WORST = B9_OPP_WORST;
        if (B9_OPP_TOP_EVALS >= 0) b9.OPP_TOP_EVALS = (int)B9_OPP_TOP_EVALS;
    }
#ifndef ONLINE
#define DLOG(...) do { if (DEBUG) fprintf(stderr, __VA_ARGS__); } while (0)
#else
#define DLOG(...) do {} while (0)
#endif

    // S_SAFE: after stepping from s to w, w has no own neighbour while enemies are next to it
    bool unsafe(const Game &g, int p, int s, int w) {
        int o = 1 - p, mine = 0, enemy = 0;
        for (int x : g.nb[w]) { if (g.units[p][x] > 0 && x != s) mine++; if (g.units[o][x] > 0) enemy++; }
        return enemy > 0 && mine == 0;
    }
    int nextStep(const Game &g, int p, int s, int c) {
        int o = 1 - p, best = -1, bs = INT_MIN;
        for (int w : g.nb[s]) {
            if (D[w][c] != D[s][c] - 1) continue;
            int sc = g.units[p][w] - 2 * g.units[o][w];
            if (S_SAFE && w != c && unsafe(g, p, s, w)) sc -= 1000;
            if (sc > bs) { bs = sc; best = w; }
        }
        if (S_SAFE && bs <= -1000 + 2 * NODE_COUNT && best != c && best >= 0 && unsafe(g, p, s, best)) return -1;
        return best;
    }

    // best path action of a usable triangle (league 3): gain in triangles, corner index, target house
    int pathAction(const Game &g, int p, const Tri &t, const vector<int> &own, int &bestK, int &bestD, int &type) {
        int o = 1 - p, best = 0;
        if (!g.canUse(t, p, 1)) return 0;
        for (int k = 0; k < 3; k++) {
            int a = corner(t, k);
            if (S_PATH_ADD)
                for (int d = 0; d < g.n; d++) {
                    if (d == a || g.adjacent(a, d) || g.dist(a, d) > MAX_PATH_LENGTH || own[a] != p || own[d] != p) continue;
                    int gain = 0;
                    for (int x : g.nb[a]) if (g.adjacent(x, d) && own[x] == p && emptyTriangle(g, a, d, x)) gain++;
                    if (gain > best && !g.blocked(a, d)) { best = gain; bestK = k; bestD = d; type = 5; }
                }
            if (S_PATH_CUT)
                for (int d : g.nb[a]) {
                    if (g.triHasNode(t, d)) continue;
                    int gain = 0;
                    for (auto &u : g.tri)
                        if (g.triHasNode(u, a) && g.triHasNode(u, d)) gain += u.owner == o ? 1 : u.owner == p ? -1 : 0;
                    if (gain > best) { best = gain; bestK = k; bestD = d; type = 6; }
                }
        }
        return best;
    }

    // ------------------------------------------------------------------------------------------------ base plan
    Plan basePlan(const Game &g, int p, int turn, bool root = false) {
        int o = 1 - p, n = g.n, left = 200 - turn, T = g.tri.size();
        Plan P = emptyPlan(g);
        vector<int> spare(n), own(n), need(n, 0), hneed(n, 0);
        vector<double> val(n, 0), hval(n, 0);
        vector<char> hold(n, 0);
        for (int v = 0; v < n; v++) { spare[v] = g.rem[p][v]; own[v] = g.nodeOwner(v); }
        int total = g.totalUnits(p);
        bool endgame = S_ENDGAME && left <= END_TURNS;
        bool dominate = S_DOMINATE && g.ownedTris(p) >= DOM_FRAC * T;
        auto triValue = [&](const Tri &t) {
            double w = 1;
            if (t.owner == o && S_STEAL) w *= W_STEAL;
            if (S_CONTEST && t.owner != o && t.can[o]) {
                int ko = (own[t.a] == o) + (own[t.b] == o) + (own[t.c] == o);
                w *= 1 + W_CONTEST * ko;
            }
            if (S_RUSH && turn <= RUSH_TURNS) { double cx = (g.X[t.a] + g.X[t.b] + g.X[t.c]) / 3.0; w *= 1 + W_RUSH * (1 - fabs(cx - 960) / 960); }
            if (dominate) w *= 3;
            return w;
        };
        // targets: missing corners of capturable triangles
        for (auto &t : g.tri) {
            if (!t.can[p] || t.owner == p) continue;
            int miss = 0;
            for (int k = 0; k < 3; k++) miss += own[corner(t, k)] != p;
            if (!miss) continue;
            double w = triValue(t) / miss;
            for (int k = 0; k < 3; k++) {
                int c = corner(t, k);
                if (own[c] == p) { if (miss == 1) hold[c] = 1; continue; }
                need[c] = max(need[c], max(1, g.units[o][c] + 1 - g.units[p][c]));
                val[c] += w;
                if (g.units[p][c] > 0) hold[c] = 1;
            }
        }
        // targets: houses around enemy stacks we can surround
        if (S_HUNT)
            for (int v = 0; v < n; v++) {
                if (g.units[o][v] < HUNT_MIN) continue;
                int miss = 0, tot = 0;
                for (int w : g.nb[v]) if (!(g.units[p][w] > g.units[o][w])) { miss++; tot += g.units[o][w] + 1 - g.units[p][w]; }
                if (!miss || tot > HUNT_NEED) continue;
                for (int w : g.nb[v])
                    if (!(g.units[p][w] > g.units[o][w])) { hneed[w] = max(hneed[w], g.units[o][w] + 1 - g.units[p][w]); hval[w] += W_HUNT * g.units[o][v] / miss; }
            }
        // targets: one corner of each triangle the opponent just used (they must own it again to recapture)
        if (S_BLOCK)
            for (auto &t : g.tri) {
                if (t.owner != -1 || t.can[o]) continue;
                int bc = -1, bd = NODE_COUNT;
                for (int k = 0; k < 3; k++) {
                    int c = corner(t, k);
                    if (g.units[p][c] > g.units[o][c]) { bc = -1; break; }  // already blocked
                    for (int s = 0; s < n; s++) if (g.rem[p][s] > 0 && D[s][c] < bd) { bd = D[s][c]; bc = c; }
                }
                if (bc >= 0) { hneed[bc] = max(hneed[bc], g.units[o][bc] + 1 - g.units[p][bc]); hval[bc] += W_BLOCK; }
            }
        // triangle actions
        vector<char> sniped(n, 0);
        int cap = S_HOLD ? min(SPAWN_CAP, HOLD_UNITS) : SPAWN_CAP;
        for (size_t i = 0; i < g.tri.size(); i++) {
            auto &t = g.tri[i];
            if (!usable(g, t, p)) continue;
            bool pay = g.canUse(t, p, 1);
            // snipe: kill the enemy units on the last corner we miss of a capturable triangle, step in this turn
            if (S_SNIPE && pay) {
                int bc = -1, bs = -1;
                for (auto &u : g.tri) {
                    if (!u.can[p] || u.owner == p) continue;
                    int miss = 0, mc = -1;
                    for (int k = 0; k < 3; k++) if (own[corner(u, k)] != p) { miss++; mc = corner(u, k); }
                    if (miss != 1 || g.units[o][mc] == 0 || sniped[mc] || !g.triHasNeighbor(t, mc)) continue;
                    for (int s : g.nb[mc])
                        if (spare[s] - (g.triHasNode(t, s) ? 1 : 0) >= 1 + (own[s] == p && hold[s] ? 1 : 0)) { bc = mc; bs = s; break; }
                    if (bc >= 0) break;
                }
                if (bc >= 0) {
                    P.act[i] = 4; P.tgt[i] = bc; sniped[bc] = 1;
                    for (int k = 0; k < 3; k++) spare[corner(t, k)]--;
                    addMove(g, P, bs, bc, 1); spare[bs]--;
                    continue;
                }
            }
            // guard: attack enemy stacks next to a corner of one of our triangles that they could take
            if (S_GUARD_ATTACK && pay) {
                int bh = -1;
                for (int h = 0; h < n; h++) {
                    if (g.units[o][h] == 0 || !g.triHasNeighbor(t, h)) continue;
                    bool threat = false;
                    for (auto &u : g.tri)
                        if (u.owner == p) for (int k = 0; k < 3; k++) { int c = corner(u, k); if (g.adjacent(c, h) && g.units[o][h] >= g.units[p][c]) threat = true; }
                    if (threat && (bh < 0 || g.units[o][h] > g.units[o][bh])) bh = h;
                }
                if (bh >= 0) { P.act[i] = 4; P.tgt[i] = bh; for (int k = 0; k < 3; k++) spare[corner(t, k)]--; continue; }
            }
            if (S_ATTACK) {
                int h = attackTarget(g, t, p);
                if (h >= 0 && g.units[o][h] >= ATK_MIN) {
                    P.act[i] = 4; P.tgt[i] = h;
                    for (int k = 0; k < 3; k++) spare[corner(t, k)]--;
                    continue;
                }
            }
            if (root && g.league >= 3 && (S_PATH_ADD || S_PATH_CUT) && pay) {
                int k = 0, d = -1, type = 0;
                if (pathAction(g, p, t, own, k, d, type) >= PATH_GAIN) {
                    P.act[i] = type; P.pc[i] = k; P.tgt[i] = d;
                    for (int kk = 0; kk < 3; kk++) spare[corner(t, kk)]--;
                    continue;
                }
            }
            if (S_SPAWN && !endgame && !dominate && total < cap && left > SPAWN_STOP) {
                int bk = 0;
                if (S_SPAWN_FRONT) {
                    int bd = INT_MAX;
                    for (int k = 0; k < 3; k++)
                        for (int x = 0; x < n; x++) if (need[x] > 0 && D[corner(t, k)][x] < bd) { bd = D[corner(t, k)][x]; bk = k; }
                }
                P.act[i] = 1 + bk; total++;
                continue;
            }
            for (int k = 0; k < 3; k++) hold[corner(t, k)] = 1;  // kept triangle: hold its corners
        }
        for (int v = 0; v < n; v++) spare[v] = max(0, spare[v]);
        // corners of triangles we used (or use now) must be emptied before the triangle can be captured again
        vector<char> vac(n, 0);
        if (S_CYCLE && !endgame && !dominate) {
            vector<char> kept(n, 0);
            for (size_t i = 0; i < g.tri.size(); i++) {
                auto &t = g.tri[i];
                bool used = (!t.can[p] && t.owner != p) || (P.act[i] >= 1 && P.act[i] <= 3);
                for (int k = 0; k < 3; k++) { if (used) vac[corner(t, k)] = 1; if (t.owner == p && P.act[i] == 0) kept[corner(t, k)] = 1; }
            }
            for (int v = 0; v < n; v++) if (kept[v]) vac[v] = 0; else if (vac[v]) { hold[v] = 0; need[v] = 0; }
        }
        vector<int> need0 = need;
        // units that stay to hold houses
        for (int v = 0; v < n; v++) {
            if (spare[v] <= 0 || !hold[v]) continue;
            int keep = 1;
            if (S_DEFEND) {
                int mx = 0;
                for (int w : g.nb[v]) mx = max(mx, g.units[o][w]);
                keep = max(keep, g.units[o][v] + mx + 1);
            }
            if (S_THIN && g.units[o][v] == 0 && !g.nb[v].empty()) {  // owned through its neighbours: no units needed
                bool all = true;
                for (int w : g.nb[v]) if (!(g.units[p][w] > g.units[o][w] && hold[w])) { all = false; break; }
                if (all) keep = 0;
            }
            if (need[v] > 0) keep = spare[v];
            spare[v] -= min(spare[v], keep);
        }
        if (p == 0) {
            int nt = 0, ns = 0, nv = 0, nh = 0;
            for (int v = 0; v < n; v++) { nt += need[v] > 0; ns += spare[v]; nv += vac[v]; nh += hold[v]; }
            DLOG("base t%d: targets %d spare %d vacate %d hold %d units %d\n", turn, nt, ns, nv, nh, g.totalUnits(0));
        }
        // triangle by triangle: the one cheapest to complete gets units on all its missing corners
        vector<int> arrive(n, 0);
        for (int v = 0; v < n; v++) if (sniped[v]) arrive[v] = 1 + g.units[p][v];
        vector<char> doneT(g.tri.size(), 0);
        auto missNeed = [&](int c) { return own[c] == p ? 0 : max(1, g.units[o][c] + 1 - g.units[p][c]) - arrive[c]; };
        auto nearestSrc = [&](int c) { int bs = -1; for (int s = 0; s < n; s++) if (spare[s] > 0 && s != c && D[s][c] < NODE_COUNT && (bs < 0 || D[s][c] < D[bs][c])) bs = s; return bs; };
        for (int iter = 0; iter < TRI_PLANS; iter++) {
            int bt = -1; double bsc = 0;
            for (size_t i = 0; i < g.tri.size(); i++) {
                auto &t = g.tri[i];
                if (doneT[i] || !t.can[p] || t.owner == p) continue;
                int maxD = 0, units = 0; bool ok = true;
                for (int k = 0; k < 3 && ok; k++) {
                    int c = corner(t, k), nd = missNeed(c);
                    if (nd <= 0) continue;
                    int s = nearestSrc(c);
                    if (s < 0) { ok = false; break; }
                    maxD = max(maxD, D[s][c]); units += nd;
                }
                if (!ok || (endgame && maxD >= left)) continue;
                double sc = triValue(t) / (1 + maxD + W_COST_UNITS * units);
                if (sc > bsc) { bsc = sc; bt = i; }
            }
            if (bt < 0) break;
            doneT[bt] = 1;
            for (int k = 0; k < 3; k++) {
                int c = corner(g.tri[bt], k), nd = missNeed(c);
                while (nd > 0) {
                    int s = nearestSrc(c);
                    if (s < 0) break;
                    int amt = min(spare[s], nd), w = nextStep(g, p, s, c);
                    if (w < 0) break;
                    addMove(g, P, s, w, amt); spare[s] -= amt; nd -= amt; arrive[c] += amt;
                }
            }
        }
        // hunting and blocking: free units to single houses, best value per distance first
        while (true) {
            double best = 0; int bs = -1, bc = -1;
            for (int s = 0; s < n; s++) {
                if (spare[s] <= 0) continue;
                for (int c = 0; c < n; c++) {
                    if (hneed[c] <= 0 || c == s || D[s][c] >= NODE_COUNT) continue;
                    double sc = hval[c] / (1 + D[s][c]);
                    if (sc > best) { best = sc; bs = s; bc = c; }
                }
            }
            if (bs < 0) break;
            int amt = min(spare[bs], hneed[bc]), w = nextStep(g, p, bs, bc);
            if (w < 0) { hneed[bc] = 0; continue; }
            addMove(g, P, bs, w, amt); spare[bs] -= amt; hneed[bc] -= amt;
        }
        // leftover units on corners to empty step to a neighbour outside them, toward the targets
        for (int s = 0; s < n; s++) {
            if (!vac[s] || spare[s] <= 0) continue;
            int bw = -1; double bsc = -1e9;
            for (int w : g.nb[s]) {
                if (vac[w] || (S_SAFE && unsafe(g, p, s, w))) continue;
                int dm = NODE_COUNT;
                for (int x = 0; x < n; x++) if (need0[x] > 0) dm = min(dm, D[w][x]);
                double sc = -dm + 0.5 * (g.units[p][w] - 2 * g.units[o][w]);
                if (sc > bsc) { bsc = sc; bw = w; }
            }
            if (bw >= 0) { addMove(g, P, s, bw, spare[s]); spare[s] = 0; }
        }
        // leftover units walk toward houses we do not own (S_SPREAD: one unit per neighbour)
        if (S_EXPAND)
            for (int s = 0; s < n; s++) {
                if (spare[s] <= 0) continue;
                if (S_SPREAD && spare[s] > 1) {
                    for (int w : g.nb[s]) {
                        if (spare[s] <= 1) break;
                        if (own[w] == p || g.units[o][w] > 0 || (S_SAFE && unsafe(g, p, s, w))) continue;
                        addMove(g, P, s, w, 1); spare[s]--;
                    }
                }
                int bx = -1;
                for (int x = 0; x < n; x++) if (own[x] != p && x != s && (bx < 0 || D[s][x] < D[s][bx])) bx = x;
                if (bx < 0 || D[s][bx] >= NODE_COUNT) continue;
                int w = nextStep(g, p, s, bx);
                if (w >= 0) { addMove(g, P, s, w, spare[s]); spare[s] = 0; }
            }
        return P;
    }

    // ------------------------------------------------------------------------------------------------ evaluation
    double evaluate(const Game &g, int p, int turn) {  // state after `turn` was played
        int o = 1 - p, left = max(0, 200 - turn), T = g.tri.size();
        int tp = g.ownedTris(p), to = g.ownedTris(o), up = g.totalUnits(p), uo = g.totalUnits(o);
        double ds = g.score[p] - g.score[o];
        if (tp >= T * 0.8) return WIN + ds;
        if (to >= T * 0.8) return -WIN + ds;
        if (up == 0 && tp == 0) return -WIN + ds;
        if (uo == 0 && to == 0) return WIN + ds;
        if (left == 0) return (ds > 0 ? WIN : ds < 0 ? -WIN : 0) + ds;
        double v = W_SCORE * ds + min(W_TRI, (double)left) * (tp - to) + W_UNIT * min(1.0, left / (double)ENDGAME) * (up - uo);
        int own[NODE_COUNT];
        for (int x = 0; x < g.n; x++) { own[x] = g.nodeOwner(x); v += W_HOUSE * (own[x] == p ? 1 : own[x] == o ? -1 : 0); }
        for (auto &t : g.tri) {
            if (t.owner == -1 || t.owner == o) if (t.can[p]) { int k = (own[t.a] == p) + (own[t.b] == p) + (own[t.c] == p); if (k < 3) v += W_NEAR * k * k; }
            if (t.owner == -1 || t.owner == p) if (t.can[o]) { int k = (own[t.a] == o) + (own[t.b] == o) + (own[t.c] == o); if (k < 3) v -= W_NEAR * k * k; }
        }
        for (int x = 0; x < g.n; x++)
            for (int q = 0; q < 2; q++) {
                if (!g.units[q][x]) continue;
                int free = 0;
                for (int w : g.nb[x]) free += !(g.units[1 - q][w] > g.units[q][w]);
                if (free <= 1) v += (q == p ? -W_EXPOSE : W_EXPOSE_OPP) * g.units[q][x];
            }
        return v;
    }

    // ------------------------------------------------------------------------------------------------ search
    double scorePlan(const Game &g, const Plan &mine, const Plan *opp, int turn) {
        Game h = g;
        play(h, mine, opp);
        int t = turn;
        for (int r = 0; r < ROLLOUT && t < 200; r++) {
            t++;
            Plan a = basePlan(h, 0, t), b = S_OPP ? basePlan(h, 1, t) : Plan();
            play(h, a, S_OPP ? &b : nullptr);
        }
        return evaluate(h, 0, t);
    }
    void mutate(const Game &g, Plan &P) {
        vector<int> movable, tris;
        for (int v = 0; v < g.n; v++) if (g.rem[0][v] > 0 && !g.nb[v].empty()) movable.push_back(v);
        for (size_t i = 0; i < g.tri.size(); i++) if (usable(g, g.tri[i], 0)) tris.push_back(i);
        if (movable.empty() && tris.empty()) return;
        if (movable.empty() || (!tris.empty() && rng() % 4 == 0)) {
            int i = tris[rng() % tris.size()];
            int h = attackTarget(g, g.tri[i], 0), a = rng() % (h >= 0 ? 5 : 4);
            P.act[i] = a; P.tgt[i] = a == 4 ? h : -1;
            return;
        }
        int v = movable[rng() % movable.size()], deg = g.nb[v].size();
        int stay = g.rem[0][v];
        for (int k = 0; k < deg; k++) stay -= P.mv[v][k];
        stay = max(0, stay);
        auto cnt = [&](int opt) { return opt == 0 ? stay : P.mv[v][opt - 1]; };
        vector<int> from;
        for (int opt = 0; opt <= deg; opt++) if (cnt(opt) > 0) from.push_back(opt);
        if (from.empty()) return;
        int i = from[rng() % from.size()], j = rng() % (deg + 1);
        if (j == i) j = (j + 1) % (deg + 1);
        int amt = rng() % 2 ? cnt(i) : 1 + rng() % cnt(i);
        if (i > 0) P.mv[v][i - 1] -= amt;
        if (j > 0) P.mv[v][j - 1] += amt;
    }

    // S_PUMP*: rewrites the bot9 command line (top-player economy: spawn, clear the corners, recapture, spawn again)
    string pump(const string &line, int turn) {
        Game h = g; vector<Game::Task> ts; string err; h.parse(0, line, ts, err);
        vector<array<int, 3>> mv;  // from, first step, amount
        vector<Game::Task> other;
        for (auto &t : ts) {
            if (t.type != 1) { other.push_back(t); continue; }
            int amt = min(t.d, g.rem[0][t.a]);
            for (int nx : g.nb[t.a]) if (D[t.b][nx] < D[t.b][t.a]) { mv.push_back({t.a, nx, amt}); break; }
        }
        vector<char> used(g.tri.size(), 0);
        for (auto &t : other) if (Tri *tr = g.findTri(t.a, t.b, t.c)) used[tr - &g.tri[0]] = 1;
        if (S_PUMP_SPAWN && turn <= 200 - PUMP_END)
            for (size_t i = 0; i < g.tri.size(); i++) {
                auto &t = g.tri[i];
                if (used[i] || !g.canUse(t, 0, 0)) continue;
                int best = t.a, bv = INT_MIN;  // spawn on the corner with the most free neighbours (frontier)
                for (int v : {t.a, t.b, t.c}) {
                    int f = 0; for (int w : g.nb[v]) if (!g.triHasNode(t, w)) f += g.units[1][w] ? -2 : 1;
                    if (f > bv) { bv = f; best = v; }
                }
                int o[3] = {t.a, t.b, t.c}; int k = best == t.a ? 0 : best == t.b ? 1 : 2;
                Game::Task s; s.type = 2; s.player = 0; s.a = best; s.b = o[(k + 1) % 3]; s.c = o[(k + 2) % 3];
                other.push_back(s); used[i] = 1;
            }
        // corners that must be empty at the end of this turn: used (not yet reset) triangles
        vector<char> clear(g.n, 0), isCorner(g.n, 0);
        for (auto &t : g.tri) {
            for (int v : {t.a, t.b, t.c}) isCorner[v] = 1;
            if (S_PUMP && t.owner == -1 && !t.can[0]) for (int v : {t.a, t.b, t.c}) clear[v] = 1;
        }
        if (S_PUMP_KEEP) for (auto &t : g.tri) if (t.owner == 0) for (int v : {t.a, t.b, t.c}) clear[v] = 0;
        auto threat = [&](int x) {  // enemy-advantaged neighbours (surround risk)
            int k = 0; for (int w : g.nb[x]) k += g.units[1][w] > 0; return k;
        };
        if (S_PUMP) {
            for (auto &m : mv) if (clear[m[1]] && !clear[m[0]]) m[1] = m[0];  // do not walk onto a corner to clear
            vector<int> moving(g.n, 0);
            for (auto &m : mv) if (m[1] != m[0]) moving[m[0]] += m[2];
            for (auto &m : mv) if (clear[m[0]] && clear[m[1]]) { moving[m[0]] -= m[2]; m[2] = 0; }
            for (int v = 0; v < g.n; v++) {
                if (!clear[v]) continue;
                int left = g.rem[0][v] - moving[v];
                if (left <= 0) continue;
                int bx = -1; double bs = -1e9;
                for (int x : g.nb[v]) {
                    if (clear[x] || (int)g.nb[x].size() == 0) continue;
                    if (g.units[1][x] > 0) continue;
                    if ((int)g.nb[x].size() <= threat(x)) continue;  // would be surrounded
                    double sc = -2.0 * threat(x) - g.units[0][x] - (isCorner[x] ? 0.5 : 0);
                    for (int w : g.nb[x]) if (clear[w]) sc += 0.3;  // close to the triangle for the way back
                    if (sc > bs) { bs = sc; bx = x; }
                }
                if (bx >= 0) mv.push_back({v, bx, left});
            }
        }
        if (S_PUMP_BACK) {
            // a vacated triangle (reset, empty corners, not owned): send one adjacent unit onto every corner we do not own
            vector<int> spare(g.n, 0);
            for (int v = 0; v < g.n; v++) spare[v] = g.rem[0][v];
            for (auto &m : mv) if (m[1] != m[0]) spare[m[0]] -= m[2];
            vector<char> taken(g.n, 0);
            for (auto &t : g.tri) {
                if (t.owner != -1 || !t.can[0] || g.units[0][t.a] + g.units[0][t.b] + g.units[0][t.c] > 0) continue;
                if (g.units[1][t.a] + g.units[1][t.b] + g.units[1][t.c] > 0) continue;
                vector<array<int, 2>> plan; bool ok = true;
                for (int c : {t.a, t.b, t.c}) {
                    int src = -1;
                    for (int w : g.nb[c]) if (!g.triHasNode(t, w) && spare[w] > (taken[w] ? taken[w] : 0) && !clear[w]) { src = w; break; }
                    if (src < 0) { ok = false; break; }
                    taken[src]++; plan.push_back({src, c});
                }
                if (!ok) { for (auto &q : plan) taken[q[0]]--; continue; }
                for (auto &q : plan) mv.push_back({q[0], q[1], 1});
            }
            // keep the totals per source within the units there
            vector<int> out(g.n, 0);
            for (auto &m : mv) if (m[1] != m[0]) { int a = min(m[2], g.rem[0][m[0]] - out[m[0]]); m[2] = max(0, a); out[m[0]] += m[2]; }
        }
        string s;
        for (auto &t : other) {
            if (!s.empty()) s += ';';
            if (t.type == 2) s += "SPAWN " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.c);
            else if (t.type == 0) s += "ATTACK " + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.c) + " " + to_string(t.d);
            else s += string(t.type == 3 ? "ADD_PATH " : "REMOVE_PATH ") + to_string(t.a) + " " + to_string(t.b) + " " + to_string(t.c) + " " + to_string(t.d);
        }
        for (auto &m : mv) if (m[1] != m[0] && m[2] > 0) { if (!s.empty()) s += ';'; s += "MOVE " + to_string(m[0]) + " " + to_string(m[1]) + " " + to_string(m[2]); }
        return s.empty() ? "WAIT" : s;
    }

    string turn(istream &in) override {
        if (!readTurn(in, g, turnNo == 0)) return "";
        int turn = ++turnNo;
        budget.start((turn == 1 ? FIRST_TURN_MS : BUDGET_MS) / SPEEDUP, (long)ITERS);
        if (!S_BOT9 || S_SEARCH || S_PUMP || S_PUMP_SPAWN || S_PUMP_BACK)  // hop table: not needed by plain bot9 turns
            for (int s = 0; s < g.n; s++) { auto d = g.bfs(s); for (int x = 0; x < g.n; x++) D[s][x] = d[x]; }
        if (S_BOT9) {
            istringstream text(g.input(0, turn == 1, g.league >= 3));
            b9.speedup = SPEEDUP; b9.evalLimit = ITERS > 0 ? (long)(ITERS * B9_EPI) : 0;
            string line = b9.turnStep(text);
            DLOG("bot9 t%d evals %ld\n", turn, b9.lastEvals);
            if (S_PUMP || S_PUMP_SPAWN || S_PUMP_BACK) line = pump(line, turn);
            if (!S_SEARCH) return line.empty() ? "WAIT" : line;
            Game h = g; vector<Game::Task> ts; string err; h.parse(0, line, ts, err);
            Plan best = fromTasks(g, 0, ts), opp = S_OPP ? basePlan(g, 1, turn) : Plan();
            const Plan *op = S_OPP ? &opp : nullptr;
            double bestV = scorePlan(g, best, op, turn);
            Plan cur = best; double curV = bestV;
            while (budget.more()) {
                Plan cand = cur;
                int kicks = 1 + rng() % max(1, (int)KICK);
                for (int k = 0; k < kicks; k++) mutate(g, cand);
                double v = scorePlan(g, cand, op, turn);
                if (v >= curV) { cur = cand; curV = v; if (v > bestV) { best = cand; bestV = v; } }
            }
            return commands(g, best);
        }
        Plan best = S_REFGROWTH ? growthPlan(g, 0, turn) : basePlan(g, 0, turn, true);
        Plan opp = S_REFGROWTH ? growthPlan(g, 1, turn) : Plan();  // keeps the opponent's planner in step every turn
        if (S_SEARCH) {
            if (S_OPP && !S_REFGROWTH) opp = basePlan(g, 1, turn);
            const Plan *op = S_OPP ? &opp : nullptr;
            double bestV = scorePlan(g, best, op, turn);
            Plan cur = best; double curV = bestV;
            while (budget.more()) {
                Plan cand = cur;
                int kicks = 1 + rng() % max(1, (int)KICK);
                for (int k = 0; k < kicks; k++) mutate(g, cand);
                double v = scorePlan(g, cand, op, turn);
                if (v >= curV) { cur = cand; curV = v; if (v > bestV) { best = cand; bestV = v; } }
            }
        }
        return commands(g, best);
    }
};
}  // namespace v4r
#undef DLOG

#define X(name, def) #name "=" #def " "
BOT_MAIN("v4r", v4r::Bot, V4R_PARAMS)
#undef X
