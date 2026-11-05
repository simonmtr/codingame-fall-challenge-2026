// Times a bot on the exact states of a recorded game: feeds it the referee input of every turn (as player SEAT), but
// plays the recorded commands of both players, so the states match the real game. Prints per turn: ms, units, tris.
// Usage: timereplay <bot cmd> < game.txt   (topjson.py text: nodes, edges, units, then "cmd0\tcmd1" per turn); SEAT=0|1
#include "../sim/engine.h"
#include <iostream>
#include <poll.h>
struct Proc {
    pid_t pid = -1; int in = -1, out = -1;
    void start(const string &cmd) {
        int to[2], from[2]; if (pipe(to) || pipe(from)) exit(1);
        pid = fork();
        if (pid == 0) { dup2(to[0], 0); dup2(from[1], 1); close(to[1]); close(from[0]); int dn = open("/dev/null", 1); dup2(dn, 2);
            execl("/bin/sh", "sh", "-c", cmd.c_str(), (char *)nullptr); _exit(1); }
        close(to[0]); close(from[1]); in = to[1]; out = from[0];
    }
    void send(const string &s) { size_t o = 0; while (o < s.size()) { ssize_t w = write(in, s.data() + o, s.size() - o); if (w <= 0) break; o += w; } }
    bool readLine(string &line, int ms) {
        line.clear(); auto st = chrono::steady_clock::now();
        while (true) {
            int el = chrono::duration_cast<chrono::milliseconds>(chrono::steady_clock::now() - st).count();
            if (el > ms) return false;
            pollfd pf{out, POLLIN, 0}; if (poll(&pf, 1, ms - el) <= 0) return false;
            char c; if (read(out, &c, 1) <= 0) return false;
            if (c == '\n') return true; line += c;
        }
    }
};
int main(int argc, char **argv) {
    int seat = getenv("SEAT") ? atoi(getenv("SEAT")) : 0;
    string nodes, edges, us; getline(cin, nodes); getline(cin, edges); getline(cin, us);
    Game g; g.league = 2; g.load(nodes, edges, us);
    Proc b; b.start(argv[1]);
    string line; int turn = 0;
    while (getline(cin, line)) {
        turn++;
        while (g.finalizeTurn()) {}
        b.send(g.input(seat, turn == 1, false));
        string out; auto st = chrono::steady_clock::now();
        bool ok = b.readLine(out, turn == 1 ? 5000 : 2000);
        double ms = chrono::duration<double, milli>(chrono::steady_clock::now() - st).count();
        printf("turn %d ms %.2f%s units %d-%d tris %d-%d\n", turn, ms, ok ? "" : " NO-ANSWER", g.totalUnits(seat), g.totalUnits(1 - seat), g.ownedTris(seat), g.ownedTris(1 - seat));
        fflush(stdout);
        if (getenv("PRINT")) printf("  out: %s\n", out.c_str());
        size_t tab = line.find('\t');
        string c[2] = {line.substr(0, tab), tab == string::npos ? "" : line.substr(tab + 1)};
        vector<Game::Task> ts; string err;
        for (int p = 0; p < 2; p++) { vector<Game::Task> t; g.parse(p, c[p], t, err); for (auto &x : t) ts.push_back(x); }
        g.runTasks(ts);
    }
}
