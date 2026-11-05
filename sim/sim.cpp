#include "engine.h"
struct Bot {
    pid_t pid = -1; int in = -1, out = -1; double maxMs = 0; int slow = 0;
    bool start(const string &cmd) {
        int to[2], from[2];
        if (pipe(to) || pipe(from)) return false;
        pid = fork();
        if (pid == 0) {
            dup2(to[0], 0); dup2(from[1], 1);
            close(to[0]); close(to[1]); close(from[0]); close(from[1]);
            if (!getenv("BOTERR")) { int dn = open("/dev/null", 1); dup2(dn, 2); }  // BOTERR=1: keep bot stderr
            execl("/bin/sh", "sh", "-c", cmd.c_str(), (char *)nullptr); _exit(1);
        }
        close(to[0]); close(from[1]); in = to[1]; out = from[0];
        return true;
    }
    void send(const string &s) { size_t off = 0; while (off < s.size()) { ssize_t w = write(in, s.data() + off, s.size() - off); if (w <= 0) break; off += w; } }
    bool readLine(string &line, int timeoutMs) {
        line.clear();
        auto st = chrono::steady_clock::now();
        while (true) {
            auto el = chrono::duration_cast<chrono::milliseconds>(chrono::steady_clock::now() - st).count();
            if (el > timeoutMs) return false;
            pollfd pf{out, POLLIN, 0};
            if (poll(&pf, 1, timeoutMs - el) <= 0) return false;
            char c; ssize_t r = read(out, &c, 1);
            if (r <= 0) return false;
            if (c == '\n') return true;
            line += c;
        }
    }
    void stop() { if (pid > 0) { close(in); close(out); kill(pid, SIGKILL); waitpid(pid, nullptr, 0); pid = -1; } }
};

struct Result { int s[2]; string why[2]; };

// "jitter:<cmd>": run <cmd> with its search and attack weights scaled by random factors in [0.5, 2] (log-uniform, from
// the seed), so the opponent plays a slightly different style on every map. Defaults as in bot4/bot5.
static string jitterCmd(const string &cmd, unsigned long long seed) {
    if (cmd.rfind("jitter:", 0) != 0) return cmd;
    static const pair<const char *, double> weights[] = {{"W_TRI", 10}, {"W_UNIT", 12}, {"W_HOUSE", 2}, {"W_CORNER", 1.5},
                                                          {"W_OPP", 1}, {"W_RISK", 8}, {"W_THREAT", 8}, {"MARGIN", 2}, {"ATK_OPP", 5}};
    mt19937_64 r(seed * 1000003ULL + 12345);
    uniform_real_distribution<double> u(log(0.5), log(2.0));
    string out = "env";
    for (auto &w : weights) { char b[64]; snprintf(b, sizeof b, " %s=%.3g", w.first, w.second * exp(u(r))); out += b; }
    return out + " " + cmd.substr(7);
}

