// v6 (Gold): v5r (bot9 = growth loop + one-turn engine search, fast simulator, paths in the search) plus
// W_CONTEST (houses the opponent can outnumber next turn) and a per-thread CPU clock in the arena (SPEEDUP > 1),
// so many parallel games stay fair. See LEARNINGS.md.
#include "api.h"
#include "bot9.h"

// B9_* = -1 keeps bot9's default (in brackets)
#define V6_PARAMS                                                                                   \
    X(SEED, 1)                                                                                       \
    X(ITERS, 0)           /* > 0: search budget B9_EPI * ITERS evaluations (arena, batch); 0: time */ \
    X(SPEEDUP, 1)         /* time budget divisor (local machines are ~7x faster than CodinGame) */   \
    X(B9_EPI, 9)          /* evaluations per ITERS */                                                \
    X(B9_BUDGET_MS, 30)   /* turn time online, from input read (limit 50 ms; 35 timed out once) */  \
    X(B9_W_UNIT, -1)      /* unit (12) */                                                            \
    X(B9_W_TRI, -1)       /* owned triangle (10) */                                                  \
    X(B9_W_HOUSE, -1)     /* held house (2) */                                                       \
    X(B9_W_CORNER, -1)    /* capturable corner (1.5) */                                              \
    X(B9_W_THREAT, -1)    /* unit the opponent can surround next turn (8) */                         \
    X(B9_MARGIN, -1)      /* eval gain needed to leave the growth plan (2) */                        \
    X(B9_EXPAND, -1)      /* early expansion weights on/off (0) */                                   \
    X(B9_ENDGAME_TURNS, -1) /* units lose value over the last N turns (30) */                        \
    X(B9_W_BLOCKED, 8)    /* used triangle still blocked by own units one turn later */             \
    X(B9_W_STACK, 0)      /* per unit beyond the first on a house (< 0: bonus) */                     \
    X(B9_OPP_MIX, -1)     /* opponent models: bit 1 growth loop, 2 idle (1) */                       \
    X(B9_OPP_WORST, -1)   /* weight of the worst opponent model vs the average (0) */                \
    X(B9_W_CONTEST, 0)    /* held house the opponent can outnumber next turn */                      \
    X(B9_GROUPS, 0)       /* group moves in the search: 1 capture, 2 vacate, 3 both */              \
    X(B9_GROUP_MAX, 4)    /* max units a capture group move sends */                                 \
    X(B9_PATH_FIX, 0)     /* keep the W_BLOCKED penalty when a path changes the triangle list */     \
    X(B9_PATHS, 1)        /* path options in the search (0: none; they only cost search time) */     \
    X(B9_FIRST_MS, 850)   /* turn-1 time online without the opening (limit 1000 ms) */              \
    X(STALL, 0)           /* after this many WAIT turns in a row, follow the growth plan (0: off) */  \
    X(OPEN, 0)            /* 1: turn-1 opening plan (rollouts of our own bot vs an idle opponent) */  \
    X(OPEN_K, 8)          /* plan length in turns */                                                 \
    X(OPEN_MS, 820)       /* turn-1 rollouts end this long after the turn started (online ms; limit 1000) */\
    X(OPEN_N, 40)         /* rollouts when ITERS > 0 (deterministic) */                              \
    X(OPEN_EVALS, 900)    /* search evaluations per rollout turn */                                  \
    X(OPEN_SEEDS, 8)      /* fresh rollouts before branching from the best one */                    \
    X(OPEN_MUT, 2000)     /* growth planner mutations per rollout turn (10000 in the real turn) */   \
    X(OPEN_GUARD, 2)      /* stop following when an enemy unit is this many steps from ours */       \
    X(OPEN_WT, 0.9)       /* objective: units + OPEN_WT * owned triangles + OPEN_WH * held houses */ \
    X(OPEN_WH, 0.1)

