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
            int dn = open("/dev/null", 1); dup2(dn, 2);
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
            if (!ok) { dead[p] = true; why[p] = "timeout/crash"; continue; }
            if (verbose && turn <= 3) fprintf(stderr, "  p%d: %s\n", p, line.c_str());
            if (getenv("TRACE")) {  // TRACE=<prefix>: write each player's output lines to <prefix>.0 / <prefix>.1
                static FILE *tf[2] = {nullptr, nullptr};
                if (!tf[p]) tf[p] = fopen((string(getenv("TRACE")) + "." + to_string(p)).c_str(), "w");
                fprintf(tf[p], "%s\n", line.c_str()); fflush(tf[p]);
            }
            string err;
            if (!g.parse(p, line, tasks, err)) { dead[p] = true; why[p] = err; }
        }
        if (verbose) fprintf(stderr, "turn %d score %d-%d tris %d-%d units %d-%d\n", turn, g.score[0], g.score[1], g.ownedTris(0), g.ownedTris(1), g.totalUnits(0), g.totalUnits(1));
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
    setenv("SPEEDUP", "7", 0);  // bots get the search budget of an online turn (CodinGame is about 7x slower); set SPEEDUP=1 to disable
    int games = atoi(argv[3]);
    long long seed0 = argc > 4 && strcmp(argv[4], "-v") ? atoll(argv[4]) : 1;
    bool verbose = false; for (int i = 4; i < argc; i++) if (!strcmp(argv[i], "-v")) verbose = true;
    int wins = 0, losses = 0, draws = 0; long long sa = 0, sb = 0;
    for (int i = 0; i < games; i++) {
        mt19937_64 rng(seed0 + i / 2);  // both seats play each map
        Game g;
        if (getenv("MAPFILE")) { ifstream f(getenv("MAPFILE")); string a, b, c; f >> a >> b >> c; g.load(a, b, c); } else g.generate(rng);
        bool swap = i % 2;
        Result r = swap ? play(g, B, A, verbose) : play(g, A, B, verbose);
        int ra = swap ? r.s[1] : r.s[0], rb = swap ? r.s[0] : r.s[1];
        string wa = swap ? r.why[1] : r.why[0], wb = swap ? r.why[0] : r.why[1];
        sa += max(0, ra); sb += max(0, rb);
        const char *res = ra > rb ? "WIN " : ra < rb ? "LOSS" : "DRAW";
        if (ra > rb) wins++; else if (ra < rb) losses++; else draws++;
        printf("game %d seed %lld triangles %zu: A(%s)=%d B=%d %s %s%s\n", i, seed0 + i / 2, g.tri.size(), swap ? "p1" : "p0", ra, rb, res, wa.c_str(), wb.c_str());
        fflush(stdout);
    }
    printf("A wins %d, losses %d, draws %d (avg score %.1f vs %.1f)\n", wins, losses, draws, (double)sa / games, (double)sb / games);
}
