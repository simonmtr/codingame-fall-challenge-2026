// v5r (V5): our ladder bot logic, bot9 = growth loop (bots/growth.h) + one-turn engine search (bots/bot9.h, generated
// by tools/gen/bot9_header.py + bot9_post.py), with the fast search (allocation-free, bit-mask simulator).
// This file only maps parameters onto bot9 and passes the referee input through. Next step (C2): see V5_PLAN.md.
#include "api.h"
#include "bot9.h"

// B9_* = -1 keeps bot9's default (in brackets)
#define V5R_PARAMS                                                                                   \
    X(SEED, 1)                                                                                       \
    X(ITERS, 0)           /* > 0: search budget B9_EPI * ITERS evaluations (arena, batch); 0: time */ \
    X(SPEEDUP, 1)         /* time budget divisor (local machines are ~7x faster than CodinGame) */   \
    X(B9_EPI, 9)          /* evaluations per ITERS */                                                \
    X(B9_BUDGET_MS, 28)   /* search time per turn online (limit 50 ms; 35 timed out once) */        \
    X(B9_W_UNIT, -1)      /* unit (12) */                                                            \
    X(B9_W_TRI, -1)       /* owned triangle (10) */                                                  \
    X(B9_W_HOUSE, -1)     /* held house (2) */                                                       \
    X(B9_W_CORNER, -1)    /* capturable corner (1.5) */                                              \
    X(B9_W_THREAT, -1)    /* unit the opponent can surround next turn (8) */                         \
    X(B9_MARGIN, -1)      /* eval gain needed to leave the growth plan (2) */                        \
    X(B9_EXPAND, -1)      /* early expansion weights on/off (0) */                                   \
    X(B9_ENDGAME_TURNS, -1) /* units lose value over the last N turns (30) */                        \
    X(B9_W_BLOCKED, -1)   /* used triangle still blocked by own units one turn later (0; best 8) */  \
    X(B9_W_STACK, -1)     /* unit beyond the first on a house (0) */                                 \
    X(B9_OPP_MIX, -1)     /* opponent models: bit 1 growth loop, 2 idle (1) */                       \
    X(B9_OPP_WORST, -1)   /* weight of the worst opponent model vs the average (0) */

namespace v5r {
struct Bot : BotBase {
#define X(name, def) double name = def;
    V5R_PARAMS
#undef X
    bot9::B9 b9;
    explicit Bot(const ParamGet &get) {
#define X(name, def) if (const char *v = get(#name)) name = atof(v);
        V5R_PARAMS
#undef X
        b9.rng.seed((unsigned)SEED + 6);  // bot9's own default seed is 7
        auto set = [](double p, auto &field) { if (p >= 0) field = p; };
        set(B9_BUDGET_MS, b9.BUDGET_MS);
        set(B9_W_UNIT, b9.W_UNIT); set(B9_W_TRI, b9.W_TRI); set(B9_W_HOUSE, b9.W_HOUSE); set(B9_W_CORNER, b9.W_CORNER);
        set(B9_W_THREAT, b9.W_THREAT); set(B9_MARGIN, b9.MARGIN); set(B9_EXPAND, b9.EXPAND);
        set(B9_ENDGAME_TURNS, b9.ENDGAME_TURNS); set(B9_W_BLOCKED, b9.W_BLOCKED); set(B9_W_STACK, b9.W_STACK);
        set(B9_OPP_MIX, b9.OPP_MIX); set(B9_OPP_WORST, b9.OPP_WORST);
    }
    string turn(istream &in) override {
        b9.speedup = SPEEDUP;
        b9.evalLimit = ITERS > 0 ? (long)(ITERS * B9_EPI) : 0;
        string line = b9.turnStep(in);
        return line;  // "" at the end of the input
    }
};
}  // namespace v5r

#define X(name, def) #name "=" #def " "
BOT_MAIN("v5r", v5r::Bot, V5R_PARAMS)
#undef X