Result play(Game g, const string &cmd0, const string &cmd1, bool verbose) {
    Bot bots[2]; bots[0].start(cmd0); bots[1].start(cmd1);
    bool dead[2] = {false, false}; string why[2];
    int turn = 0;
    for (turn = 1; turn <= 200 && !dead[0] && !dead[1]; turn++) {
        while (g.finalizeTurn()) {}
        for (int p = 0; p < 2; p++) {
            int o = 1 - p;
            if (g.totalUnits(p) == 0 && g.ownedTris(p) == 0) { dead[p] = true; why[p] = "no units or triangles"; continue; }
            if (g.totalUnits(p) == 1 && g.ownedTris(p) == 0 && g.score[p] < g.score[o]) { dead[p] = true; why[p] = "can't score any more points"; continue; }
            if (g.ownedTris(o) >= g.tri.size() * 0.8) { dead[p] = true; why[p] = "dominated"; continue; }
        }
        if (dead[0] || dead[1]) break;
        for (int p = 0; p < 2; p++) bots[p].send(g.input(p, turn == 1, LEAGUE >= 3));
        vector<Game::Task> tasks;
        for (int p = 0; p < 2; p++) {
            string line;
            auto st = chrono::steady_clock::now();
            bool ok = bots[p].readLine(line, turn == 1 ? 3000 : 1000);
            double ms = chrono::duration<double, milli>(chrono::steady_clock::now() - st).count();
            bots[p].maxMs = max(bots[p].maxMs, ms);
            if (turn > 1 && ms > 50) bots[p].slow++;
            if (getenv("TIMES")) fprintf(stderr, "T %d %d %.2f %d %d\n", turn, p, ms, g.totalUnits(p), g.totalUnits(1 - p));
            if (!ok) { dead[p] = true; why[p] = "timeout/crash"; continue; }
            if (verbose && turn <= (getenv("VTURNS") ? atoi(getenv("VTURNS")) : 3)) fprintf(stderr, "  p%d: %s\n", p, line.c_str());
            if (getenv("TRACE")) {  // TRACE=<prefix>: write each player's output lines to <prefix>.0 / <prefix>.1
                static FILE *tf[2] = {nullptr, nullptr};
                if (!tf[p]) tf[p] = fopen((string(getenv("TRACE")) + "." + to_string(p)).c_str(), "w");
                fprintf(tf[p], "%s\n", line.c_str()); fflush(tf[p]);
            }
            string err;
            if (!g.parse(p, line, tasks, err)) { dead[p] = true; why[p] = err; }
        }
        if (verbose) fprintf(stderr, "turn %d score %d-%d tris %d-%d units %d-%d\n", turn, g.score[0], g.score[1], g.ownedTris(0), g.ownedTris(1), g.totalUnits(0), g.totalUnits(1));
        if (getenv("SIDESTATS")) {  // per turn, triangles and units of each player on player 0's half (x left of centre) and player 1's half
            const double cx = SIDE_BORDER + (WIDTH - 1) / 2.0;
            int tr[2][2] = {}, un[2][2] = {};  // [player][half]
            for (auto &t : g.tri) if (t.owner >= 0) tr[t.owner][(g.X[t.a] + g.X[t.b] + g.X[t.c]) / 3.0 < cx ? 0 : 1]++;
            for (int v = 0; v < g.n; v++) for (int q = 0; q < 2; q++) un[q][g.X[v] < cx ? 0 : 1] += g.units[q][v];
            fprintf(stderr, "side %d %d %d %d %d %d %d %d %d\n", turn, tr[0][0], tr[0][1], tr[1][0], tr[1][1], un[0][0], un[0][1], un[1][0], un[1][1]);
        }
        if (dead[0] || dead[1]) break;
        g.runTasks(tasks);
    }
    Result r;
    for (int p = 0; p < 2; p++) { r.s[p] = dead[p] ? -1 : g.score[p]; r.why[p] = why[p]; }
    for (int p = 0; p < 2; p++) if (bots[p].slow) fprintf(stderr, "  warn: bot %d slow turns %d (max %.1f ms)\n", p, bots[p].slow, bots[p].maxMs);
    bots[0].stop(); bots[1].stop();
    return r;
}