namespace v6 {
struct Bot : BotBase {
#define X(name, def) double name = def;
    V6_PARAMS
#undef X
    bot9::B9 b9;
    explicit Bot(const ParamGet &get) {
#define X(name, def) if (const char *v = get(#name)) name = atof(v);
        V6_PARAMS
#undef X
        b9.rng.seed((unsigned)SEED + 6);  // bot9's own default seed is 7
        auto set = [](double p, auto &field) { if (p >= 0) field = p; };
        set(B9_BUDGET_MS, b9.BUDGET_MS);
        set(B9_W_UNIT, b9.W_UNIT); set(B9_W_TRI, b9.W_TRI); set(B9_W_HOUSE, b9.W_HOUSE); set(B9_W_CORNER, b9.W_CORNER);
        set(B9_W_THREAT, b9.W_THREAT); set(B9_MARGIN, b9.MARGIN); set(B9_EXPAND, b9.EXPAND);
        set(B9_ENDGAME_TURNS, b9.ENDGAME_TURNS); set(B9_W_BLOCKED, b9.W_BLOCKED); b9.W_STACK = B9_W_STACK;
        set(B9_OPP_MIX, b9.OPP_MIX); set(B9_OPP_WORST, b9.OPP_WORST); b9.W_CONTEST = B9_W_CONTEST;
        b9.GROUPS = (int)B9_GROUPS; b9.GROUP_MAX = (int)B9_GROUP_MAX; b9.PATH_FIX = (int)B9_PATH_FIX; b9.FIRST_MS = B9_FIRST_MS; b9.PATHS = (int)B9_PATHS;
    }
    // ---- opening plan ----
    struct Snap { bot9::B9 c; Game g; };   // rollout bot and game at the start of a turn
    vector<string> planLines;              // our command line per turn 1..K (index turn - 1)
    vector<Game> planState;                // predicted state at the start of turn 1..K
    bool following = false;
    int myTurn = 0;
    double tStart = 0;
    long rollouts = 0;
    double rolloutScore(const Game &g) {
        int h = 0; for (int i = 0; i < g.n; i++) h += g.units[0][i] > 0;
        return g.totalUnits(0) + OPEN_WT * g.ownedTris(0) + OPEN_WH * h;
    }
    // plays turns from..K from snapshot s (s = state at the start of turn `from`), appending lines/states
    double rollout(Snap s, int from, unsigned seed, vector<string> &lines, vector<Game> &states, vector<Snap> *snaps) {
        rollouts++;
        s.c.rng.seed(seed); s.c.boss.rng.seed(seed * 7919u + 13);
        for (int t = from; t <= (int)OPEN_K; t++) {
            if (snaps) snaps->push_back(s);
            states.push_back(s.g);
            istringstream in(s.g.input(0, false, false));
            string line = s.c.turnStep(in);
            lines.push_back(line);
            vector<Game::Task> tasks; string err;
            s.g.parse(0, line, tasks, err);
            s.g.runTasks(tasks);
            while (s.g.finalizeTurn()) {}
            if (s.g.totalUnits(0) == 0) break;
        }
        return rolloutScore(s.g);
    }
    void planOpening(const string &initText, const string &turnText) {
        double t0 = tStart;  // turn start: rollouts end OPEN_MS (online) after it, the rest of turn 1 fits in the margin
        double budget = OPEN_MS / max(1.0, SPEEDUP);
        Snap s0{b9, Game()};
        s0.c.evalLimit = (long)OPEN_EVALS; s0.c.OPP_MODEL = 0; s0.c.OPP_MIX = 1; s0.c.boss.mutLimit = (int)OPEN_MUT;
        {   // parse the first turn into a Game via a throwaway copy (init + parse only)
            bot9::B9 tmp = s0.c; tmp.SEARCH = 0;
            istringstream in(initText + turnText); tmp.turnStep(in);
            s0.g = tmp.base;
        }
        // snapshot 1 must be the bot before init: rollout() feeds g.input, so init the copy now
        { istringstream in(initText); s0.c.init(in); }
        auto more = [&]() { return ITERS > 0 ? rollouts < (long)OPEN_N : b9.nowMs() - t0 < budget; };
        double best = -1e18; vector<Snap> bestSnaps;
        unsigned seed = (unsigned)SEED * 1000003u;
        while (more()) {
            vector<string> lines; vector<Game> states; vector<Snap> snaps;
            bool fresh = rollouts < (long)OPEN_SEEDS || bestSnaps.empty();
            int from = fresh ? 1 : 1 + (int)(++seed * 2654435761u % bestSnaps.size());
            double v;
            if (fresh) v = rollout(s0, 1, ++seed, lines, states, &snaps);
            else v = rollout(bestSnaps[from - 1], from, ++seed, lines, states, &snaps);
            if (v > best) {
                best = v;
                if (fresh) { planLines = lines; planState = states; bestSnaps = snaps; }
                else {
                    planLines.resize(from - 1); planState.resize(from - 1); bestSnaps.resize(from - 1);
                    planLines.insert(planLines.end(), lines.begin(), lines.end());
                    planState.insert(planState.end(), states.begin(), states.end());
                    bestSnaps.insert(bestSnaps.end(), snaps.begin(), snaps.end());
                }
            }
        }
        following = !planLines.empty();
        if (getenv("OPEN_DEBUG")) fprintf(stderr, "OPENDBG rollouts %ld ms %.1f best %.2f\n", rollouts, b9.nowMs() - t0, best);
    }
    bool matches(const Game &a, const Game &p) {  // our units and our side of the triangles as planned
        for (int i = 0; i < a.n; i++) if (a.units[0][i] != p.units[0][i]) return false;
        if (a.tri.size() != p.tri.size()) return false;
        for (size_t i = 0; i < a.tri.size(); i++)
            if ((a.tri[i].owner == 0) != (p.tri[i].owner == 0) || a.tri[i].can[0] != p.tri[i].can[0]) return false;
        return true;
    }
    bool enemyNear(const Game &g) {
        int d[NODE_COUNT]; int q[NODE_COUNT], qh = 0, qt = 0;
        for (int i = 0; i < g.n; i++) { d[i] = 1000; if (g.units[0][i] > 0) { d[i] = 0; q[qt++] = i; } }
        while (qh < qt) { int c = q[qh++]; for (int w : g.nb[c]) if (d[w] == 1000) { d[w] = d[c] + 1; q[qt++] = w; } }
        for (int i = 0; i < g.n; i++) if (g.units[1][i] > 0 && d[i] <= OPEN_GUARD) return true;
        return false;
    }
    int waits = 0;
    string turn(istream &in) override {  // stall guard around turnInner: a one-turn local optimum can freeze the bot
        double m = b9.MARGIN;
        if (STALL > 0 && waits >= STALL) b9.MARGIN = 1e9;  // keep the growth plan this turn
        string out = turnInner(in);
        b9.MARGIN = m;
        waits = out == "WAIT" ? waits + 1 : 0;
        return out;
    }
    string turnInner(istream &in) {
        b9.speedup = SPEEDUP;
        b9.CPUCLOCK = SPEEDUP > 1;
        b9.evalLimit = ITERS > 0 ? (long)(ITERS * B9_EPI) : 0;
        if (!OPEN) return b9.turnStep(in);  // "" at the end of the input
        string initText, text, line;
        if (myTurn == 0) {
            if (!getline(in, line)) return "";
            tStart = b9.nowMs();
            int n = stoi(line); initText = line + "\n";
            for (int i = 0; i < n; i++) { getline(in, line); initText += line + "\n"; }
            b9.n = 0;  // b9.readTurn needs n only
            b9.n = n;
            bool ok = b9.readTurn(in, text, n);
            b9.n = 0;
            if (!ok) return "";
            planOpening(initText, text);
        } else if (!b9.readTurn(in, text, b9.n)) return "";
        int t = ++myTurn;
        if (following && t <= (int)planLines.size()) {
            Game a = planState[t - 1];
            istringstream ts(text); readTurn(ts, a, false);
            bool m = t == 1 || matches(a, planState[t - 1]), near = t > 1 && enemyNear(a);
            if (getenv("OPEN_DEBUG") && (!m || near)) fprintf(stderr, "OPENSTOP turn %d match %d near %d\n", t, (int)m, (int)near);
            if (m && !near) {
                b9.evalLimit = 1;  // keep b9's state in step, its search result is not used
                istringstream in2(initText + text); b9.turnStep(in2);
                return planLines[t - 1];
            }
        }
        following = false;
        if (t == 1) b9.FIRST_MS = max(30.0, B9_FIRST_MS - (b9.nowMs() - tStart) * max(1.0, SPEEDUP));  // no plan: only the time left
        istringstream in2(initText + text);
        return b9.turnStep(in2);
    }
};
}  // namespace v6

#define X(name, def) #name "=" #def " "
BOT_MAIN("v6", v6::Bot, V6_PARAMS)
#undef X
