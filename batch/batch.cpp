// batch: plays thousands of TryAngle Catch games in parallel, in one process.
//
// Bots are compiled in (batch/bots.h lists them) and run as objects in worker threads: no processes, no pipes, no
// wall-clock budgets. Search bots get a fixed number of iterations per turn (ITERS), so a game is reproducible from
// its seed and the bot specs. The game loop and rules are the replay-verified ones of sim/engine.h (same loop as
// sim/sim and the arena).
//
// Build: batch/build.sh
// Run:   batch/batch [options] A B              one matchup; a bot spec is name[:KEY=VAL,KEY=VAL...]
//        batch/batch [options] --matchups FILE  one matchup per line: A B [games]
//        batch/batch --list                     the compiled bots and their parameters
// Options: --games N (per matchup, default 100; both seats of each map), --threads N (default: all cores),
//          --seed S (first map seed, default 1), --league L (default 2), --iters N (ITERS for specs without it,
//          default 100), --out FILE (default batch/out/<time>.tsv), --quiet, --trace PREFIX (command lines of
//          every game to PREFIX.<game index>, for debugging small runs)
// Output: one TSV line per game (header in the file), a summary per matchup on stderr.
#define BATCH
#include "bots.h"
#include <atomic>
#include <climits>
#include <mutex>
#include <sys/stat.h>
#include <thread>

struct Spec {
    string text, name;
    map<string, string> params;
    const BotInfo *bot = nullptr;
};
struct Matchup { Spec a, b; int games; };
struct Job { int m, game; uint64_t seed; bool swap; };  // swap: A plays seat 1
struct Result { int s[2] = {0, 0}; string why[2]; int turns = 0; double ms[2] = {0, 0}; };

static bool parseSpec(const string &text, long defIters, Spec &s, string &err) {
    s.text = text;
    size_t c = text.find(':');
    s.name = text.substr(0, c);
    auto it = botRegistry().find(s.name);
    if (it == botRegistry().end()) { err = "unknown bot " + s.name + " (see --list)"; return false; }
    s.bot = &it->second;
    if (c != string::npos) {
        stringstream ss(text.substr(c + 1));
        string kv;
        while (getline(ss, kv, ',')) {
            size_t e = kv.find('=');
            if (e == string::npos || e == 0) { err = "bad parameter '" + kv + "' in " + text; return false; }
            s.params[kv.substr(0, e)] = kv.substr(e + 1);
        }
    }
    if (!s.params.count("ITERS")) s.params["ITERS"] = to_string(defIters);
    return true;
}

// one game; the loop is the one of sim/sim.cpp and the arena
static string tracePrefix;  // --trace: every game's command lines, <prefix>.<game index>
static Result playGame(uint64_t seed, int league, const Spec *sp[2], long gameIndex) {
    FILE *tf = tracePrefix.empty() ? nullptr : fopen((tracePrefix + "." + to_string(gameIndex)).c_str(), "w");
    Result r;
    Game g;
    g.league = league;
    { mt19937_64 rng(seed); g.generate(rng); }
    unique_ptr<BotBase> bots[2];
    for (int p = 0; p < 2; p++) {
        const map<string, string> &m = sp[p]->params;
        bots[p] = sp[p]->bot->make([&m](const char *k) -> const char * { auto it = m.find(k); return it == m.end() ? nullptr : it->second.c_str(); });
    }
    bool dead[2] = {false, false};
    int turn;
    for (turn = 1; turn <= 200 && !dead[0] && !dead[1]; turn++) {
        while (g.finalizeTurn()) {}
        for (int p = 0; p < 2; p++) {
            int o = 1 - p;
            if (g.totalUnits(p) == 0 && g.ownedTris(p) == 0) { dead[p] = true; r.why[p] = "no units or triangles"; continue; }
            if (g.totalUnits(p) == 1 && g.ownedTris(p) == 0 && g.score[p] < g.score[o]) { dead[p] = true; r.why[p] = "can't score any more points"; continue; }
            if (g.ownedTris(o) >= g.tri.size() * 0.8) { dead[p] = true; r.why[p] = "dominated"; continue; }
        }
        if (dead[0] || dead[1]) break;
        vector<Game::Task> tasks;
        for (int p = 0; p < 2; p++) {
            istringstream in(g.input(p, turn == 1, g.league >= 3));
            auto t0 = chrono::steady_clock::now();
            string line = bots[p]->turn(in);
            r.ms[p] += chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count();
            if (tf) fprintf(tf, "%d p%d %s\n", turn, p, line.c_str());
            if (line.empty()) { dead[p] = true; r.why[p] = "no output"; continue; }
            string e;
            if (!g.parse(p, line, tasks, e)) { dead[p] = true; r.why[p] = e; }
        }
        if (dead[0] || dead[1]) break;
        g.runTasks(tasks);
    }
    // no final finalizeTurn: the game ends on the referee's state as sim/sim has it (replay-verified final scores)
    r.turns = min(turn, 200);
    if (tf) fclose(tf);
    for (int p = 0; p < 2; p++) { r.s[p] = dead[p] ? -1 : g.score[p]; r.ms[p] /= max(1, r.turns); }
    return r;
}

