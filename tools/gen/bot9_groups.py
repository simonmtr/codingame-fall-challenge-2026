# GROUPS: multi-unit moves the one-variable climb of the bot9 search cannot find (used by bot9_post.py).
# bit 1 capture: send units onto every missing corner of a capturable triangle at once (idle units first);
# bit 2 vacate: all our units leave a used, still blocked triangle together (to a house we hold, away from enemy units).

GEN_GROUPS = r'''            auto genGroups = [&]() {
                vector<vector<pair<int, int>>> macros;
                int after[NODE_COUNT] = {};
                for (auto &v : vars) if (v.kind == 0) after[v.opts[v.cur]]++;
                const int *u1 = base.units[1];
                for (auto &t : base.tri) {
                    int c3[3] = {t.a, t.b, t.c};
                    auto onTri = [&](int x) { return x == t.a || x == t.b || x == t.c; };
                    if ((GROUPS & 1) && t.owner != 0 && t.can[0]) {
                        int need[3], tot = 0;
                        for (int k = 0; k < 3; k++) { need[k] = max(0, u1[c3[k]] + 1 - after[c3[k]]); tot += need[k]; }
                        if (tot > 0 && tot <= GROUP_MAX) {
                            vector<pair<int, int>> m; vector<char> used(vars.size(), 0);
                            for (int k = 0; k < 3; k++) for (int pass = 0; pass < 2 && need[k] > 0; pass++)
                                for (size_t i = 0; i < vars.size() && need[k] > 0; i++) {
                                    auto &v = vars[i];
                                    if (v.kind != 0 || used[i]) continue;
                                    int d = v.opts[v.cur];
                                    if (onTri(d)) continue;
                                    if (pass == 0 && d != v.house) continue;
                                    for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == c3[k]) { m.push_back({(int)i, o}); used[i] = 1; need[k]--; break; }
                                }
                            if (need[0] + need[1] + need[2] == 0 && !m.empty()) macros.push_back(m);
                        }
                    }
                    if ((GROUPS & 2) && t.owner == -1 && !t.can[0] && (after[t.a] || after[t.b] || after[t.c])) {
                        vector<pair<int, int>> m; bool ok = true;
                        for (size_t i = 0; i < vars.size() && ok; i++) {
                            auto &v = vars[i];
                            if (v.kind != 0 || !onTri(v.opts[v.cur])) continue;
                            int bo = -1, bs = INT_MIN;
                            for (int o = 0; o < (int)v.opts.size(); o++) {
                                int x = v.opts[o];
                                if (onTri(x)) continue;
                                int sc = (after[x] > 0) * 2 - 3 * (u1[x] > 0);
                                if (sc > bs) { bs = sc; bo = o; }
                            }
                            if (bo < 0) ok = false; else m.push_back({(int)i, bo});
                        }
                        if (ok && m.size() > 1) macros.push_back(m);
                    }
                }
                return macros;
            };
'''

GROUPS_REP = [
    ('    double W_CONTEST = 0;\n', '    double W_CONTEST = 0;\n    int GROUPS = 0, GROUP_MAX = 4;\n'),
    (
        '            auto genMacros = [&]() {\n                vector<vector<pair<int, int>>> all;\n',
        GEN_GROUPS + '            auto genMacros = [&]() {\n                vector<vector<pair<int, int>>> all;\n'
        '                if (GROUPS) all = genGroups();\n',
    ),
    (
        '                if (KILLS) all = genKills();\n',
        '                if (KILLS) { auto k = genKills(); all.insert(all.end(), k.begin(), k.end()); }\n',
    ),
    ('            if (KILLS || DEFENCE) {\n', '            if (KILLS || DEFENCE || GROUPS) {\n'),
    (
        '                    if ((KILLS || DEFENCE) && rng() % 2) macros = genMacros();',
        '                    if ((KILLS || DEFENCE || GROUPS) && rng() % 2) macros = genMacros();',
    ),
]

# PATH_FIX (from the addpath agent): the slow evaluate skipped the W_BLOCKED penalty whenever a path command changed the
# triangle list, a hidden bonus for every path; match the blocked triangles by corners instead. 0 = off (v6).
GROUPS_REP += [
    ('    int GROUPS = 0, GROUP_MAX = 4;\n', '    int GROUPS = 0, GROUP_MAX = 4, PATH_FIX = 0;\n'),
    (
        '            for (size_t i = 0; i < g.tri.size(); i++) if (wasBlocked[i] && g.tri[i].owner == -1 && !g.tri[i].can[0]) v -= wBlocked;\n'
        '        for (auto &t : g.tri) {\n',
        '            for (size_t i = 0; i < g.tri.size(); i++) if (wasBlocked[i] && g.tri[i].owner == -1 && !g.tri[i].can[0]) v -= wBlocked;\n'
        '        if (PATH_FIX && wBlocked > 0 && g.tri.size() != wasBlocked.size())\n'
        '            for (size_t i = 0; i < base.tri.size(); i++) if (wasBlocked[i]) {\n'
        '                auto &o = base.tri[i];\n'
        '                for (auto &t : g.tri) if (o.a == t.a && o.b == t.b && o.c == t.c) { if (t.owner == -1 && !t.can[0]) v -= wBlocked; break; }\n'
        '            }\n'
        '        for (auto &t : g.tri) {\n',
    ),
]

# FIRST_MS: first-turn search time online (limit 1000 ms); bot9's own default stays 500 (v5r unchanged), v6 sets it.
GROUPS_REP += [
    (
        '    int GROUPS = 0, GROUP_MAX = 4, PATH_FIX = 0;\n',
        '    int GROUPS = 0, GROUP_MAX = 4, PATH_FIX = 0;\n    double FIRST_MS = 500;\n',
    ),
    (
        '            double budget = (turn == 1 ? 500 : BUDGET_MS)',
        '            double budget = (turn == 1 ? FIRST_MS : BUDGET_MS)',
    ),
]