int main(int argc, char **argv) {
    if (argc < 4) { fprintf(stderr, "usage: sim botA botB games [firstSeed] [-v]\n"); return 1; }
    string A = argv[1], B = argv[2];
    // B may be "pool:cmd1,cmd2,...": each map gets one of them at random (by seed), for both seats
    vector<string> pool;
    if (B.rfind("pool:", 0) == 0) {
        stringstream ps(B.substr(5)); string c;
        while (getline(ps, c, ',')) if (!c.empty()) pool.push_back(c);
    }
    setenv("SPEEDUP", "7", 0);  // bots get the search budget of an online turn (CodinGame is about 7x slower); set SPEEDUP=1 to disable
    int games = atoi(argv[3]);
    long long seed0 = argc > 4 && strcmp(argv[4], "-v") ? atoll(argv[4]) : 1;
    bool verbose = false; for (int i = 4; i < argc; i++) if (!strcmp(argv[i], "-v")) verbose = true;
    // games run in SIM_JOBS parallel worker processes (default 4: each game keeps 2 cores busy and bots search for a fixed
    // time, so more jobs than core pairs would weaken them); traced or verbose runs stay sequential
    int jobs = getenv("SIM_JOBS") ? max(1, atoi(getenv("SIM_JOBS"))) : 4;
    if (verbose || getenv("TRACE")) jobs = 1;
    jobs = min(jobs, max(1, games));
    int fds[2];
    if (pipe(fds)) return 1;
    for (int w = 0; w < jobs; w++) {
        if (fork() != 0) continue;
        close(fds[0]);
        for (int i = w; i < games; i += jobs) {
            mt19937_64 rng(seed0 + i / 2);  // both seats play each map
            Game g;
            if (getenv("MAPFILE")) { ifstream f(getenv("MAPFILE")); string a, b, c; f >> a >> b >> c; g.load(a, b, c); } else g.generate(rng);
            bool swap = i % 2;
            string Bi = B;
            if (!pool.empty()) { mt19937_64 pick(seed0 + i / 2 + 777); Bi = pool[pick() % pool.size()]; }
            string BiName = Bi;
            Bi = jitterCmd(Bi, seed0 + i / 2);
            Result r = swap ? play(g, Bi, A, verbose) : play(g, A, Bi, verbose);
            int ra = swap ? r.s[1] : r.s[0], rb = swap ? r.s[0] : r.s[1];
            string wa = swap ? r.why[1] : r.why[0], wb = swap ? r.why[0] : r.why[1];
            const char *res = ra > rb ? "WIN " : ra < rb ? "LOSS" : "DRAW";
            char line[400];
            string bName = BiName != B || BiName.rfind("jitter:", 0) == 0 ? " vs " + BiName : "";
            int len = snprintf(line, sizeof line, "%d %d %d game %d seed %lld triangles %zu: A(%s)=%d B=%d %s %s%s%s\n", i, ra, rb, i, seed0 + i / 2,
                               g.tri.size(), swap ? "p1" : "p0", ra, rb, res, wa.c_str(), wb.c_str(), bName.c_str());
            if (write(fds[1], line, min(len, (int)sizeof line - 1)) < 0) _exit(1);  // one write per line (atomic below PIPE_BUF)
        }
        _exit(0);
    }
    close(fds[1]);
    vector<string> lines(games);
    vector<pair<int, int>> scores(games, {0, 0});
    FILE *in = fdopen(fds[0], "r");
    char buf[512];
    int next = 0;
    while (fgets(buf, sizeof buf, in)) {
        int i, ra, rb, off;
        if (sscanf(buf, "%d %d %d %n", &i, &ra, &rb, &off) < 3 || i < 0 || i >= games) continue;
        lines[i] = buf + off; scores[i] = {ra, rb};
        while (next < games && !lines[next].empty()) { fputs(lines[next].c_str(), stdout); fflush(stdout); next++; }
    }
    while (wait(nullptr) > 0) {}
    int wins = 0, losses = 0, draws = 0; long long sa = 0, sb = 0;
    for (int i = 0; i < games; i++) {
        if (lines[i].empty()) { fprintf(stderr, "game %d missing\n", i); continue; }
        int ra = scores[i].first, rb = scores[i].second;
        sa += max(0, ra); sb += max(0, rb);
        if (ra > rb) wins++; else if (ra < rb) losses++; else draws++;
    }
    printf("A wins %d, losses %d, draws %d (avg score %.1f vs %.1f)\n", wins, losses, draws, (double)sa / games, (double)sb / games);
}