static string clean(string s) { for (auto &c : s) if (c == '\t' || c == '\n') c = ' '; return s; }

int main(int argc, char **argv) {
    int games = 100, threads = thread::hardware_concurrency(), league = 2;
    long defIters = 100;
    uint64_t seed0 = 1;
    string out, matchFile;
    bool quiet = false;
    vector<string> pos;
    for (int i = 1; i < argc; i++) {
        string a = argv[i];
        auto val = [&]() -> string { if (i + 1 >= argc) { fprintf(stderr, "%s needs a value\n", a.c_str()); exit(2); } return argv[++i]; };
        if (a == "--games") games = atoi(val().c_str());
        else if (a == "--threads") threads = atoi(val().c_str());
        else if (a == "--seed") seed0 = strtoull(val().c_str(), nullptr, 10);
        else if (a == "--league") league = atoi(val().c_str());
        else if (a == "--iters") defIters = atol(val().c_str());
        else if (a == "--out") out = val();
        else if (a == "--matchups") matchFile = val();
        else if (a == "--quiet") quiet = true;
        else if (a == "--trace") tracePrefix = val();
        else if (a == "--list") {
            for (auto &kv : botRegistry()) printf("%s\n  %s\n", kv.first.c_str(), kv.second.params.c_str());
            return 0;
        } else if (a.size() > 1 && a[0] == '-') { fprintf(stderr, "unknown option %s (see the head of batch/batch.cpp)\n", a.c_str()); return 2; }
        else pos.push_back(a);
    }
    vector<Matchup> ms;
    string err;
    auto addMatch = [&](const string &a, const string &b, int n) {
        Matchup m; m.games = n;
        if (!parseSpec(a, defIters, m.a, err) || !parseSpec(b, defIters, m.b, err)) { fprintf(stderr, "%s\n", err.c_str()); exit(2); }
        ms.push_back(m);
    };
    if (!matchFile.empty()) {
        ifstream f(matchFile);
        if (!f) { fprintf(stderr, "cannot read %s\n", matchFile.c_str()); return 2; }
        string line;
        while (getline(f, line)) {
            stringstream ss(line); string a, b; int n = games;
            if (!(ss >> a) || a[0] == '#' || !(ss >> b)) continue;
            ss >> n;
            addMatch(a, b, n);
        }
    } else if (pos.size() == 2) addMatch(pos[0], pos[1], games);
    else { fprintf(stderr, "usage: batch/batch [options] A B | --matchups FILE | --list (see the head of batch/batch.cpp)\n"); return 2; }
    threads = max(1, threads);

    vector<Job> jobs;
    for (int m = 0; m < (int)ms.size(); m++)
        for (int i = 0; i < ms[m].games; i++) jobs.push_back({m, i, seed0 + i / 2, i % 2 == 1});
    if (out.empty()) {
        time_t t = time(nullptr); char b[32]; strftime(b, sizeof b, "%Y%m%d-%H%M%S", localtime(&t));
        out = string("batch/out/") + b + ".tsv";
    }
    for (size_t k = out.find('/'); k != string::npos; k = out.find('/', k + 1)) mkdir(out.substr(0, k).c_str(), 0755);
    FILE *fo = fopen(out.c_str(), "w");
    if (!fo) { fprintf(stderr, "cannot write %s\n", out.c_str()); return 2; }
    fprintf(fo, "matchup\tgame\tseed\ta_seat\ta\tb\tscore_a\tscore_b\twhy_a\twhy_b\tturns\tms_a\tms_b\n");

    vector<Result> res(jobs.size());
    atomic<size_t> next{0}, done{0};
    mutex mo;
    auto t0 = chrono::steady_clock::now();
    // the arena dashboard's Pause button creates arena/data/PAUSED: no new games start while it exists
    string pauseFile;
    { char rp[PATH_MAX]; if (realpath(argv[0], rp)) { string d = rp; d = d.substr(0, d.rfind('/')); pauseFile = d.substr(0, d.rfind('/')) + "/arena/data/PAUSED"; } }
    auto paused = [&] { struct stat st; return !pauseFile.empty() && stat(pauseFile.c_str(), &st) == 0; };
    auto worker = [&] {
        size_t i;
        while ((i = next++) < jobs.size()) {
            while (paused()) this_thread::sleep_for(chrono::seconds(2));
            auto &j = jobs[i];
            auto &m = ms[j.m];
            const Spec *sp[2] = {j.swap ? &m.b : &m.a, j.swap ? &m.a : &m.b};
            Result r = playGame(j.seed, league, sp, (long)i);
            int A = j.swap ? 1 : 0, B = 1 - A;
            {
                lock_guard<mutex> l(mo);
                fprintf(fo, "%d\t%d\t%llu\t%d\t%s\t%s\t%d\t%d\t%s\t%s\t%d\t%.3f\t%.3f\n", j.m, j.game, (unsigned long long)j.seed, A, m.a.text.c_str(), m.b.text.c_str(),
                        r.s[A], r.s[B], clean(r.why[A]).c_str(), clean(r.why[B]).c_str(), r.turns, r.ms[A], r.ms[B]);
            }
            res[i] = r;
            done++;
        }
    };
    vector<thread> th;
    for (int t = 0; t < threads; t++) th.emplace_back(worker);
    while (!quiet && done < jobs.size()) {
        this_thread::sleep_for(chrono::milliseconds(2000));
        double el = chrono::duration<double>(chrono::steady_clock::now() - t0).count();
        size_t d = done;
        fprintf(stderr, "\r%zu/%zu games, %.1f games/s, %.0f s left   ", d, jobs.size(), d / el, d ? (jobs.size() - d) * el / d : 0.0);
    }
    for (auto &t : th) t.join();
    fclose(fo);
    double el = chrono::duration<double>(chrono::steady_clock::now() - t0).count();
    if (!quiet) fprintf(stderr, "\r%zu games in %.1f s (%.1f games/s, %d threads) -> %s\n", jobs.size(), el, jobs.size() / el, threads, out.c_str());

    // summary per matchup (counts only)
    for (int m = 0; m < (int)ms.size(); m++) {
        int w = 0, d = 0, l = 0, n = 0; double sa = 0, sb = 0, ma = 0, mb = 0, tu = 0;
        for (size_t i = 0; i < jobs.size(); i++) {
            if (jobs[i].m != m) continue;
            auto &r = res[i]; int A = jobs[i].swap ? 1 : 0, B = 1 - A;
            n++; sa += r.s[A]; sb += r.s[B]; ma += r.ms[A]; mb += r.ms[B]; tu += r.turns;
            if (r.s[A] > r.s[B]) w++; else if (r.s[A] < r.s[B]) l++; else d++;
        }
        if (!n) continue;
        printf("%s vs %s: %d games, A wins %d, draws %d, losses %d | avg score %.1f vs %.1f | avg turns %.0f | ms/turn %.2f vs %.2f\n", ms[m].a.text.c_str(), ms[m].b.text.c_str(), n, w, d, l,
               sa / n, sb / n, tu / n, ma / n, mb / n);
    }
}
