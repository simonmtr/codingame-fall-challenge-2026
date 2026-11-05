// top: sparring bot that plays like the top ladder players (bots/topstyle.h): single units on the move, spawn from
// every triangle, clear and recapture it in a short cycle. Yardstick for the arena: local Elo against it should
// predict results against the ladder top better than self-play.
#include "api.h"
#include "growth.h"
#include "topstyle.h"

#define TOP_PARAMS                                                                     \
    X(ITERS, 0)       /* > 0: evaluations = ITERS * EPI (arena/batch); 0: wall time */ \
    X(EPI, 20)        /* engine evaluations per ITERS */                               \
    X(BUDGET_MS, 40)  /* online time budget per turn */                                \
    X(SPEEDUP, 1)     /* online: divide the time budget */                             \
    X(SEED, 1)                                                                         \
    X(W_TRI, 10) X(W_UNIT, 14) X(W_HOUSE, 1.5) X(W_CORNER, 1.5) X(W_BLOCKED, 4)         \
    X(W_STACK, 0) X(W_RISK, 6) X(SPAWN_END, 8)                                     \
    X(S_GSTART, 1)    /* start the descent from the growth loop plan (else: stay) */   \
    X(S_GOPP, 1)      /* predict the opponent with the growth loop (else: idle) */

namespace top {
struct Bot : BotBase {
#define X(name, def) double name = def;
    TOP_PARAMS
#undef X
    Game g;
    int turnNo = 0;
    mt19937 rng;
    topstyle::Planner pl;
    growth::Planner gp[2];
    Bot(const ParamGet &get) {
#define X(name, def) if (const char *v = get(#name)) name = atof(v);
        TOP_PARAMS
#undef X
        rng.seed((unsigned)SEED);
        auto &c = pl.cfg;
        c.wTri = W_TRI; c.wUnit = W_UNIT; c.wHouse = W_HOUSE; c.wCorner = W_CORNER; c.wBlocked = W_BLOCKED;
        c.wStack = W_STACK; c.wRisk = W_RISK; c.spawnEnd = (int)SPAWN_END;
    }
    string turn(istream &in) override {
        if (!readTurn(in, g, turnNo == 0)) return "";
        int turn = ++turnNo;
        vector<Game::Task> st, op;
        if (S_GSTART || S_GOPP) {  // both planners every turn, so their state stays in step
            Game h = g; st = growth::growthTasks(h, 0, gp[0], turn, turn == 1);
            Game k = g; op = growth::growthTasks(k, 1, gp[1], turn, turn == 1);
        }
        const vector<Game::Task> *sp = S_GSTART ? &st : nullptr, *opp = S_GOPP ? &op : nullptr;
        long evals;
        if (ITERS > 0) evals = (long)(ITERS * EPI);
        else {  // calibrate: evaluations per ms measured on the first turns
            auto t0 = chrono::steady_clock::now();
            auto ts = pl.plan(g, 0, turn, 200, rng, sp, opp);
            double ms = max(1e-3, chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count());
            double budget = (turn == 1 ? 400 : BUDGET_MS) / SPEEDUP;
            evals = max(200L, (long)(200 * budget / ms));
        }
        return topstyle::commands(pl.plan(g, 0, turn, evals, rng, sp, opp));
    }
};
}  // namespace top

#define X(name, def) #name "=" #def " "
BOT_MAIN("top", top::Bot, TOP_PARAMS)
#undef X
