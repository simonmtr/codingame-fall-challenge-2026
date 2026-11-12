# Post-processing of the generated bots/bot9.h (run by bot9_header.py with the header text in `hdr`):
# B: cycle-aware eval terms, C: mixed opponent models, speed (allocation-free search, bit-mask simulator).


def post(hdr):
    def hrep(a, b):
        nonlocal hdr
        assert hdr.count(a) == 1, a[:80]
        hdr = hdr.replace(a, b)

    hrep(
        "    long lastEvals = 0;  // evaluations of the last turn's search\n",
        "    long lastEvals = 0;  // evaluations of the last turn's search\n"
        '    // B: W_BLOCKED per triangle we used before this turn whose corners are still occupied (it cannot reset);\n'
        '    // W_STACK per unit beyond the first on a house\n'
        '    double W_BLOCKED = envd("W_BLOCKED", 0), W_STACK = envd("W_STACK", 0), wBlocked = 0;\n'
        '    vector<char> wasBlocked;\n'
        '    // C: opponent models the search scores each plan against (bit 1 growth loop, 2 idle),\n'
        '    // combined as (1 - OPP_WORST) * average + OPP_WORST * worst\n'
        '    int OPP_MIX = envd("OPP_MIX", 1);\n'
        '    double OPP_WORST = envd("OPP_WORST", 0);\n',
    )
    hrep(
        '            wThreat = W_THREAT * unitScale;\n',
        '            wThreat = W_THREAT * unitScale;\n'
        '            wBlocked = W_BLOCKED * unitScale;\n'
        '            wasBlocked.assign(base.tri.size(), 0);\n'
        '            for (size_t i = 0; i < base.tri.size(); i++) wasBlocked[i] = base.tri[i].owner == -1 && !base.tri[i].can[0];\n',
    )
    # slow evaluate
    hrep(
        '            if (own[i] == 0) houses++; else if (own[i] == 1) houses--;\n',
        '            if (own[i] == 0) houses++; else if (own[i] == 1) houses--;\n'
        '            if (g.units[0][i] > 1) v -= W_STACK * (g.units[0][i] - 1);\n',
    )
    hrep(
        '        for (auto &t : g.tri) {\n            int c[3] = {t.a, t.b, t.c};\n',
        '        if (wBlocked > 0 && g.tri.size() == wasBlocked.size())\n'
        '            for (size_t i = 0; i < g.tri.size(); i++) if (wasBlocked[i] && g.tri[i].owner == -1 && !g.tri[i].can[0]) v -= wBlocked;\n'
        '        for (auto &t : g.tri) {\n            int c[3] = {t.a, t.b, t.c};\n',
    )
    # fast evaluate
    hrep(
        '            houses += own[h] == 0 ? 1 : own[h] == 1 ? -1 : 0;\n',
        '            houses += own[h] == 0 ? 1 : own[h] == 1 ? -1 : 0;\n'
        '            if (s.units[0][h] > 1) v -= W_STACK * (s.units[0][h] - 1);\n',
    )
    hrep(
        '        for (int t = 0; t < FS.T; t++) {\n            const int *c = FS.tc[t];\n',
        '        if (wBlocked > 0 && FS.T == (int)wasBlocked.size())\n'
        '            for (int t = 0; t < FS.T; t++) if (wasBlocked[t] && s.owner[t] == -1 && !s.can[0][t]) v -= wBlocked;\n'
        '        for (int t = 0; t < FS.T; t++) {\n            const int *c = FS.tc[t];\n',
    )
    # C: opponent models
    hrep(
        '            vector<FTask> oppFast = fastOk ? toFast(oppTasks) : vector<FTask>();\n',
        '            vector<vector<Game::Task>> oppM;\n'
        '            if (OPP_MIX & 1) oppM.push_back(oppTasks);\n'
        '            if (OPP_MIX & 2) oppM.push_back({});\n'
        '            if (oppM.empty()) oppM.push_back(oppTasks);\n'
        '            vector<vector<FTask>> oppFM;\n'
        '            for (auto &m : oppM) oppFM.push_back(fastOk ? toFast(m) : vector<FTask>());\n'
        '            int curM = 0;\n',
    )
    hrep(
        '                tasks.insert(tasks.end(), oppTasks.begin(), oppTasks.end());\n',
        '                tasks.insert(tasks.end(), oppM[curM].begin(), oppM[curM].end());\n',
    )
    hrep(
        '                all.insert(all.end(), oppFast.begin(), oppFast.end());\n',
        '                all.insert(all.end(), oppFM[curM].begin(), oppFM[curM].end());\n',
    )
    hrep(
        '            auto score = [&]() {\n                evals++;\n',
        '            auto score1 = [&]() {\n                evals++;\n',
    )
    hrep(
        '                return v;\n            };\n            double best = score();\n',
        '                return v;\n            };\n'
        '            auto score = [&]() {\n'
        '                if (oppM.size() == 1) { curM = 0; return score1(); }\n'
        '                double sum = 0, worst = 1e18;\n'
        '                for (curM = 0; curM < (int)oppM.size(); curM++) { double v = score1(); sum += v; worst = min(worst, v); }\n'
        '                return (1 - OPP_WORST) * sum / oppM.size() + OPP_WORST * worst;\n'
        '            };\n'
        '            double best = score();\n',
    )

    # speed: allocation-free search (identical decisions: verified by byte-identical batch traces)
    hrep(
        '    void fRun(FastState &s, vector<FTask> tasks) {\n'
        '        s.killed = false;  // reset every turn, as in the referee\n'
        '        vector<FTask> keep, group, rest, toApply, leftover;\n',
        '    vector<FTask> rKeep, rGroup, rRest, rApply, rLeft, rTasks, allBuf;\n'
        '    void fRun(FastState &s, const vector<FTask> &tasks0) {\n'
        '        s.killed = false;  // reset every turn, as in the referee\n'
        '        vector<FTask> &keep = rKeep, &group = rGroup, &rest = rRest, &toApply = rApply, &leftover = rLeft, &tasks = rTasks;\n'
        '        tasks.assign(tasks0.begin(), tasks0.end());\n',
    )
    hrep(
        '            tasks = rest;\n            tasks.insert(tasks.end(), leftover.begin(), leftover.end());\n        }\n    }\n',
        '            tasks.swap(rest);\n            tasks.insert(tasks.end(), leftover.begin(), leftover.end());\n        }\n    }\n'
        '    // build(vars) as fast tasks, straight into out (same order as build + toFast); false: has path commands\n'
        '    bool buildFast(const vector<Var> &vars, vector<FTask> &out) {\n'
        '        out.clear();\n'
        '        for (auto &v : vars) {\n'
        '            if (v.kind == 0) continue;\n'
        '            int o = v.opts[v.cur];\n'
        '            if (o == -1) continue;\n'
        '            if (o >= 20000) return false;\n'
        '            auto &t = base.tri[v.tri];\n'
        '            if (o < 1000) {\n'
        '                int others[2], m = 0;\n'
        '                for (int c : {t.a, t.b, t.c}) if (c != o) others[m++] = c;\n'
        '                out.push_back(FTask{2, 0, o, others[0], others[1], 0, v.tri});\n'
        '            } else out.push_back(FTask{0, 0, t.a, t.b, t.c, o - 1000, v.tri});\n'
        '        }\n'
        '        int cnt[NODE_COUNT], seen[NODE_COUNT], ns = 0;\n'
        '        size_t i = 0;\n'
        '        while (i < vars.size()) {\n'
        '            if (vars[i].kind != 0) { i++; continue; }\n'
        '            int h = vars[i].house; ns = 0;\n'
        '            for (; i < vars.size() && vars[i].kind == 0 && vars[i].house == h; i++) {\n'
        '                int o = vars[i].opts[vars[i].cur];\n'
        '                if (o == h) continue;\n'
        '                int k = 0; while (k < ns && seen[k] != o) k++;\n'
        '                if (k == ns) { seen[ns] = o; cnt[ns++] = 0; }\n'
        '                cnt[k]++;\n'
        '            }\n'
        '            for (int a = 1; a < ns; a++) for (int b = a; b > 0 && seen[b - 1] > seen[b]; b--) { swap(seen[b - 1], seen[b]); swap(cnt[b - 1], cnt[b]); }\n'
        '            for (int k = 0; k < ns; k++) out.push_back(FTask{1, 0, h, seen[k], 0, cnt[k], -1});\n'
        '        }\n'
        '        return true;\n'
        '    }\n',
    )
    hrep(
        '                vector<Game::Task> mineTasks = build(vars);\n'
        '                bool paths = false;\n'
        '                for (auto &t : mineTasks) paths |= t.type >= 3;\n'
        '                if (!fastOk || paths) return slowScore(mineTasks);\n'
        '                FastState st = FB;\n'
        '                vector<FTask> all = toFast(mineTasks);\n'
        '                all.insert(all.end(), oppFM[curM].begin(), oppFM[curM].end());\n'
        '                fRun(st, all);\n',
        '                if (!fastOk || !buildFast(vars, allBuf)) return slowScore(build(vars));\n'
        '                FastState st = FB;\n'
        '                allBuf.insert(allBuf.end(), oppFM[curM].begin(), oppFM[curM].end());\n'
        '                fRun(st, allBuf);\n',
    )
    hrep(
        '                    double ref = slowScore(mineTasks);\n',
        '                    double ref = slowScore(build(vars));\n',
    )

    # C1 (v5): bit-mask fFinalize / fEvaluate (same arithmetic order: identical decisions)
    hrep(
        '        uint64_t tnb[MAXT];                        // houses adjacent to a corner (attack targets)\n',
        '        uint64_t tnb[MAXT];                        // houses adjacent to a corner (attack targets)\n'
        '        uint64_t tm[MAXT];                         // corner mask of each triangle\n'
        '        uint64_t all;                              // all houses\n',
    )
    hrep(
        '            FS.tnb[t] = FS.nbm[tr.a] | FS.nbm[tr.b] | FS.nbm[tr.c];\n',
        '            FS.tnb[t] = FS.nbm[tr.a] | FS.nbm[tr.b] | FS.nbm[tr.c];\n'
        '            FS.tm[t] = (1ULL << tr.a) | (1ULL << tr.b) | (1ULL << tr.c);\n',
    )
    hrep(
        '        FS.n = g.n; FS.T = g.tri.size();\n',
        '        FS.n = g.n; FS.T = g.tri.size();\n        FS.all = g.n >= 64 ? ~0ULL : (1ULL << g.n) - 1;\n',
    )
    i0 = hdr.index('    bool fFinalize(FastState &s) {')
    i1 = hdr.index('    double fEvaluate(const FastState &s) {')
    i2 = hdr.index('    vector<FTask> toFast(const vector<Game::Task> &tasks) {')
    new = """    // occupancy and advantage masks of both players in one pass
    inline void fMasks(const FastState &s, uint64_t &o0, uint64_t &o1, uint64_t &a0, uint64_t &a1) {
        o0 = o1 = a0 = a1 = 0;
        for (int v = 0; v < FS.n; v++) {
            int x = s.units[0][v], y = s.units[1][v]; uint64_t b = 1ULL << v;
            if (x) o0 |= b;
            if (y) o1 |= b;
            if (x > y) a0 |= b; else if (y > x) a1 |= b;
        }
    }
    // node owners as masks: all neighbours advantaged (S), else the local majority
    inline void fOwnMasks(uint64_t a0, uint64_t a1, uint64_t &w0, uint64_t &w1) {
        uint64_t s0 = 0, s1 = 0;
        for (int v = 0; v < FS.n; v++) {
            uint64_t nb = FS.nbm[v];
            if (!nb) continue;
            if (!(nb & ~a0)) s0 |= 1ULL << v; else if (!(nb & ~a1)) s1 |= 1ULL << v;
        }
        w0 = s0 | (a0 & ~s1);
        w1 = ~s0 & (s1 | a1) & FS.all;
    }
    bool fFinalize(FastState &s) {
        memcpy(s.rem, s.units, sizeof s.units);
        uint64_t o[2], a[2];
        fMasks(s, o[0], o[1], a[0], a[1]);
        for (int t = 0; t < FS.T; t++) {
            int ow = s.owner[t];
            if (ow != -1) { s.can[0][t] = ow != 0; s.can[1][t] = ow != 1; }
            else { s.can[0][t] = s.can[0][t] || !(FS.tm[t] & o[0]); s.can[1][t] = s.can[1][t] || !(FS.tm[t] & o[1]); }
        }
        if (!s.killed) {  // surround kills, once per turn
            s.killed = true;
            bool any = false;
            for (int i = 0; i < 2; i++)
                for (uint64_t m = o[i]; m; m &= m - 1) {
                    int v = __builtin_ctzll(m);
                    if (FS.nbm[v] && !(FS.nbm[v] & ~a[1 - i])) { s.units[i][v] = 0; any = true; }
                }
            if (any) return true;
        }
        uint64_t w0, w1;
        fOwnMasks(a[0], a[1], w0, w1);
        bool any = false;
        for (int t = 0; t < FS.T; t++) {
            uint64_t tm = FS.tm[t];
            int old = s.owner[t];
            if (s.can[0][t] && (tm & w0) == tm) s.owner[t] = 0;
            if (s.can[1][t] && (tm & w1) == tm) s.owner[t] = 1;
            if (s.owner[t] != old) any = true;
        }
        if (any) return true;
        for (int t = 0; t < FS.T; t++) { if (s.owner[t] != -1) s.score[s.owner[t]]++; s.init[t] = s.owner[t]; }
        return false;
    }
    double fEvaluate(const FastState &s) {
        int tris[2] = {0, 0}, units[2] = {0, 0};
        for (int t = 0; t < FS.T; t++) if (s.owner[t] != -1) tris[s.owner[t]]++;
        for (int v = 0; v < FS.n; v++) { units[0] += s.units[0][v]; units[1] += s.units[1][v]; }
        double v = W_SCORE * (s.score[0] - s.score[1]) + W_TRI * (tris[0] - tris[1]) + wUnit * (units[0] - units[1]);
        uint64_t o0, o1, a0, a1, w0, w1;
        fMasks(s, o0, o1, a0, a1);
        fOwnMasks(a0, a1, w0, w1);
        int houses = __builtin_popcountll(w0) - __builtin_popcountll(w1);
        if (W_STACK != 0) for (int h = 0; h < FS.n; h++) if (s.units[0][h] > 1) v -= W_STACK * (s.units[0][h] - 1);
        uint64_t present1 = o1, empty = FS.all & ~(o0 | o1);
        v += wHouse * houses;
        if (wBlocked > 0 && FS.T == (int)wasBlocked.size())
            for (int t = 0; t < FS.T; t++) if (wasBlocked[t] && s.owner[t] == -1 && !s.can[0][t]) v -= wBlocked;
        for (int t = 0; t < FS.T; t++) {
            uint64_t tm = FS.tm[t];
            if (s.owner[t] != 0 && s.can[0][t]) { int k = __builtin_popcountll(tm & w0); v += wCorner * k * k; }
            if (s.owner[t] != 1 && s.can[1][t]) { int k = __builtin_popcountll(tm & w1); v -= W_OPP * W_CORNER * k * k; }
        }
        if (DEFENCE) return v - wThreat * threatenedUnits(s.units[0], s.units[1], FS.nbm, FS.n);
        // exposed: every neighbour is opponent-held, or empty and next to an opponent unit
        uint64_t reach = 0;
        for (uint64_t m = empty; m; m &= m - 1) { int w = __builtin_ctzll(m); if (FS.nbm[w] & present1) reach |= 1ULL << w; }
        for (uint64_t m = o0; m; m &= m - 1) { int h = __builtin_ctzll(m); if (FS.nbm[h] && (FS.nbm[h] & ~(a1 | reach)) == 0) v -= W_RISK * s.units[0][h]; }
        return v;
    }
"""
    hdr = hdr[:i0] + new + hdr[i2:]
    # CPU clock: in the arena (CPUCLOCK=1) the budget counts this thread's CPU time, so many parallel games stay fair
    rep = [
        ('            auto t0 = chrono::steady_clock::now();', '            double t0 = nowMs();'),
        ('chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count()', '(nowMs() - t0)'),
        (
            '    double BUDGET_MS = envd("BUDGET_MS", 35);',
            '    double BUDGET_MS = envd("BUDGET_MS", 35);\n    int CPUCLOCK = 0;\n'
            '    double nowMs() const { if (CPUCLOCK) { timespec ts; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts); return ts.tv_sec * 1e3 + ts.tv_nsec * 1e-6; }\n'
            '        return chrono::duration<double, milli>(chrono::steady_clock::now().time_since_epoch()).count(); }',
        ),
    ]
    # W_CONTEST per house we hold with units that the opponent can outnumber next turn (its units there and next to it)
    rep += [
        ('    int CPUCLOCK = 0;\n', '    int CPUCLOCK = 0;\n    double W_CONTEST = 0;\n'),
        (
            '            if (g.units[0][i] > 1) v -= W_STACK * (g.units[0][i] - 1);\n',
            '            if (g.units[0][i] > 1) v -= W_STACK * (g.units[0][i] - 1);\n'
            '            if (W_CONTEST != 0 && g.units[0][i] > 0) { int e = g.units[1][i]; for (int w : g.nb[i]) e += g.units[1][w]; if (e > g.units[0][i]) v -= W_CONTEST; }\n',
        ),
        (
            '        if (W_STACK != 0) for (int h = 0; h < FS.n; h++) if (s.units[0][h] > 1) v -= W_STACK * (s.units[0][h] - 1);\n',
            '        if (W_STACK != 0) for (int h = 0; h < FS.n; h++) if (s.units[0][h] > 1) v -= W_STACK * (s.units[0][h] - 1);\n'
            '        if (W_CONTEST != 0) for (int h = 0; h < FS.n; h++) if (s.units[0][h]) { int e = s.units[1][h]; for (uint64_t m = FS.nbm[h]; m; m &= m - 1) e += s.units[1][__builtin_ctzll(m)]; if (e > s.units[0][h]) v -= W_CONTEST; }\n',
        ),
    ]
    from bot9_groups import GROUPS_REP

    rep += GROUPS_REP
    for a, b in rep:
        assert a in hdr, a
        hdr = hdr.replace(a, b)
    return hdr
