#pragma GCC optimize("O3")
// v6 (Gold): v5r (bot9 = growth loop + one-turn engine search, fast simulator, paths in the search) plus
// W_CONTEST (houses the opponent can outnumber next turn) and a per-thread CPU clock in the arena (SPEEDUP > 1),
// so many parallel games stay fair. See LEARNINGS.md.
// Interface between a bot and the two ways it runs:
// - online: a normal program on stdin/stdout (CodinGame, the arena, sim/sim). Search budget = wall time.
// - plugin: a shared library the arena loads (PLUGIN defined); same budget rules as batch.
// - batch:  compiled into batch/batch.cpp with BATCH defined; many games run in threads of one process, no I/O,
//           search budget = a fixed number of iterations (ITERS), so every game is reproducible from its seed.
// A bot is a class derived from BotBase, with all its state in members (no globals: games run in parallel), its
// parameters read through a ParamGet (environment online, a parameter map in batch), and one BOT_MAIN line.
// Local simulator of TryAngle Catch (port of the referee in ../referee), runs two bot executables against each other.
// Usage: sim <botA> <botB> <games> [firstSeed] [-v]   (seats alternate; botA is player 0 on even games)
#include <algorithm>
#include <chrono>
#include <cmath>
#include <csignal>
#include <fcntl.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <poll.h>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
using namespace std;

static const int NODE_COUNT = 50, SIDE_BORDER = 80, TOP_BORDER = 70, BOTTOM_BORDER = 190;
static const int WIDTH = 1920 - 2 * SIDE_BORDER, HEIGHT = 1080 - TOP_BORDER - BOTTOM_BORDER;
static const int NODE_MIN_DIST = 140, MIN_TRIANGLE_COUNT = 20, MAX_PATH_LENGTH = 400, MAX_ANGLE = 160;
static const double SPARSE_MIN = 0.1, SPARSE_MAX = 0.5;
static const int LEAGUE = getenv("LEAGUE") ? atoi(getenv("LEAGUE")) : 2;  // league level: 1 move/spawn, 2 +attack, 3 +paths (current Silver = 2)

struct Tri { int a, b, c; int owner = -1; bool can[2] = {true, true}; int initialOwner = -1; };

struct Game {
    int n = 0;
    int X[NODE_COUNT], Y[NODE_COUNT];
    vector<int> nb[NODE_COUNT];
    int units[2][NODE_COUNT] = {}, rem[2][NODE_COUNT] = {};
    int score[2] = {0, 0};
    vector<Tri> tri;
    bool killedSurrounded = false;
    int league = LEAGUE;  // per game, so one process can run games of different leagues

    bool adjacent(int a, int b) const { return find(nb[a].begin(), nb[a].end(), b) != nb[a].end(); }
    void addEdge(int a, int b) {
        if (adjacent(a, b)) return;
        nb[a].push_back(b); sort(nb[a].begin(), nb[a].end());
        nb[b].push_back(a); sort(nb[b].begin(), nb[b].end());
    }
    void removeEdge(int a, int b) {
        nb[a].erase(remove(nb[a].begin(), nb[a].end(), b), nb[a].end());
        nb[b].erase(remove(nb[b].begin(), nb[b].end(), a), nb[b].end());
    }
    int dist2(int a, int b) const { int dx = X[a] - X[b], dy = Y[a] - Y[b]; return dx * dx + dy * dy; }
    double dist(int a, int b) const { return sqrt((double)dist2(a, b)); }
    bool ccw(int a, int b, int c) const { return (long long)(Y[c] - Y[a]) * (X[b] - X[a]) > (long long)(Y[b] - Y[a]) * (X[c] - X[a]); }
    bool crossing(int a1, int a2, int b1, int b2) const {
        if (a1 == b1 || a2 == b1 || a1 == b2 || a2 == b2) return false;
        return ccw(a1, b1, b2) != ccw(a2, b1, b2) && ccw(a1, a2, b1) != ccw(a1, a2, b2);
    }
    bool blocked(int a, int b) const {  // would edge a-b be blocked by existing edges
        if (dist(a, b) > MAX_PATH_LENGTH) return true;
        for (int i = 0; i < n; i++) for (int j : nb[i]) if (j > i && crossing(a, b, i, j)) return true;
        return false;
    }
    bool inside(int p, int a, int b, int c) const {
        if (p == a || p == b || p == c) return false;
        bool c1 = ccw(p, a, b), c2 = ccw(p, b, c), c3 = ccw(p, c, a);
        bool hasNeg = !c1 || !c2 || !c3, hasPos = c1 || c2 || c3;
        return !(hasNeg && hasPos);
    }
    void updateTriangles() {
        vector<Tri> old = tri;
        tri.clear();
        for (int a = 0; a < n; a++) for (int b : nb[a]) for (int c : nb[b]) {
            if (!(a < b && b < c && adjacent(a, c))) continue;
            bool in = false;
            for (int p = 0; p < n && !in; p++) in = inside(p, a, b, c);
            if (in) continue;
            Tri t; t.a = a; t.b = b; t.c = c;
            for (auto &o : old) if (o.a == a && o.b == b && o.c == c) t = o;
            tri.push_back(t);
        }
    }
    vector<int> bfs(int s, int blockedNode = -1) const {
        vector<int> d(NODE_COUNT, NODE_COUNT);
        d[s] = 0; vector<int> q{s};
        for (size_t i = 0; i < q.size(); i++) for (int v : nb[q[i]]) if (d[v] == NODE_COUNT && v != blockedNode) { d[v] = d[q[i]] + 1; q.push_back(v); }
        return d;
    }
    bool stronglyConnected() const {
        for (int bl = 0; bl < n; bl++) {
            int s = bl == 0 ? 1 : 0;
            auto d = bfs(s, bl);
            int un = 0;
            for (int i = 0; i < n; i++) if (d[i] == NODE_COUNT) un++;
            if (un > 1) return false;
        }
        return true;
    }
    int mirror(int i) const { return i % 2 == 0 ? i + 1 : i - 1; }
    bool obtuse(const vector<int> &ids) const {  // triples including the last two ids
        int m = ids.size();
        for (int i = 0; i < m; i++) for (int j = i + 1; j < m; j++) for (int k = j + 1; k < m; k++) {
            if (k < m - 2) continue;  // triples involving n1 or n2 only
            double a = dist(ids[i], ids[j]), b = dist(ids[i], ids[k]), c = dist(ids[j], ids[k]);
            if (a > MAX_PATH_LENGTH || b > MAX_PATH_LENGTH || c > MAX_PATH_LENGTH) continue;
            double al = acos((b * b + c * c - a * a) / (2 * b * c)) * 180 / M_PI;
            double be = acos((a * a + c * c - b * b) / (2 * a * c)) * 180 / M_PI;
            double ga = acos((a * a + b * b - c * c) / (2 * a * b)) * 180 / M_PI;
            if (al > MAX_ANGLE || be > MAX_ANGLE || ga > MAX_ANGLE) return true;
        }
        return false;
    }

    void generate(mt19937_64 &rng) {
        auto nextInt = [&](int bound) { return (int)(rng() % (unsigned long long)bound); };
        vector<pair<int, int>> existing;
        while (true) {
            for (int i = 0; i < NODE_COUNT; i++) nb[i].clear();
            n = 0;
            set<int> nodeDistances;
            vector<int> ids;
            int tries = 0;
            while (n < NODE_COUNT && tries++ < 10000) {
                int x = SIDE_BORDER + nextInt(WIDTH), y = TOP_BORDER + nextInt(HEIGHT);
                int mx = WIDTH - 1 - (x - SIDE_BORDER) + SIDE_BORDER, my = HEIGHT - 1 - (y - TOP_BORDER) + TOP_BORDER;
                int i1 = n, i2 = n + 1;
                X[i1] = x; Y[i1] = y; X[i2] = mx; Y[i2] = my;
                bool bad = false;
                for (int k = 0; k < n && !bad; k++) bad = dist(k, i1) < NODE_MIN_DIST;
                if (bad || dist(i1, i2) < NODE_MIN_DIST || nodeDistances.count(dist2(i1, i2))) continue;
                for (int k = 0; k < n && !bad; k++) bad = nodeDistances.count(dist2(k, i1)) > 0;
                if (bad) continue;
                vector<int> l = ids; l.push_back(i1); l.push_back(i2);
                if (obtuse(l)) continue;
                nodeDistances.insert(dist2(i1, i2));
                for (int k = 0; k < n; k++) nodeDistances.insert(dist2(k, i1));
                ids = l; n += 2;
            }
            vector<tuple<double, int, int>> edges;
            for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) edges.emplace_back(dist(i, j), i, j);
            stable_sort(edges.begin(), edges.end(), [](auto &a, auto &b) { return get<0>(a) < get<0>(b); });
            existing.clear();
            for (auto &e : edges) {
                int a = get<1>(e), b = get<2>(e);
                if (blocked(a, b)) continue;
                addEdge(a, b); existing.emplace_back(a, b);
            }
            updateTriangles();
            if (stronglyConnected() && (int)tri.size() >= MIN_TRIANGLE_COUNT) break;
        }
        set<pair<int, int>> tested;
        uniform_real_distribution<double> ud(0, 1);
        int removeCount = (int)(existing.size() * (ud(rng) * (SPARSE_MAX - SPARSE_MIN) + SPARSE_MIN));
        while (removeCount > 0) {
            removeCount -= 2;
            auto e = existing[nextInt(existing.size())];
            if (tested.count(e)) continue;
            int m1 = mirror(e.first), m2 = mirror(e.second);
            pair<int, int> partner = {-1, -1};
            for (auto &f : existing) if ((f.first == m1 && f.second == m2) || (f.first == m2 && f.second == m1)) partner = f;
            tested.insert(e); tested.insert(partner);
            updateTriangles();
            removeEdge(e.first, e.second);
            if (partner.first >= 0) removeEdge(partner.first, partner.second);
            updateTriangles();
            if ((int)tri.size() >= MIN_TRIANGLE_COUNT && stronglyConnected()) {
                existing.erase(remove(existing.begin(), existing.end(), e), existing.end());
                if (partner.first >= 0) existing.erase(remove(existing.begin(), existing.end(), partner), existing.end());
            } else {
                addEdge(e.first, e.second);
                if (partner.first >= 0) addEdge(partner.first, partner.second);
            }
        }
        placeUnits();
    }
    void placeUnits() {
        vector<int> byX(n);
        for (int i = 0; i < n; i++) byX[i] = i;
        stable_sort(byX.begin(), byX.end(), [&](int a, int b) { return X[a] < X[b]; });
        memset(units, 0, sizeof units);
        for (int i = 0; i < 3; i++) { units[0][byX[i]] = 1; units[1][mirror(byX[i])] = 1; }
        updateTriangles();
        while (finalizeTurn()) {}
    }
    // load map from the "nodes=", "edges=", "units=" strings of a game log
    void load(const string &nodes, const string &edges, const string &us) {
        n = 0; for (int i = 0; i < NODE_COUNT; i++) nb[i].clear();
        auto split = [](const string &s, char c) { vector<string> r; string cur; for (char ch : s) { if (ch == c) { r.push_back(cur); cur.clear(); } else cur += ch; } r.push_back(cur); return r; };
        for (auto &p : split(nodes, '_')) { int x, y; sscanf(p.c_str(), "%d,%d", &x, &y); X[n] = x; Y[n] = y; n++; }
        for (auto &p : split(edges, '_')) { int a, b; if (sscanf(p.c_str(), "%d,%d", &a, &b) == 2) addEdge(a, b); }
        memset(units, 0, sizeof units);
        int i = 0; for (auto &p : split(us, '_')) { sscanf(p.c_str(), "%d,%d", &units[0][i], &units[1][i]); i++; }
        updateTriangles();
        while (finalizeTurn()) {}
    }

    int nodeOwner(int v) const {
        if (!nb[v].empty()) {
            bool a0 = true, a1 = true;
            for (int w : nb[v]) { if (!(units[0][w] > units[1][w])) a0 = false; if (!(units[1][w] > units[0][w])) a1 = false; }
            if (a0) return 0;
            if (a1) return 1;
        }
        if (units[0][v] > units[1][v]) return 0;
        if (units[1][v] > units[0][v]) return 1;
        return -1;
    }
    bool surroundNodes() {
        if (killedSurrounded) return false;
        killedSurrounded = true;
        vector<bool> adv[2];
        for (int i = 0; i < 2; i++) { adv[i].assign(n, false); for (int v = 0; v < n; v++) adv[i][v] = units[i][v] > units[1 - i][v]; }
        bool res = false;
        for (int i = 0; i < 2; i++) for (int v = 0; v < n; v++) {
            if (units[i][v] > 0 && !nb[v].empty()) {
                bool all = true;
                for (int w : nb[v]) if (!adv[1 - i][w]) { all = false; break; }
                if (all) { units[i][v] = 0; res = true; }
            }
        }
        return res;
    }
    bool captureTriangles() {
        bool res = false;
        for (auto &t : tri) {
            int old = t.owner;
            for (int p = 0; p < 2; p++)
                if (t.can[p] && nodeOwner(t.a) == p && nodeOwner(t.b) == p && nodeOwner(t.c) == p) t.owner = p;
            if (t.owner != old) res = true;
        }
        return res;
    }
    bool finalizeTurn() {
        memcpy(rem, units, sizeof units);
        for (auto &t : tri) for (int i = 0; i < 2; i++) {
            if (t.owner != -1) t.can[i] = t.owner != i;
            else t.can[i] = t.can[i] || (units[i][t.a] == 0 && units[i][t.b] == 0 && units[i][t.c] == 0);
        }
        if (surroundNodes() || captureTriangles()) return true;
        for (auto &t : tri) { if (t.owner != -1) score[t.owner]++; t.initialOwner = t.owner; }
        return false;
    }
    Tri *findTri(int a, int b, int c) {
        for (auto &t : tri) if ((t.a == a || t.b == a || t.c == a) && (t.a == b || t.b == b || t.c == b) && (t.a == c || t.b == c || t.c == c)) return &t;
        return nullptr;
    }
    bool canUse(const Tri &t, int p, int u) const {
        return t.owner == p && t.initialOwner == p && rem[p][t.a] >= u && rem[p][t.b] >= u && rem[p][t.c] >= u;
    }
    void useTri(Tri &t, int u) {
        int p = t.owner;
        for (int v : {t.a, t.b, t.c}) { int take = min(u, units[p][v]); units[p][v] -= take; rem[p][v] -= take; }
        t.can[p] = false; t.owner = -1;
    }
    bool triHasNeighbor(const Tri &t, int v) const { return adjacent(t.a, v) || adjacent(t.b, v) || adjacent(t.c, v); }
    bool triHasNode(const Tri &t, int v) const { return t.a == v || t.b == v || t.c == v; }

    // ---- tasks ----
    struct Task { int type; int player; int a = 0, b = 0, c = 0, d = 0; int cost = 0; };  // 0 attack,1 move,2 spawn,3 add,4 remove
    bool canApplyStrict(Task &t) {
        switch (t.type) {
            case 1: { if (t.a == t.b || rem[t.player][t.a] <= 0) return false; return true; }
            case 2: { Tri *tr = findTri(t.a, t.b, t.c); return tr && canUse(*tr, t.player, 0); }
            case 0: { Tri *tr = findTri(t.a, t.b, t.c); return tr && canUse(*tr, t.player, 1) && triHasNeighbor(*tr, t.d); }
            case 3: { Tri *tr = findTri(t.a, t.b, t.c); return tr && canUse(*tr, t.player, 1) && !adjacent(t.a, t.d) && !blocked(t.a, t.d); }
            case 4: { Tri *tr = findTri(t.a, t.b, t.c); return tr && canUse(*tr, t.player, 1) && adjacent(t.a, t.d) && !triHasNode(*tr, t.d); }
        }
        return false;
    }
    void applyTask(Task &t) {
        int p = t.player;
        if (t.type == 1) {
            int amount = min(t.d, rem[p][t.a]);
            if (amount <= 0) return;
            auto d = bfs(t.b);
            for (int nx : nb[t.a]) if (d[nx] < d[t.a]) { units[p][t.a] -= amount; rem[p][t.a] -= amount; units[p][nx] += amount; return; }
        } else if (t.type == 2) {
            Tri *tr = findTri(t.a, t.b, t.c); useTri(*tr, 0); units[p][t.a]++;
        } else if (t.type == 0) {
            Tri *tr = findTri(t.a, t.b, t.c); useTri(*tr, 1);
            units[1 - p][t.d] = 0; rem[1 - p][t.d] = 0;
        } else if (t.type == 3) {
            Tri *tr = findTri(t.a, t.b, t.c); useTri(*tr, 1); addEdge(t.a, t.d); updateTriangles();
        } else if (t.type == 4) {
            Tri *tr = findTri(t.a, t.b, t.c); useTri(*tr, 1); removeEdge(t.a, t.d); updateTriangles();
        }
    }
    // parse commands; returns false if the player must lose (critical error)
    bool parse(int p, const string &line, vector<Task> &out, string &err) {
        stringstream ss(line); string cmd;
        while (getline(ss, cmd, ';')) {
            stringstream cs(cmd); vector<string> tok; string w;
            while (cs >> w) tok.push_back(w);
            if (tok.empty()) continue;
            for (auto &ch : tok[0]) ch = toupper(ch);
            const string &k = tok[0];
            if (k == "WAIT" || k == "MSG" || k == "LINE" || k == "RECT" || k == "CIRCLE" || k == "TEXT") continue;
            int need = k == "MOVE" ? 4 : k == "SPAWN" ? 4 : k == "ATTACK" ? 5 : (k == "ADD_PATH" || k == "REMOVE_PATH") ? 5 : -1;
            if (need < 0 || (int)tok.size() != need) { err = "Unknown command: " + cmd; return false; }
            int v[4] = {0, 0, 0, 0};
            for (int i = 1; i < need; i++) { char *e; v[i - 1] = strtol(tok[i].c_str(), &e, 10); if (*e) { err = "Unknown command: " + cmd; return false; } }
            Task t; t.player = p;
            t.a = v[0]; t.b = v[1]; t.c = v[2]; t.d = v[3];
            if (k == "MOVE") { t.type = 1; t.d = v[2]; t.c = 0; if (t.a < 0 || t.a >= n || t.b < 0 || t.b >= n || t.d <= 0) continue; }
            else {
                int cnt = k == "SPAWN" ? 3 : 4;
                bool bad = false; for (int i = 0; i < cnt; i++) if (v[i] < 0 || v[i] >= n) bad = true;
                if (bad) continue;
                t.type = k == "SPAWN" ? 2 : k == "ATTACK" ? 0 : k == "ADD_PATH" ? 3 : 4;
                if (t.type == 3) t.cost = dist2(t.a, t.d);
                if (t.type == 0 && league < 2) continue;
                if (t.type >= 3 && league < 3) continue;
            }
            if (!canApplyStrict(t)) continue;
            out.push_back(t);
        }
        return true;
    }
    void runTasks(vector<Task> tasks) {
        killedSurrounded = false;  // the referee resets this every turn (applyActions runs every frame), even without tasks
        while (true) {
            // peek: drop inapplicable, pick lowest priority group
            vector<Task> keep;
            for (auto &t : tasks) if (canApplyStrict(t)) keep.push_back(t);
            tasks = keep;
            if (tasks.empty()) return;
            int prio = 99;
            for (auto &t : tasks) prio = min(prio, t.type);
            vector<Task> group, rest;
            for (auto &t : tasks) (t.type == prio ? group : rest).push_back(t);
            stable_sort(group.begin(), group.end(), [](const Task &x, const Task &y) { return x.cost < y.cost; });
            killedSurrounded = false;
            vector<Task> toApply, leftover;
            for (int p = 0; p < 2; p++) {
                bool stop = false;
                for (auto &t : group) {
                    if (t.player != p) continue;
                    if (stop) { leftover.push_back(t); continue; }
                    if (!canApplyStrict(t)) continue;
                    toApply.push_back(t);
                    if (prio == 0 || prio >= 3) stop = true;  // not allowMultiplePerFrame
                }
            }
            stable_sort(toApply.begin(), toApply.end(), [](const Task &x, const Task &y) { return x.cost < y.cost; });
            for (auto &t : toApply) {
                if (prio == 3 && (adjacent(t.a, t.d) || blocked(t.a, t.d))) continue;
                if ((prio == 1 || prio == 2) && !canApplyStrict(t)) continue;
                applyTask(t);
            }
            tasks = rest;
            for (auto &t : leftover) tasks.push_back(t);
        }
    }
    string input(int p, bool initial, bool allowNew) const {
        stringstream sb;
        if (initial) { sb << n << "\n"; for (int i = 0; i < n; i++) sb << i << " " << X[i] << " " << Y[i] << "\n"; }
        vector<pair<int, int>> links;
        for (int i = 0; i < n; i++) for (int j : nb[i]) if (j > i) links.emplace_back(i, j);
        vector<pair<int, int>> can;
        if (allowNew) for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (!adjacent(i, j) && !blocked(i, j)) can.emplace_back(i, j);
        sb << score[p] << " " << score[1 - p] << "\n";
        for (int i = 0; i < n; i++) sb << i << " " << units[p][i] << " " << units[1 - p][i] << "\n";
        sb << links.size() << "\n";
        for (auto &l : links) sb << l.first << " " << l.second << "\n";
        sb << tri.size() << "\n";
        for (auto &t : tri) {
            int o = t.owner == -1 ? -1 : (t.owner == p ? 0 : 1);
            sb << t.a << " " << t.b << " " << t.c << " " << o << " " << (t.can[p] ? 1 : 0) << " " << (t.can[1 - p] ? 1 : 0) << "\n";
        }
        sb << can.size() << "\n";
        for (auto &l : can) sb << l.first << " " << l.second << "\n";
        return sb.str();
    }
    int ownedTris(int p) const { int c = 0; for (auto &t : tri) if (t.owner == p) c++; return c; }
    int totalUnits(int p) const { int c = 0; for (int i = 0; i < n; i++) c += units[p][i]; return c; }
};

#include <climits>
#include <functional>
#include <iostream>
#include <memory>

using ParamGet = function<const char *(const char *)>;  // parameter value by name, nullptr: use the default

struct BotBase {
    virtual ~BotBase() {}
    // reads one turn of referee input (the first call also reads the initial input) and returns the command line;
    // "" at the end of the input
    virtual string turn(istream &in) = 0;
};

// per-turn search budget: wall time online, a fixed number of iterations when iters > 0
struct Budget {
    double ms = 0;
    long iters = 0, used = 0;
    chrono::steady_clock::time_point t0;
    void start(double ms_, long iters_) { ms = ms_; iters = iters_; used = 0; t0 = chrono::steady_clock::now(); }
    bool more() {
        if (iters > 0) return used++ < iters;
        used++;
        return chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count() < ms;
    }
};

// one turn of referee input into an engine Game, player 0 = us; returns false at the end of the input
inline bool readTurn(istream &in, Game &g, bool first) {
    if (first) {
        int n;
        if (!(in >> n)) return false;
        g.n = n;
        for (int i = 0; i < n; i++) { int id, x, y; in >> id >> x >> y; g.X[id] = x; g.Y[id] = y; }
    }
    int sp, so;
    if (!(in >> sp >> so)) return false;
    g.score[0] = sp; g.score[1] = so;
    for (int i = 0; i < g.n; i++) { int id, a, b; in >> id >> a >> b; g.units[0][id] = a; g.units[1][id] = b; }
    for (int i = 0; i < g.n; i++) g.nb[i].clear();
    int pc; in >> pc;
    for (int i = 0; i < pc; i++) { int a, b; in >> a >> b; g.addEdge(a, b); }
    int tc; in >> tc;
    g.tri.assign(tc, Tri());
    for (auto &t : g.tri) {
        int ow, mc, oc;
        in >> t.a >> t.b >> t.c >> ow >> mc >> oc;
        t.owner = ow; t.initialOwner = ow; t.can[0] = mc; t.can[1] = oc;
    }
    int lc; in >> lc;
    for (int i = 0; i < lc; i++) { int a, b; in >> a >> b; }
    memcpy(g.rem, g.units, sizeof g.units);
    g.killedSurrounded = false;
    return true;
}

// registry of the bots compiled into the batch engine
using BotFactory = function<unique_ptr<BotBase>(const ParamGet &)>;
struct BotInfo { BotFactory make; string params; };  // params: the bot's parameter list "NAME=default ..."
inline map<string, BotInfo> &botRegistry() { static map<string, BotInfo> r; return r; }
struct BotReg { BotReg(const char *name, BotFactory f, const char *params) { botRegistry()[name] = {f, params}; } };

#define BOT_CAT2(a, b) a##b
#define BOT_CAT(a, b) BOT_CAT2(a, b)
// BOT_MAIN("name", Class, "NAME=default ..."): registers the bot in the batch engine, or is the program's main online
#ifdef BATCH
#define BOT_MAIN(name, cls, params) \
    static BotReg BOT_CAT(botReg_, __COUNTER__)(name, [](const ParamGet &get) { return unique_ptr<BotBase>(new cls(get)); }, params);
#elif defined(PLUGIN)  // shared library the arena loads at run time (hot reload on source change)
#define BOT_MAIN(name, cls, params) \
    extern "C" BotBase *arena_make_bot(const ParamGet *get) { return new cls(*get); } \
    extern "C" const char *arena_bot_params() { return params; }
#else
#define BOT_MAIN(name, cls, params)                                                   \
    int main() {                                                                      \
        ios::sync_with_stdio(false);                                                  \
        cls bot([](const char *k) { return (const char *)getenv(k); });               \
        while (true) {                                                                \
            string s = bot.turn(cin);                                                 \
            if (s.empty()) return 0;                                                  \
            cout << s << endl;                                                        \
        }                                                                             \
    }
#endif
// bot9: our ladder bot's turn logic (bot3 growth loop + bot5 engine search with kills, defence and endgame weights), as a
// class with per-instance state so it runs in the arena and batch engine. Generated from bot5.cpp by
// tools/gen/bot9_header.py; do not edit by hand, regenerate.
// Use: bot9::B9 b; b.speedup = 7; (or b.evalLimit = N); string cmds = b.turnStep(in);  // in: referee input stream
// growth: the growth loop of our ladder bot (bot3 logic with GROWTH on, as in bot9 / ref-ladder's base plan), as a
// class with per-instance state so it can run in the arena and batch engine (many games per process).
// Generated from bot3.cpp by a script (wrap the mutable globals in struct Planner); do not edit by hand, regenerate.
// Use: Planner pl; pl.init(<initial input>); string cmds = pl.turn(<one turn of input, any player's view>, turn);
// growthTasks() turns those commands into engine tasks for the given player.
#include <queue>

namespace growth {
static double envd(const char *k, double d) { const char *v = getenv(k); return v ? atof(v) : d; }
static const int ATK_UNITS = envd("ATK_UNITS", 10), ATK_OPP = envd("ATK_OPP", 5), SPAWN_CAP = envd("SPAWN_CAP", 50), ATK_MULTI = envd("ATK_MULTI", 3);
// spawning: keep at least SPAWN_MIN_TRIS owned triangles unspent, no spawns from SPAWN_STOP_TURN on
static const int SPAWN_MIN_TRIS = envd("SPAWN_MIN_TRIS", 0), SPAWN_STOP_TURN = envd("SPAWN_STOP_TURN", 201);
// movement: WANDER 1 = boss behaviour (idle units walk randomly), 0 = idle units stay; SAFE 1 = re-route units that would be surrounded
static const int WANDER = envd("WANDER", 1), SAFE = envd("SAFE", 1);
// GOALS 1 = idle units walk to the nearest house that needs units (capturable corner or enemy-held house) instead of randomly,
// and always leave corners of used triangles so those can be recaptured
#ifndef BOT3_GOALS_DEFAULT
#define BOT3_GOALS_DEFAULT 1
#endif
// GOALS 2 = formation: first send idle units to houses chosen so that few units own many houses (an empty house is owned
// when all its neighbours are held), then GOALS 1 for the rest
#ifndef BOT3_ZONES_DEFAULT
#define BOT3_ZONES_DEFAULT 0
#endif
// ZONES 1: houses with an enemy unit 1-2 steps away are contested (an enemy 3+ steps away cannot capture, surround or
// attack there within 2 turns). Contested corners of my triangles get guards (enemy units on or next to the corner + 1)
// if the units within one step can cover it, else they are given up; captures prefer safe triangles; an enemy stack that
// could take a corner of my triangle is attacked from ZONE_ATK units.
static const int ZONES = envd("ZONES", BOT3_ZONES_DEFAULT), ZONE_ATK = envd("ZONE_ATK", 3), ZONE_GUARDS = envd("ZONE_GUARDS", 1), ZONE_GUARD_SUM = envd("ZONE_GUARD_SUM", 1), ZONE_PREFER = envd("ZONE_PREFER", 1);
#ifndef BOT3_GROWTH_DEFAULT
#define BOT3_GROWTH_DEFAULT 1
#endif
// growth: GROWTH_SPAWN spawns on the corner nearest the next capturable corner (the new unit moves next turn);
// GROWTH_MULTI plans complete captures (all three corners) for as many triangles as the free units allow, not just one
static const int GROWTH_SPAWN = envd("GROWTH_SPAWN", BOT3_GROWTH_DEFAULT), GROWTH_MULTI = envd("GROWTH_MULTI", BOT3_GROWTH_DEFAULT);
#ifndef BOT3_TARGET_DEFAULT
#define BOT3_TARGET_DEFAULT 0
#endif
// TARGET 1: plan a target state each turn instead of one capture: choose triangles greedily by triangles per unit per
// turn of travel (shared corners are only paid once), then assign units to the corner slots with the Hungarian method
static const int TARGET = envd("TARGET", BOT3_TARGET_DEFAULT), TARGET_AVOID = envd("TARGET_AVOID", 1), TARGET_METRIC = envd("TARGET_METRIC", 0);  // METRIC 1: closest triangle first  // AVOID: no slots on corners of used triangles
static int MUTATIONS = 10000;  // drift steps of the plan; bot_v2_bossplan lowers it deeper in its tree
static const int GOALS = envd("GOALS", BOT3_GOALS_DEFAULT), GOAL_ENEMY = envd("GOAL_ENEMY", 1), GOAL_STRICT = envd("GOAL_STRICT", 0);  // strict acceptance lost 44% in the simulator

struct Node { int id, x, y; vector<int> nb; int my = 0, opp = 0; int dist[50]; };
struct Tri { int c[3]; int owner; bool meCan, oppCan; };
struct Planner {
vector<Node> nodes;
vector<int> distSig;  // paths of the last distance computation
mt19937 rng{0};
int mutLimit = 0;  // > 0: overrides MUTATIONS for this planner (opening rollouts)
int rnd(int n) { return rng() % n; }

bool ccw(const Node &a, const Node &b, const Node &c) { return (c.y - a.y) * (b.x - a.x) > (b.y - a.y) * (c.x - a.x); }
bool isCrossing(int a1, int b1, int a2, int b2) {
    int s[4] = {a1, b1, a2, b2};
    sort(s, s + 4);
    if (unique(s, s + 4) - s < 4) return false;
    auto &A = nodes[a1], &B = nodes[b1], &C = nodes[a2], &D = nodes[b2];
    return ccw(A, C, D) != ccw(B, C, D) && ccw(A, B, A) != ccw(A, B, D);
}
bool canConnect(int a, int to) {
    double dx = nodes[a].x - nodes[to].x, dy = nodes[a].y - nodes[to].y;
    if (sqrt(dx * dx + dy * dy) > 400) return false;
    for (auto &n2a : nodes) for (int n2b : n2a.nb) if (isCrossing(a, to, n2a.id, n2b)) return false;
    return true;
}
string move(int from, int target) {
    if (from == target) return "";
    int best = -1;
    for (int v : nodes[from].nb) if (best < 0 || nodes[v].dist[target] < nodes[best].dist[target]) best = v;
    return "MOVE " + to_string(from) + " " + to_string(best) + " 1";
}
double score(const vector<Tri> &tris, const vector<int> &moveTo) {
    double r = 0; int cnt[50] = {};
    for (int t : moveTo) cnt[t]++;
    for (auto &t : tris) {
        if (t.meCan && cnt[t.c[0]] > 0 && cnt[t.c[1]] > 0 && cnt[t.c[2]] > 0) r++;
        else if (t.owner != 0 && !t.meCan && cnt[t.c[0]] == 0 && cnt[t.c[1]] == 0 && cnt[t.c[2]] == 0) r += 0.5;
    }
    return r;
}

int n;

// Greedy formation: choose houses S to hold so that S plus the houses whose neighbours are all in S cover as many
// triangle corners as possible (sum of covered corners squared per triangle), per walking distance of the units.
// Assigns idle units (targets == -1) to the chosen houses.
// minimum-cost assignment of rows to distinct columns (rows <= cols), cost[r][c]; returns the column of each row
vector<int> hungarian(const vector<vector<int>> &cost) {
    int R = cost.size(), C = R ? cost[0].size() : 0;
    const int INF = 1 << 29;
    vector<int> u(R + 1), v(C + 1), p(C + 1), way(C + 1);
    for (int i = 1; i <= R; i++) {
        p[0] = i;
        int j0 = 0;
        vector<int> minv(C + 1, INF);
        vector<char> used(C + 1, 0);
        do {
            used[j0] = 1;
            int i0 = p[j0], delta = INF, j1 = 0;
            for (int j = 1; j <= C; j++) if (!used[j]) {
                int cur = cost[i0 - 1][j - 1] - u[i0] - v[j];
                if (cur < minv[j]) { minv[j] = cur; way[j] = j0; }
                if (minv[j] < delta) { delta = minv[j]; j1 = j; }
            }
            for (int j = 0; j <= C; j++) if (used[j]) { u[p[j]] += delta; v[j] -= delta; } else minv[j] -= delta;
            j0 = j1;
        } while (p[j0] != 0);
        do { int j1 = way[j0]; p[j0] = p[j1]; j0 = j1; } while (j0);
    }
    vector<int> col(R, -1);
    for (int j = 1; j <= C; j++) if (p[j]) col[p[j] - 1] = j - 1;
    return col;
}

// Target state: which triangles to complete with the units in `cells`, then the best unit for every corner slot.
// Appends one (unit house, slot house) pair per assigned unit to moveFrom / moveTo.
void targetPlan(const vector<Tri> &tris, const vector<int> &cells, vector<int> &moveFrom, vector<int> &moveTo) {
    int N = cells.size();
    if (N == 0) return;
    vector<int> slots(n, 0);  // units planned per house
    vector<char> chosen(tris.size(), 0);
    auto needAt = [&](int h) { return max(1, nodes[h].opp + 1); };
    auto nearest = [&](int h) { int d = 1000; for (int c : cells) d = min(d, nodes[h].dist[c]); return d; };
    vector<char> blocked(n, 0);  // corners of triangles I used and cannot recapture until their corners are empty
    if (TARGET_AVOID) for (auto &t : tris) if (t.owner != 0 && !t.meCan) for (int c : t.c) blocked[c] = 1;
    int budget = N;
    while (budget > 0) {
        int bi = -1, bneed = 0; double bgain = 0;
        for (size_t t = 0; t < tris.size(); t++) {
            if (chosen[t] || tris[t].owner == 0 || !tris[t].meCan) continue;
            int need = 0, tmax = 0;
            bool bad = false;
            for (int c : tris[t].c) { bad |= blocked[c] != 0; if (slots[c] == 0) { need += needAt(c); tmax = max(tmax, nearest(c)); } }
            if (bad) continue;
            if (need > budget || tmax >= 1000) continue;
            double gain = TARGET_METRIC ? 1.0 / (1 + tmax) - 1e-3 * need : 1.0 / ((1 + tmax) * max(0.5, (double)need));
            if (gain > bgain) { bgain = gain; bi = t; bneed = need; }
        }
        if (bi < 0) break;
        chosen[bi] = 1;
        for (int c : tris[bi].c) if (slots[c] == 0) slots[c] = needAt(c);
        budget -= bneed;
    }
    vector<int> slotHouse;
    for (int h = 0; h < n; h++) for (int k = 0; k < slots[h]; k++) slotHouse.push_back(h);
    if (slotHouse.empty()) return;
    vector<vector<int>> cost(slotHouse.size(), vector<int>(N));
    for (size_t r = 0; r < slotHouse.size(); r++) for (int c = 0; c < N; c++) cost[r][c] = min(nodes[slotHouse[r]].dist[cells[c]], 1000);
    vector<int> col = hungarian(cost);
    for (size_t r = 0; r < slotHouse.size(); r++) if (col[r] >= 0) { moveFrom.push_back(cells[col[r]]); moveTo.push_back(slotHouse[r]); }
}

void formation(const vector<Tri> &tris, const vector<int> &cells, vector<int> &targets, const vector<char> &mustLeave) {
    vector<char> inS(n, 0), inO(n, 0);
    vector<int> missing(n);  // neighbours not in S
    for (int v = 0; v < n; v++) missing[v] = nodes[v].nb.size();
    vector<vector<int>> triOf(n);
    vector<int> k(tris.size(), 0);
    vector<char> counts(tris.size(), 0);
    for (size_t t = 0; t < tris.size(); t++) {
        counts[t] = tris[t].owner == 0 || tris[t].meCan;
        for (int c : tris[t].c) triOf[c].push_back(t);
    }
    auto addToO = [&](int v, vector<pair<int, int>> *undo) {
        if (inO[v]) return;
        inO[v] = 1;
        for (int t : triOf[v]) if (counts[t]) { if (undo) undo->push_back({t, k[t]}); k[t]++; }
    };
    auto addToS = [&](int h) {
        inS[h] = 1;
        addToO(h, nullptr);
        for (int w : nodes[h].nb) if (--missing[w] == 0 && !inS[w]) addToO(w, nullptr);
    };
    auto gainOf = [&](int h) {  // coverage gain of adding h to S, without changing state
        double g = 0;
        vector<int> joined;
        if (!inO[h]) joined.push_back(h);
        for (int w : nodes[h].nb) if (!inS[w] && !inO[w] && missing[w] == 1) joined.push_back(w);
        map<int, int> extra;
        for (int v : joined) for (int t : triOf[v]) if (counts[t]) extra[t]++;
        for (auto &e : extra) { int a = k[e.first], b = a + e.second; g += b * b - a * a; }
        return g;
    };
    // houses already targeted by planned moves are held
    for (size_t i = 0; i < targets.size(); i++) if (targets[i] >= 0 && !inS[targets[i]]) addToS(targets[i]);
    vector<int> idle;
    for (size_t i = 0; i < targets.size(); i++) if (targets[i] == -1) idle.push_back(i);
    while (!idle.empty()) {
        int bestH = -1; double bestScore = 0; vector<int> bestUnits;
        for (int h = 0; h < n; h++) {
            if (inS[h] || mustLeave[h] || nodes[h].nb.empty()) continue;
            int need = nodes[h].opp + 1;
            if (need > (int)idle.size()) continue;
            double g = gainOf(h);
            if (g <= 0) continue;
            vector<int> order(idle);
            nth_element(order.begin(), order.begin() + (need - 1), order.end(), [&](int a, int b) { return nodes[h].dist[cells[a]] < nodes[h].dist[cells[b]]; });
            double cost = 0;
            for (int j = 0; j < need; j++) cost += nodes[h].dist[cells[order[j]]];
            if (cost >= 1000) continue;
            double sc = g / (1.0 + cost);
            if (sc > bestScore) { bestScore = sc; bestH = h; bestUnits.assign(order.begin(), order.begin() + need); }
        }
        if (bestH < 0) break;
        addToS(bestH);
        for (int u : bestUnits) { targets[u] = bestH; idle.erase(find(idle.begin(), idle.end(), u)); }
    }
}

void bossInit(istream &cin) {
    cin >> n;
    nodes.resize(n);
    for (int i = 0; i < n; i++) { int id; cin >> id; nodes[id].id = id; cin >> nodes[id].x >> nodes[id].y; }
}
// one turn of the boss-derived logic: parses one turn of input from `cin`, returns the command line ("" at end of input)
string bossTurn(istream &cin, int turn) {
    {
        int s0, s1; if (!(cin >> s0 >> s1)) return "";
        for (auto &nd : nodes) { nd.nb.clear(); nd.my = nd.opp = 0; }
        for (int i = 0; i < n; i++) { int id; cin >> id; cin >> nodes[id].my >> nodes[id].opp; }
        int pc; cin >> pc;
        for (int i = 0; i < pc; i++) { int a, b; cin >> a >> b; nodes[a].nb.push_back(b); nodes[b].nb.push_back(a); }
        int tc; cin >> tc;
        vector<Tri> tris(tc);
        for (auto &t : tris) { int m, o; cin >> t.c[0] >> t.c[1] >> t.c[2] >> t.owner >> m >> o; t.meCan = m; t.oppCan = o; }
        int lc; cin >> lc; for (int i = 0; i < lc; i++) { int a, b; cin >> a >> b; }
        {  // hop distances only when the paths changed (speed; same result)
            vector<int> sig; for (auto &nd : nodes) { sig.push_back(-1); sig.insert(sig.end(), nd.nb.begin(), nd.nb.end()); }
            if (sig != distSig) {
                distSig.swap(sig);
                int q[64];
                for (auto &nd : nodes) {
                    for (int i = 0; i < 50; i++) nd.dist[i] = 1000;
                    int qh = 0, qt = 0; q[qt++] = nd.id; nd.dist[nd.id] = 0;
                    while (qh < qt) { int c = q[qh++]; for (int v : nodes[c].nb) if (nd.dist[v] == 1000) { nd.dist[v] = nd.dist[c] + 1; q[qt++] = v; } }
                }
            }
        }
        vector<int> cells;
        for (auto &nd : nodes) for (int i = 0; i < nd.my; i++) cells.push_back(nd.id);
        vector<int> enemyDist(n, 1000);  // steps from the nearest enemy unit
        for (int e = 0; e < n; e++) if (nodes[e].opp > 0) for (int h = 0; h < n; h++) enemyDist[h] = min(enemyDist[h], nodes[e].dist[h]);
        auto contested = [&](int h) { return enemyDist[h] <= 2; };
        string solution;
        auto neighborsOf = [&](const Tri &t) { vector<int> r; for (int c : t.c) for (int v : nodes[c].nb) r.push_back(v); return r; };
        if ((int)cells.size() > ATK_UNITS || ZONES) {
            // candidate attacks: owned triangle with a unit on every corner, target = adjacent house with enough opponent units
            struct Atk { int ti, target, kill; };
            vector<Atk> cand;
            for (int i = 0; i < tc; i++) {
                if (!(tris[i].owner == 0 && nodes[tris[i].c[0]].my > 0 && nodes[tris[i].c[1]].my > 0 && nodes[tris[i].c[2]].my > 0)) continue;
                int bt = -1;
                for (int v : neighborsOf(tris[i])) if (bt < 0 || nodes[v].opp > nodes[bt].opp) bt = v;
                int thr = (int)cells.size() > ATK_UNITS ? ATK_OPP : 1000;
                if (ZONES && bt >= 0)  // the stack could take a corner of this triangle next turn
                    for (int c : tris[i].c) if (find(nodes[c].nb.begin(), nodes[c].nb.end(), bt) != nodes[c].nb.end() && nodes[bt].opp > nodes[c].my) thr = min(thr, ZONE_ATK);
                if (bt >= 0 && nodes[bt].opp >= thr) cand.push_back({i, bt, nodes[bt].opp});
            }
            sort(cand.begin(), cand.end(), [](const Atk &x, const Atk &y) { return x.kill > y.kill; });
            int used = 0; vector<int> hit, spent(n, 0);
            for (auto &c : cand) {
                if (used >= ATK_MULTI) break;
                if (find(hit.begin(), hit.end(), c.target) != hit.end()) continue;
                bool ok = true;
                for (int h : tris[c.ti].c) if (nodes[h].my - spent[h] < 1) ok = false;
                if (!ok) continue;
                for (int h : tris[c.ti].c) spent[h]++;
                hit.push_back(c.target); used++;
                solution += "ATTACK " + to_string(tris[c.ti].c[0]) + " " + to_string(tris[c.ti].c[1]) + " " + to_string(tris[c.ti].c[2]) + " " + to_string(c.target) + ";";
                tris[c.ti].owner = -1;
            }
            for (int h = 0; h < n; h++) for (int k = 0; k < spent[h]; k++) {
                auto it = find(cells.begin(), cells.end(), h);
                if (it != cells.end()) cells.erase(it);
                nodes[h].my--;
            }
        }
        // guards for contested corners of my triangles, taken out of the capture planning and the random drift
        vector<int> guardFrom, guardTo;
        if (ZONES && ZONE_GUARDS) {
            vector<int> need(n, 0);
            for (auto &t : tris) if (t.owner == 0)
                for (int c : t.c) if (contested(c)) {
                    int threat = nodes[c].opp;
                    for (int w : nodes[c].nb) threat = ZONE_GUARD_SUM ? threat + nodes[w].opp : max(threat, nodes[w].opp);
                    need[c] = max(need[c], threat + 1);
                }
            for (int c = 0; c < n; c++) {
                if (need[c] == 0) continue;
                int avail = count(cells.begin(), cells.end(), c);
                for (int w : nodes[c].nb) avail += count(cells.begin(), cells.end(), w);
                if (avail < need[c]) continue;  // cannot be held: give it up
                int left = need[c];
                vector<int> from = {c};
                for (int w : nodes[c].nb) from.push_back(w);
                for (int f : from) while (left > 0) {
                    auto it = find(cells.begin(), cells.end(), f);
                    if (it == cells.end()) break;
                    cells.erase(it); guardFrom.push_back(f); guardTo.push_back(c); left--;
                }
            }
        }
        int bestCost = 4000;  // 4 x max distance + contested corners (ZONES), lower is better
        vector<int> moveFrom, moveTo;
        if (TARGET) targetPlan(tris, cells, moveFrom, moveTo);
        else if (cells.size() >= 3) {
            for (auto &t : tris) {
                if (!(t.owner != 0 && t.meCan)) continue;
                int perms[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
                for (auto &pm : perms) {
                    vector<int> sources, free_(cells), corners = {t.c[pm[0]], t.c[pm[1]], t.c[pm[2]]};
                    int cur = 0;
                    for (int target : corners) {
                        int idx = 0;
                        for (size_t i = 1; i < free_.size(); i++) if (nodes[target].dist[free_[i]] < nodes[target].dist[free_[idx]]) idx = i;
                        sources.push_back(free_[idx]); free_.erase(free_.begin() + idx);
                        cur = max(cur, nodes[sources.back()].dist[target]);
                    }
                    int key = 4 * cur;
                    if (ZONES && ZONE_PREFER) for (int c : t.c) key += contested(c);
                    if (key < bestCost) { bestCost = key; moveFrom = sources; moveTo = corners; }
                }
            }
        }
        if (GROWTH_MULTI && !TARGET && !moveFrom.empty()) {
            vector<int> freeCells(cells);
            for (int f : moveFrom) { auto it = find(freeCells.begin(), freeCells.end(), f); if (it != freeCells.end()) freeCells.erase(it); }
            vector<char> planned(n, 0);
            for (int c : moveTo) planned[c] = 1;
            while (true) {
                int bestKey = 1 << 30; vector<int> bf, bt;
                for (auto &t : tris) {
                    if (!(t.owner != 0 && t.meCan)) continue;
                    vector<int> need;
                    for (int c : t.c) if (!planned[c]) need.push_back(c);
                    if (need.empty() || need.size() > freeCells.size()) continue;
                    vector<int> fr(freeCells), from;
                    int key = 0;
                    for (int c : need) {  // nearest free unit per missing corner
                        int idx = 0;
                        for (size_t i = 1; i < fr.size(); i++) if (nodes[c].dist[fr[i]] < nodes[c].dist[fr[idx]]) idx = i;
                        key = max(key, nodes[c].dist[fr[idx]]);
                        from.push_back(fr[idx]); fr.erase(fr.begin() + idx);
                    }
                    if (ZONES && ZONE_PREFER) key = 4 * key + (int)need.size();
                    if (key < bestKey && key < 1000) { bestKey = key; bf = from; bt = need; }
                }
                if (bf.empty()) break;
                for (size_t k = 0; k < bf.size(); k++) {
                    moveFrom.push_back(bf[k]); moveTo.push_back(bt[k]); planned[bt[k]] = 1;
                    freeCells.erase(find(freeCells.begin(), freeCells.end(), bf[k]));
                }
            }
        }
        // Mutate
        vector<int> targets(cells.size(), -1);
        for (size_t i = 0; i < moveFrom.size(); i++)
            for (size_t j = 0; j < targets.size(); j++) if (targets[j] == -1 && cells[j] == moveFrom[i]) { targets[j] = moveTo[i]; break; }
        if (GOALS) {
            // demand: units a house still needs (corner of a capturable triangle I don't hold, or enemy-held house)
            vector<int> demand(n, 0);
            vector<char> mustLeave(n, 0);  // corner of a used triangle that my units keep from being recaptured
            for (auto &t : tris) {
                if (t.owner != 0 && t.meCan)
                    for (int c : t.c) if (nodes[c].my <= nodes[c].opp) demand[c] = max(demand[c], nodes[c].opp - nodes[c].my + 1);
                if (t.owner != 0 && !t.meCan) for (int c : t.c) if (nodes[c].my > 0) mustLeave[c] = 1;
            }
            if (GOAL_ENEMY) for (int h = 0; h < n; h++) if (nodes[h].opp > nodes[h].my) demand[h] = max(demand[h], nodes[h].opp - nodes[h].my + 1);
            for (size_t i = 0; i < targets.size(); i++) if (targets[i] >= 0) demand[targets[i]]--;
            if (GOALS == 2) formation(tris, cells, targets, mustLeave);
            for (size_t i = 0; i < targets.size(); i++) {
                if (targets[i] != -1) continue;
                int from = cells[i], goal = -1;
                for (int h = 0; h < n; h++) {
                    if (demand[h] <= 0 || (h == from && mustLeave[from])) continue;
                    if (goal < 0 || nodes[h].dist[from] < nodes[goal].dist[from]) goal = h;
                }
                if (goal >= 0 && nodes[goal].dist[from] < 1000) { targets[i] = goal; demand[goal]--; }
                else if (mustLeave[from]) { auto &nb = nodes[from].nb; targets[i] = nb[rnd(nb.size())]; }
                else targets[i] = from;
            }
        }
        for (size_t i = 0; i < targets.size(); i++) if (targets[i] == -1) {
            auto &nb = nodes[cells[i]].nb;
            targets[i] = WANDER ? nb[rnd(nb.size())] : cells[i];
        }
        double sc = score(tris, targets);
        {  // incremental score(): only triangles at the changed houses (speed; exact, same decisions)
            int cnt[50] = {};
            for (int t : targets) cnt[t]++;
            static thread_local vector<int> triAt[50];
            for (int h = 0; h < 50; h++) triAt[h].clear();
            for (int i = 0; i < (int)tris.size(); i++) for (int c : tris[i].c) triAt[c].push_back(i);
            auto val = [&](const Tri &t) -> double {
                if (t.meCan && cnt[t.c[0]] > 0 && cnt[t.c[1]] > 0 && cnt[t.c[2]] > 0) return 1;
                if (t.owner != 0 && !t.meCan && cnt[t.c[0]] == 0 && cnt[t.c[1]] == 0 && cnt[t.c[2]] == 0) return 0.5;
                return 0;
            };
            int touched[64], nt;
            for (int mut = 0; mut < (mutLimit > 0 ? mutLimit : MUTATIONS) && !targets.empty(); mut++) {
                int idx = rnd(targets.size());
                int backup = targets[idx];
                auto &nb = nodes[cells[idx]].nb;
                int r = rnd(nb.size() + (WANDER ? 0 : 1));
                int nw = r < (int)nb.size() ? nb[r] : cells[idx];
                targets[idx] = nw;
                double ns = sc;
                if (nw != backup) {
                    nt = 0;
                    for (int i : triAt[backup]) touched[nt++] = i;
                    for (int i : triAt[nw]) { bool dup = false; for (int k = 0; k < nt; k++) if (touched[k] == i) dup = true; if (!dup) touched[nt++] = i; }
                    double before = 0, after = 0;
                    for (int k = 0; k < nt; k++) before += val(tris[touched[k]]);
                    cnt[backup]--; cnt[nw]++;
                    for (int k = 0; k < nt; k++) after += val(tris[touched[k]]);
                    ns = sc + (after - before);
                }
                if (WANDER && !(GOALS && GOAL_STRICT) ? ns >= sc : ns > sc) sc = ns;
                else { targets[idx] = backup; if (nw != backup) { cnt[nw]--; cnt[backup]++; } }
            }
        }
        if (SAFE) {
            // where each unit ends this turn; re-route units whose house would have every neighbour held by more opponent units
            auto hopOf = [&](int from, int target) {
                if (from == target) return from;
                int best = -1;
                for (int v : nodes[from].nb) if (best < 0 || nodes[v].dist[target] < nodes[best].dist[target]) best = v;
                return best;
            };
            vector<int> after(n, 0), hop(cells.size());
            for (size_t i = 0; i < cells.size(); i++) { hop[i] = hopOf(cells[i], targets[i]); after[hop[i]]++; }
            auto endangered = [&](int d) {
                if (nodes[d].nb.empty()) return false;
                for (int w : nodes[d].nb) if (!(nodes[w].opp > after[w])) return false;
                return true;
            };
            for (int pass = 0; pass < 2; pass++)
                for (size_t i = 0; i < cells.size(); i++) {
                    if (!endangered(hop[i])) continue;
                    vector<int> alts = {cells[i]};
                    for (int v : nodes[cells[i]].nb) alts.push_back(v);
                    for (int c : alts) {
                        after[hop[i]]--; after[c]++;
                        if (!endangered(c)) { hop[i] = c; targets[i] = c; break; }
                        after[c]--; after[hop[i]]++;
                    }
                }
        }
        for (size_t i = 0; i < cells.size(); i++) solution += (i ? ";" : "") + move(cells[i], targets[i]);
        for (size_t i = 0; i < guardFrom.size(); i++) solution += ";" + move(guardFrom[i], guardTo[i]);
        int unitCount = cells.size();
        // spend the most threatened triangles first, keep SPAWN_MIN_TRIS of the safest ones
        vector<int> owned;
        for (int i = 0; i < tc; i++) if (tris[i].owner == 0) owned.push_back(i);
        auto danger = [&](int ti) { int d = 0; for (int v : neighborsOf(tris[ti])) d += nodes[v].opp; return d; };
        stable_sort(owned.begin(), owned.end(), [&](int a, int b) { return danger(a) > danger(b); });
        int spendable = turn < SPAWN_STOP_TURN ? max(0, (int)owned.size() - SPAWN_MIN_TRIS) : 0;
        for (int k = 0; k < spendable; k++) {
            auto &t = tris[owned[k]];
            if (unitCount++ < SPAWN_CAP) {
                vector<int> corners = {t.c[0], t.c[1], t.c[2]};
                stable_sort(corners.begin(), corners.end(), [&](int a, int b) {
                    int ca = count(targets.begin(), targets.end(), a), cb = count(targets.begin(), targets.end(), b);
                    if (ca != cb) return ca < cb;
                    return nodes[a].nb.size() > nodes[b].nb.size();
                });
                double best = -1e9; int spawn = corners[0], bestNext = 1 << 30;
                for (int c : corners) {
                    targets.push_back(c); double ts = score(tris, targets); targets.pop_back();
                    int next = 0;
                    if (GROWTH_SPAWN) {  // steps to the nearest corner of a triangle I can capture and do not hold
                        next = 1000;
                        for (auto &u : tris) if (u.owner != 0 && u.meCan) for (int x : u.c) if (nodes[x].my <= nodes[x].opp) next = min(next, nodes[x].dist[c]);
                    }
                    if (next < bestNext || (next == bestNext && ts > best)) { bestNext = next; best = ts; spawn = c; }
                }
                int o[2], m = 0; for (int c : t.c) if (c != spawn) o[m++] = c;
                solution += ";SPAWN " + to_string(spawn) + " " + to_string(o[0]) + " " + to_string(o[1]);
                targets.push_back(spawn);
            }
        }
        if (solution.empty()) solution = "WAIT";
        return solution;
    }
}
    void init(istream &in) { bossInit(in); }
    string turn(istream &in, int t) { return bossTurn(in, t); }
};

// commands of the planner for player p of g, as engine tasks (invalid commands are dropped by Game::parse)
inline vector<Game::Task> growthTasks(Game &g, int p, Planner &pl, int turn, bool first) {
    if (first) { istringstream init(g.input(p, true, g.league >= 3)); pl.init(init); }
    istringstream in(g.input(p, false, g.league >= 3));
    string line = pl.turn(in, turn), err;
    vector<Game::Task> ts;
    g.parse(p, line, ts, err);
    return ts;
}
}  // namespace growth
#include <array>
#include <chrono>
#include <iostream>

#define BOT5_KILLS_DEFAULT 1
#define BOT5_DEFENCE_DEFAULT 1
#define BOT5_ENDGAME_DEFAULT 1
namespace bot9 {
static double envd(const char *k, double d) { const char *v = getenv(k); return v ? atof(v) : d; }
struct B9 {
    growth::Planner boss;
    int n = 0, turnNo = 0;
    mt19937 rng{7};
    double speedup = 0;  // > 0: overrides the SPEEDUP environment variable
    long evalLimit = 0;  // > 0: search budget in evaluations instead of time (deterministic)
    long lastEvals = 0;  // evaluations of the last turn's search
    // B: W_BLOCKED per triangle we used before this turn whose corners are still occupied (it cannot reset);
    // W_STACK per unit beyond the first on a house
    double W_BLOCKED = envd("W_BLOCKED", 0), W_STACK = envd("W_STACK", 0), wBlocked = 0;
    vector<char> wasBlocked;
    // C: opponent models the search scores each plan against (bit 1 growth loop, 2 idle),
    // combined as (1 - OPP_WORST) * average + OPP_WORST * worst
    int OPP_MIX = envd("OPP_MIX", 1);
    double OPP_WORST = envd("OPP_WORST", 0);
    // tunables (environment defaults; owners may overwrite them before the first turn)
    int SEARCH = envd("SEARCH", 1);
    int OPP_MODEL = envd("OPP_MODEL", 1);  // 1: opponent plays bot3 logic, 0: opponent stands still
    double BUDGET_MS = envd("BUDGET_MS", 35);
    int CPUCLOCK = 0;
    double W_CONTEST = 0;
    int GROUPS = 0, GROUP_MAX = 4, PATH_FIX = 0;
    double FIRST_MS = 500;
    double nowMs() const { if (CPUCLOCK) { timespec ts; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts); return ts.tv_sec * 1e3 + ts.tv_nsec * 1e-6; }
        return chrono::duration<double, milli>(chrono::steady_clock::now().time_since_epoch()).count(); }
    // local machines are much faster than CodinGame (measured about 7x with the O3 pragma); the simulator sets SPEEDUP=7
    // so that local games get the search work of an online turn
    double SPEEDUP = envd("SPEEDUP", 1);
    // fast turn simulation; FASTCHECK compares it with the engine
    int FAST = envd("FAST", 1), FASTCHECK = envd("FASTCHECK", 0);
    // iterated local search after the first optimum: kick KICK random variables of the best plan, climb again, keep if better
    int ILS = envd("ILS", 1), KICK = envd("KICK", 2);
    #ifndef BOT5_KILLS_DEFAULT
    #define BOT5_KILLS_DEFAULT 0
    #endif
    // KILLS 1: try group moves that surround an enemy stack (every neighbour of it held by more of our units)
    int KILLS = envd("KILLS", BOT5_KILLS_DEFAULT);
    #ifndef BOT5_DEFENCE_DEFAULT
    #define BOT5_DEFENCE_DEFAULT 0
    #endif
    // DEFENCE 1: penalise stacks the opponent can surround next turn (W_THREAT per unit, replaces the W_RISK exposure term)
    // and try escape and reinforcement group moves for them
    int DEFENCE = envd("DEFENCE", BOT5_DEFENCE_DEFAULT);
    double W_THREAT = envd("W_THREAT", 8);
    #ifndef BOT5_EXPAND_DEFAULT
    #define BOT5_EXPAND_DEFAULT 0
    #endif
    // EXPAND 1: for the first EXPAND_TURNS turns, value held houses more (+EXPAND_HOUSE) and my capturable corners more
    // (x EXPAND_CORNER), so units spread out and claim ground early
    int EXPAND = envd("EXPAND", BOT5_EXPAND_DEFAULT), EXPAND_TURNS = envd("EXPAND_TURNS", 40);
    double EXPAND_HOUSE = envd("EXPAND_HOUSE", 4), EXPAND_CORNER = envd("EXPAND_CORNER", 2);
    #ifndef BOT5_ENDGAME_DEFAULT
    #define BOT5_ENDGAME_DEFAULT 0
    #endif
    // ENDGAME 1: over the last ENDGAME_TURNS turns, units (and threats to them) are worth less in proportion to the turns
    // left, since a late unit cannot earn back the triangle income spent on it
    int ENDGAME = envd("ENDGAME", BOT5_ENDGAME_DEFAULT), ENDGAME_TURNS = envd("ENDGAME_TURNS", 30);
    double MARGIN = envd("MARGIN", 2);  // minimum eval gain to deviate from the current plan
    double W_TRI = envd("W_TRI", 10), W_UNIT = envd("W_UNIT", 12), W_HOUSE = envd("W_HOUSE", 2),
                        W_CORNER = envd("W_CORNER", 1.5), W_OPP = envd("W_OPP", 1), W_RISK = envd("W_RISK", 8),
                        W_SCORE = envd("W_SCORE", 1);

    int PATHS = envd("PATHS", 1), PATH_OPTS = envd("PATH_OPTS", 12);  // path commands, max ADD_PATH options per triangle

    Game base;
    vector<pair<int, int>> linkable;  // possible new paths this turn (only listed in leagues with path commands)
    bool pathsOn = false;

    // my units the opponent could surround next turn: every neighbour of their house is opponent-held already, or could get
    // an opponent majority from opponent units one step away (each neighbour checked on its own)
    int threatenedUnits(const int *u0, const int *u1, const uint64_t *nbm, int n) {
        int total = 0;
        for (int h = 0; h < n; h++) {
            if (u0[h] == 0 || !nbm[h]) continue;
            bool all = true;
            for (uint64_t m = nbm[h]; m && all; m &= m - 1) {
                int w = __builtin_ctzll(m);
                if (u1[w] > u0[w]) continue;
                int need = u0[w] - u1[w] + 1, avail = 0;
                for (uint64_t z = nbm[w]; z; z &= z - 1) { int x = __builtin_ctzll(z); if (x != h) avail += u1[x]; }
                if (avail < need) all = false;
            }
            if (all) total += u0[h];
        }
        return total;
    }

    double wHouse, wCorner, wUnit, wThreat;  // this turn's weights (see EXPAND and ENDGAME)

    double evaluate(const Game &g) {
        double v = W_SCORE * (g.score[0] - g.score[1]);
        v += W_TRI * (g.ownedTris(0) - g.ownedTris(1));
        v += wUnit * (g.totalUnits(0) - g.totalUnits(1));
        int own[NODE_COUNT];
        int houses = 0;
        for (int i = 0; i < g.n; i++) {
            own[i] = g.nodeOwner(i);
            if (own[i] == 0) houses++; else if (own[i] == 1) houses--;
            if (g.units[0][i] > 1) v -= W_STACK * (g.units[0][i] - 1);
            if (W_CONTEST != 0 && g.units[0][i] > 0) { int e = g.units[1][i]; for (int w : g.nb[i]) e += g.units[1][w]; if (e > g.units[0][i]) v -= W_CONTEST; }
        }
        v += wHouse * houses;
        if (wBlocked > 0 && g.tri.size() == wasBlocked.size())
            for (size_t i = 0; i < g.tri.size(); i++) if (wasBlocked[i] && g.tri[i].owner == -1 && !g.tri[i].can[0]) v -= wBlocked;
        if (PATH_FIX && wBlocked > 0 && g.tri.size() != wasBlocked.size())
            for (size_t i = 0; i < base.tri.size(); i++) if (wasBlocked[i]) {
                auto &o = base.tri[i];
                for (auto &t : g.tri) if (o.a == t.a && o.b == t.b && o.c == t.c) { if (t.owner == -1 && !t.can[0]) v -= wBlocked; break; }
            }
        for (auto &t : g.tri) {
            int c[3] = {t.a, t.b, t.c};
            if (t.owner != 0 && t.can[0]) { int k = 0; for (int x : c) k += own[x] == 0; v += wCorner * k * k; }
            if (t.owner != 1 && t.can[1]) { int k = 0; for (int x : c) k += own[x] == 1; v -= W_OPP * W_CORNER * k * k; }
        }
        if (DEFENCE) {
            uint64_t nbm[NODE_COUNT];
            for (int v = 0; v < g.n; v++) { nbm[v] = 0; for (int w : g.nb[v]) nbm[v] |= 1ULL << w; }
            return v - wThreat * threatenedUnits(g.units[0], g.units[1], nbm, g.n);
        }
        // my units that one more opponent step could surround: every neighbour already held by the opponent or empty and next to them
        for (int h = 0; h < g.n; h++) {
            if (g.units[0][h] == 0 || g.nb[h].empty()) continue;
            bool exposed = true;
            for (int w : g.nb[h]) {
                if (g.units[1][w] > g.units[0][w]) continue;
                bool reachable = g.units[0][w] == 0 && g.units[1][w] == 0;
                if (reachable) { reachable = false; for (int z : g.nb[w]) if (g.units[1][z] > 0) reachable = true; }
                if (!reachable) { exposed = false; break; }
            }
            if (exposed) v -= W_RISK * g.units[0][h];
        }
        return v;
    }

    // kind 0: unit (opts = destination house), 1: triangle
    // (opts: -1 none, c spawn on c, 1000+t attack t, 20000+100*c+x add path c-x, 30000+100*c+x remove path c-x)
    struct Var { int kind; int house; int tri; vector<int> opts; int cur; };

    vector<Game::Task> build(const vector<Var> &vars) {
        vector<Game::Task> tasks;
        map<pair<int, int>, int> mv;
        for (auto &v : vars) {
            int o = v.opts[v.cur];
            if (v.kind == 0) { if (o != v.house) mv[{v.house, o}]++; continue; }
            if (o == -1) continue;
            auto &t = base.tri[v.tri];
            Game::Task k; k.player = 0;
            if (o < 1000) {
                int others[2], m = 0;
                for (int c : {t.a, t.b, t.c}) if (c != o) others[m++] = c;
                k.type = 2; k.a = o; k.b = others[0]; k.c = others[1];
            } else if (o < 20000) { k.type = 0; k.a = t.a; k.b = t.b; k.c = t.c; k.d = o - 1000; }
            else {
                int from = (o % 10000) / 100, others[2], m = 0;
                for (int c : {t.a, t.b, t.c}) if (c != from) others[m++] = c;
                k.type = o < 30000 ? 3 : 4; k.a = from; k.b = others[0]; k.c = others[1]; k.d = o % 100;
                if (k.type == 3) k.cost = base.dist2(k.a, k.d);
            }
            tasks.push_back(k);
        }
        for (auto &m : mv) { Game::Task k; k.type = 1; k.player = 0; k.a = m.first.first; k.b = m.first.second; k.d = m.second; tasks.push_back(k); }
        return tasks;
    }

    string toCommands(const vector<Game::Task> &tasks) {
        string out;
        for (auto &k : tasks) {
            if (!out.empty()) out += ";";
            if (k.type == 1) out += "MOVE " + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.d);
            else if (k.type == 2) out += "SPAWN " + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.c);
            else if (k.type == 0) out += "ATTACK " + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.c) + " " + to_string(k.d);
            else out += string(k.type == 3 ? "ADD_PATH " : "REMOVE_PATH ") + to_string(k.a) + " " + to_string(k.b) + " " + to_string(k.c) + " " + to_string(k.d);
        }
        return out.empty() ? "WAIT" : out;
    }


    // ---- fast turn simulation for the search: MOVE, SPAWN and ATTACK on a graph that stays fixed during the turn.
    // Same rules as Game::runTasks + finalizeTurn + evaluate (checked with FASTCHECK=1); path commands use the full engine.
    static const int MAXT = 160;
    struct FastStatic {
        int n, T;
        uint64_t nbm[NODE_COUNT];
        signed char hop[NODE_COUNT][NODE_COUNT];  // next house from a toward b (referee rule), -1 if none
        int tc[MAXT][3];
        uint64_t tnb[MAXT];                        // houses adjacent to a corner (attack targets)
        uint64_t tm[MAXT];                         // corner mask of each triangle
        uint64_t all;                              // all houses
        vector<short> idx;                         // sorted corners a*2500+b*50+c -> triangle index
        int triOf(int a, int b, int c) const {
            if (a > b) swap(a, b); if (b > c) swap(b, c); if (a > b) swap(a, b);
            return idx[a * 2500 + b * 50 + c];
        }
    };
    FastStatic FS;
    struct FastState {
        int units[2][NODE_COUNT], rem[2][NODE_COUNT];
        signed char owner[MAXT], init[MAXT];
        bool can[2][MAXT];
        int score[2];
        bool killed;
    };
    FastState FB;  // the current turn's state

    bool fastSetup() {
        const Game &g = base;
        if ((int)g.tri.size() > MAXT) return false;
        FS.n = g.n; FS.T = g.tri.size();
        FS.all = g.n >= 64 ? ~0ULL : (1ULL << g.n) - 1;
        FS.idx.assign(50 * 2500, -1);
        for (int v = 0; v < g.n; v++) { FS.nbm[v] = 0; for (int w : g.nb[v]) FS.nbm[v] |= 1ULL << w; }
        for (int b = 0; b < g.n; b++) {
            auto d = g.bfs(b);
            for (int a = 0; a < g.n; a++) {
                FS.hop[a][b] = -1;
                for (int nx : g.nb[a]) if (d[nx] < d[a]) { FS.hop[a][b] = nx; break; }
            }
        }
        for (int t = 0; t < FS.T; t++) {
            auto &tr = g.tri[t];
            FS.tc[t][0] = tr.a; FS.tc[t][1] = tr.b; FS.tc[t][2] = tr.c;
            FS.tnb[t] = FS.nbm[tr.a] | FS.nbm[tr.b] | FS.nbm[tr.c];
            FS.tm[t] = (1ULL << tr.a) | (1ULL << tr.b) | (1ULL << tr.c);
            int k[3] = {tr.a, tr.b, tr.c}; sort(k, k + 3);
            FS.idx[k[0] * 2500 + k[1] * 50 + k[2]] = t;
            FB.owner[t] = tr.owner; FB.init[t] = tr.initialOwner; FB.can[0][t] = tr.can[0]; FB.can[1][t] = tr.can[1];
        }
        memcpy(FB.units, g.units, sizeof FB.units);
        memcpy(FB.rem, g.rem, sizeof FB.rem);
        FB.score[0] = g.score[0]; FB.score[1] = g.score[1];
        FB.killed = g.killedSurrounded;
        return true;
    }

    struct FTask { int type, player, a, b, c, d, tri; };
    inline bool fCanUse(const FastState &s, int t, int p, int u) {
        return s.owner[t] == p && s.init[t] == p && s.rem[p][FS.tc[t][0]] >= u && s.rem[p][FS.tc[t][1]] >= u && s.rem[p][FS.tc[t][2]] >= u;
    }
    inline bool fStrict(const FastState &s, const FTask &t) {
        if (t.type == 1) return t.a != t.b && s.rem[t.player][t.a] > 0;
        if (t.tri < 0) return false;
        if (t.type == 2) return fCanUse(s, t.tri, t.player, 0);
        return fCanUse(s, t.tri, t.player, 1) && (FS.tnb[t.tri] >> t.d & 1);
    }
    inline void fUse(FastState &s, int t, int u) {
        int p = s.owner[t];
        for (int k = 0; k < 3; k++) { int v = FS.tc[t][k]; int take = min(u, s.units[p][v]); s.units[p][v] -= take; s.rem[p][v] -= take; }
        s.can[p][t] = false; s.owner[t] = -1;
    }
    inline void fApply(FastState &s, const FTask &t) {
        int p = t.player;
        if (t.type == 1) {
            int amount = min(t.d, s.rem[p][t.a]);
            if (amount <= 0) return;
            int nx = FS.hop[t.a][t.b];
            if (nx < 0) return;
            s.units[p][t.a] -= amount; s.rem[p][t.a] -= amount; s.units[p][nx] += amount;
        } else if (t.type == 2) {
            fUse(s, t.tri, 0); s.units[p][t.a]++;
        } else {
            fUse(s, t.tri, 1); s.units[1 - p][t.d] = 0; s.rem[1 - p][t.d] = 0;
        }
    }
    vector<FTask> rKeep, rGroup, rRest, rApply, rLeft, rTasks, allBuf;
    void fRun(FastState &s, const vector<FTask> &tasks0) {
        s.killed = false;  // reset every turn, as in the referee
        vector<FTask> &keep = rKeep, &group = rGroup, &rest = rRest, &toApply = rApply, &leftover = rLeft, &tasks = rTasks;
        tasks.assign(tasks0.begin(), tasks0.end());
        while (true) {
            keep.clear();
            for (auto &t : tasks) if (fStrict(s, t)) keep.push_back(t);
            if (keep.empty()) return;
            int prio = 99;
            for (auto &t : keep) prio = min(prio, t.type);
            group.clear(); rest.clear();
            for (auto &t : keep) (t.type == prio ? group : rest).push_back(t);
            s.killed = false;
            toApply.clear(); leftover.clear();
            for (int p = 0; p < 2; p++) {
                bool stop = false;
                for (auto &t : group) {
                    if (t.player != p) continue;
                    if (stop) { leftover.push_back(t); continue; }
                    if (!fStrict(s, t)) continue;
                    toApply.push_back(t);
                    if (prio == 0) stop = true;
                }
            }
            for (auto &t : toApply) {
                if (prio != 0 && !fStrict(s, t)) continue;
                fApply(s, t);
            }
            tasks.swap(rest);
            tasks.insert(tasks.end(), leftover.begin(), leftover.end());
        }
    }
    // build(vars) as fast tasks, straight into out (same order as build + toFast); false: has path commands
    bool buildFast(const vector<Var> &vars, vector<FTask> &out) {
        out.clear();
        for (auto &v : vars) {
            if (v.kind == 0) continue;
            int o = v.opts[v.cur];
            if (o == -1) continue;
            if (o >= 20000) return false;
            auto &t = base.tri[v.tri];
            if (o < 1000) {
                int others[2], m = 0;
                for (int c : {t.a, t.b, t.c}) if (c != o) others[m++] = c;
                out.push_back(FTask{2, 0, o, others[0], others[1], 0, v.tri});
            } else out.push_back(FTask{0, 0, t.a, t.b, t.c, o - 1000, v.tri});
        }
        int cnt[NODE_COUNT], seen[NODE_COUNT], ns = 0;
        size_t i = 0;
        while (i < vars.size()) {
            if (vars[i].kind != 0) { i++; continue; }
            int h = vars[i].house; ns = 0;
            for (; i < vars.size() && vars[i].kind == 0 && vars[i].house == h; i++) {
                int o = vars[i].opts[vars[i].cur];
                if (o == h) continue;
                int k = 0; while (k < ns && seen[k] != o) k++;
                if (k == ns) { seen[ns] = o; cnt[ns++] = 0; }
                cnt[k]++;
            }
            for (int a = 1; a < ns; a++) for (int b = a; b > 0 && seen[b - 1] > seen[b]; b--) { swap(seen[b - 1], seen[b]); swap(cnt[b - 1], cnt[b]); }
            for (int k = 0; k < ns; k++) out.push_back(FTask{1, 0, h, seen[k], 0, cnt[k], -1});
        }
        return true;
    }
    inline uint64_t advMask(const FastState &s, int i) {
        uint64_t m = 0;
        for (int v = 0; v < FS.n; v++) if (s.units[i][v] > s.units[1 - i][v]) m |= 1ULL << v;
        return m;
    }
    inline int fOwner(const FastState &s, int v, uint64_t a0, uint64_t a1) {
        uint64_t nb = FS.nbm[v];
        if (nb) { if ((nb & ~a0) == 0) return 0; if ((nb & ~a1) == 0) return 1; }
        if (s.units[0][v] > s.units[1][v]) return 0;
        if (s.units[1][v] > s.units[0][v]) return 1;
        return -1;
    }
    // occupancy and advantage masks of both players in one pass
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
        if (W_CONTEST != 0) for (int h = 0; h < FS.n; h++) if (s.units[0][h]) { int e = s.units[1][h]; for (uint64_t m = FS.nbm[h]; m; m &= m - 1) e += s.units[1][__builtin_ctzll(m)]; if (e > s.units[0][h]) v -= W_CONTEST; }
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
    vector<FTask> toFast(const vector<Game::Task> &tasks) {
        vector<FTask> r;
        r.reserve(tasks.size());
        for (auto &t : tasks) {
            FTask f{t.type, t.player, t.a, t.b, t.c, t.d, -1};
            if (t.type == 0 || t.type == 2) f.tri = FS.triOf(t.a, t.b, t.c);
            r.push_back(f);
        }
        return r;
    }

    bool readTurn(istream &cin, string &text, int n) {
        text.clear();
        string line;
        auto take = [&]() { if (!getline(cin, line)) return false; text += line + "\n"; return true; };
        if (!take()) return false;
        for (int i = 0; i < n; i++) take();
        take(); int pc = stoi(line); for (int i = 0; i < pc; i++) take();
        take(); int tc = stoi(line); for (int i = 0; i < tc; i++) take();
        take(); int lc = stoi(line); for (int i = 0; i < lc; i++) take();
        return true;
    }

    void parseState(const string &text) {
        istringstream in(text);
        int n = base.n;
        in >> base.score[0] >> base.score[1];
        for (int i = 0; i < n; i++) { int id; in >> id; in >> base.units[0][id] >> base.units[1][id]; base.nb[id].clear(); }
        memcpy(base.rem, base.units, sizeof base.units);
        int pc; in >> pc;
        for (int i = 0; i < pc; i++) { int a, b; in >> a >> b; base.nb[a].push_back(b); base.nb[b].push_back(a); }
        for (int i = 0; i < n; i++) sort(base.nb[i].begin(), base.nb[i].end());
        int tc; in >> tc;
        base.tri.assign(tc, Tri());
        for (auto &t : base.tri) {
            int o, mc, oc; in >> t.a >> t.b >> t.c >> o >> mc >> oc;
            t.owner = o; t.can[0] = mc; t.can[1] = oc; t.initialOwner = o;
        }
        int lc; in >> lc;
        linkable.assign(lc, {0, 0});
        for (auto &l : linkable) in >> l.first >> l.second;
        if (lc > 0) pathsOn = true;
        base.killedSurrounded = false;
    }

    void init(istream &cin) {
        string line;
        getline(cin, line);
        n = stoi(line);
        string init = line + "\n";
        base.n = n;
        for (int i = 0; i < n; i++) {
            getline(cin, line); init += line + "\n";
            istringstream ls(line); int id; ls >> id; ls >> base.X[id] >> base.Y[id];
        }
        { istringstream in(init); boss.init(in); }
        }
        string turnStep(istream &cin) {
            if (n == 0) init(cin);
            string text;
            if (!readTurn(cin, text, n)) return "";
            int turn = ++turnNo;
            {
            double t0 = nowMs();
            parseState(text);
            bool early = EXPAND && turn <= EXPAND_TURNS;
            wHouse = W_HOUSE + (early ? EXPAND_HOUSE : 0);
            wCorner = W_CORNER * (early ? EXPAND_CORNER : 1);
            double unitScale = ENDGAME ? min(1.0, (201.0 - turn) / ENDGAME_TURNS) : 1.0;
            wUnit = W_UNIT * unitScale;
            wThreat = W_THREAT * unitScale;
            wBlocked = W_BLOCKED * unitScale;
            wasBlocked.assign(base.tri.size(), 0);
            for (size_t i = 0; i < base.tri.size(); i++) wasBlocked[i] = base.tri[i].owner == -1 && !base.tri[i].can[0];
            string mine;
            { istringstream in(text); mine = boss.turn(in, turn); }
            double msMine = (nowMs() - t0);
            if (!SEARCH) return mine;

            // predicted opponent move: the same logic from their side
            vector<Game::Task> oppTasks;
            if (OPP_MODEL) {
                istringstream in(base.input(1, false, false));
                string oppLine = boss.turn(in, turn), err;
                base.parse(1, oppLine, oppTasks, err);
            }
            double msOpp = (nowMs() - t0) - msMine;

            // variables: one per unit, one per usable owned triangle; initialised from the bot3 plan
            vector<Var> vars;
            vector<int> firstVar(n, -1);
            for (int h = 0; h < n; h++) for (int u = 0; u < base.units[0][h]; u++) {
                Var v; v.kind = 0; v.house = h; v.tri = -1; v.opts.push_back(h); v.cur = 0;
                for (int w : base.nb[h]) v.opts.push_back(w);
                if (firstVar[h] < 0) firstVar[h] = vars.size();
                vars.push_back(v);
            }
            map<array<int, 3>, int> triVar;
            for (int ti = 0; ti < (int)base.tri.size(); ti++) {
                auto &t = base.tri[ti];
                if (!base.canUse(t, 0, 0)) continue;
                Var v; v.kind = 1; v.house = -1; v.tri = ti; v.opts.push_back(-1); v.cur = 0;
                for (int c : {t.a, t.b, t.c}) v.opts.push_back(c);
                if (base.canUse(t, 0, 1) && LEAGUE >= 2) {
                    set<int> targets;
                    for (int c : {t.a, t.b, t.c}) for (int w : base.nb[c]) if (base.units[1][w] > 0) targets.insert(w);
                    for (int c : {t.a, t.b, t.c}) if (base.units[1][c] > 0) targets.insert(c);
                    for (int w : targets) v.opts.push_back(1000 + w);
                }
                if (PATHS && pathsOn && base.canUse(t, 0, 1)) {
                    vector<pair<int, int>> adds;  // (length², option), shortest first
                    for (auto &l : linkable) for (int c : {t.a, t.b, t.c}) {
                        int x = l.first == c ? l.second : l.second == c ? l.first : -1;
                        if (x >= 0) adds.push_back({base.dist2(c, x), 20000 + 100 * c + x});
                    }
                    sort(adds.begin(), adds.end());
                    for (int i = 0; i < (int)adds.size() && i < PATH_OPTS; i++) v.opts.push_back(adds[i].second);
                    for (int c : {t.a, t.b, t.c}) for (int w : base.nb[c]) if (!base.triHasNode(t, w)) v.opts.push_back(30000 + 100 * c + w);
                }
                array<int, 3> key = {t.a, t.b, t.c}; sort(key.begin(), key.end());
                triVar[key] = vars.size();
                vars.push_back(v);
            }
            {
                vector<int> nextUnit(firstVar);
                stringstream ss(mine); string cmd;
                while (getline(ss, cmd, ';')) {
                    istringstream cs(cmd); string k; cs >> k;
                    if (k == "MOVE") {
                        int a, b, amt; cs >> a >> b >> amt;
                        for (int r = 0; r < amt && nextUnit[a] >= 0 && nextUnit[a] < (int)vars.size() && vars[nextUnit[a]].kind == 0 && vars[nextUnit[a]].house == a; r++) {
                            auto &v = vars[nextUnit[a]++];
                            for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == b) v.cur = o;
                        }
                    } else if (k == "SPAWN" || k == "ATTACK") {
                        int a, b, c, d = -1; cs >> a >> b >> c; if (k == "ATTACK") cs >> d;
                        array<int, 3> key = {a, b, c}; sort(key.begin(), key.end());
                        if (!triVar.count(key)) continue;
                        auto &v = vars[triVar[key]];
                        int want = k == "SPAWN" ? a : 1000 + d;
                        for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == want) v.cur = o;
                    }
                }
            }

            if (getenv("DEBUGFILE")) {
                static FILE *df = fopen(getenv("DEBUGFILE"), "w");
                int pathOpts = 0, triVars = 0;
                for (auto &v : vars) if (v.kind == 1) { triVars++; for (int o : v.opts) pathOpts += o >= 20000; }
                fprintf(df, "turn %d linkable %zu pathsOn %d triVars %d pathOpts %d\n", turn, linkable.size(), (int)pathsOn, triVars, pathOpts);
                fflush(df);
            }
            int evals = 0;
            bool fastOk = FAST && fastSetup();
            vector<vector<Game::Task>> oppM;
            if (OPP_MIX & 1) oppM.push_back(oppTasks);
            if (OPP_MIX & 2) oppM.push_back({});
            if (oppM.empty()) oppM.push_back(oppTasks);
            vector<vector<FTask>> oppFM;
            for (auto &m : oppM) oppFM.push_back(fastOk ? toFast(m) : vector<FTask>());
            int curM = 0;
            auto slowScore = [&](const vector<Game::Task> &mineTasks) {
                Game g = base;
                vector<Game::Task> tasks = mineTasks;
                tasks.insert(tasks.end(), oppM[curM].begin(), oppM[curM].end());
                g.runTasks(tasks);
                while (g.finalizeTurn()) {}
                return evaluate(g);
            };
            auto score1 = [&]() {
                evals++;
                if (!fastOk || !buildFast(vars, allBuf)) return slowScore(build(vars));
                FastState st = FB;
                allBuf.insert(allBuf.end(), oppFM[curM].begin(), oppFM[curM].end());
                fRun(st, allBuf);
                while (fFinalize(st)) {}
                double v = fEvaluate(st);
                if (FASTCHECK) {
                    double ref = slowScore(build(vars));
                    if (fabs(ref - v) > 1e-6) { static int bad = 0; if (bad++ < 20) cerr << "FASTCHECK mismatch turn " << turn << " fast " << v << " engine " << ref << endl; }
                }
                return v;
            };
            auto score = [&]() {
                if (oppM.size() == 1) { curM = 0; return score1(); }
                double sum = 0, worst = 1e18;
                for (curM = 0; curM < (int)oppM.size(); curM++) { double v = score1(); sum += v; worst = min(worst, v); }
                return (1 - OPP_WORST) * sum / oppM.size() + OPP_WORST * worst;
            };
            double best = score();
            double budget = (turn == 1 ? FIRST_MS : BUDGET_MS) / (speedup > 0 ? speedup : SPEEDUP);
            vector<int> order(vars.size());
            for (size_t i = 0; i < order.size(); i++) order[i] = i;
            bool timeUp = false;
            auto elapsed = [&]() { return (nowMs() - t0); };
            auto over = [&]() { lastEvals = evals; return evalLimit > 0 ? evals >= evalLimit : elapsed() > budget; };
            auto climb = [&](double &cur) {  // first-improvement passes over all variables until no change or time is up
                bool improved = true;
                while (improved && !timeUp) {
                    improved = false;
                    shuffle(order.begin(), order.end(), rng);
                    for (int i : order) {
                        if (over()) { timeUp = true; break; }
                        int keep = vars[i].cur, bestOpt = keep;
                        double bv = cur;
                        for (int o = 0; o < (int)vars[i].opts.size(); o++) {
                            if (o == keep) continue;
                            vars[i].cur = o;
                            double v = score();
                            if (v > bv + MARGIN) { bv = v; bestOpt = o; }
                        }
                        vars[i].cur = bestOpt;
                        if (bestOpt != keep) { cur = bv; improved = true; }
                    }
                }
            };
            climb(best);
            // kill moves: per enemy stack, the unit reassignments that give us the majority on every neighbouring house
            auto genKills = [&]() {
                vector<vector<pair<int, int>>> macros;  // (var, option) assignments
                int after[NODE_COUNT] = {};
                for (auto &v : vars) if (v.kind == 0) after[v.opts[v.cur]]++;
                for (int e = 0; e < n; e++) {
                    if (base.units[1][e] == 0 || base.nb[e].empty()) continue;
                    vector<pair<int, int>> m;
                    vector<char> used(vars.size(), 0);
                    bool ok = true;
                    for (int w : base.nb[e]) {
                        int deficit = base.units[1][w] + 1 - after[w];
                        for (size_t i = 0; i < vars.size() && deficit > 0; i++) {
                            auto &v = vars[i];
                            if (v.kind != 0 || used[i] || v.opts[v.cur] == w) continue;
                            int d = v.opts[v.cur];
                            bool needed = false;  // don't pull a unit off another neighbour of e
                            for (int x : base.nb[e]) needed |= d == x;
                            if (needed) continue;
                            for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == w) { m.push_back({(int)i, o}); used[i] = 1; deficit--; break; }
                        }
                        if (deficit > 0) { ok = false; break; }
                    }
                    if (ok && !m.empty()) macros.push_back(m);
                }
                return macros;
            };
            // defence moves: for my stacks the opponent could surround next turn, step the stack to each neighbouring house,
            // or send other units to a neighbouring house so the opponent cannot take it
            auto genDefence = [&]() {
                vector<vector<pair<int, int>>> macros;
                int after[NODE_COUNT] = {};
                for (auto &v : vars) if (v.kind == 0) after[v.opts[v.cur]]++;
                uint64_t nbm[NODE_COUNT];
                for (int x = 0; x < n; x++) { nbm[x] = 0; for (int w : base.nb[x]) nbm[x] |= 1ULL << w; }
                const int *u1 = base.units[1];
                for (int h = 0; h < n; h++) {
                    if (after[h] == 0 || base.nb[h].empty()) continue;
                    int one[NODE_COUNT] = {};  // threat check for this stack only
                    one[h] = after[h];
                    for (int w : base.nb[h]) one[w] = after[w];
                    if (threatenedUnits(one, u1, nbm, n) == 0) continue;
                    for (int x : base.nb[h]) {  // escape to x
                        vector<pair<int, int>> m;
                        for (size_t i = 0; i < vars.size(); i++) {
                            auto &v = vars[i];
                            if (v.kind != 0 || v.opts[v.cur] != h) continue;
                            int want = v.house == h ? x : v.house;
                            for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == want) { m.push_back({(int)i, o}); break; }
                        }
                        if (!m.empty()) macros.push_back(m);
                    }
                    for (int w : base.nb[h]) {  // reinforce w
                        int avail = 0;
                        for (int z : base.nb[w]) if (z != h) avail += u1[z];
                        int deficit = u1[w] + avail + 1 - after[w];
                        if (deficit <= 0) continue;
                        vector<pair<int, int>> m;
                        for (size_t i = 0; i < vars.size() && deficit > 0; i++) {
                            auto &v = vars[i];
                            int d = v.opts[v.cur];
                            if (v.kind != 0 || d == w || d == h) continue;
                            bool guard = false;
                            for (int x : base.nb[h]) guard |= d == x;
                            if (guard) continue;
                            for (int o = 0; o < (int)v.opts.size(); o++) if (v.opts[o] == w) { m.push_back({(int)i, o}); deficit--; break; }
                        }
                        if (deficit == 0) macros.push_back(m);
                    }
                }
                return macros;
            };
            auto genGroups = [&]() {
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
            auto genMacros = [&]() {
                vector<vector<pair<int, int>>> all;
                if (GROUPS) all = genGroups();
                if (KILLS) { auto k = genKills(); all.insert(all.end(), k.begin(), k.end()); }
                if (DEFENCE) { auto d = genDefence(); all.insert(all.end(), d.begin(), d.end()); }
                return all;
            };
            if (KILLS || DEFENCE || GROUPS) {
                for (auto &m : genMacros()) {
                    if (over()) { timeUp = true; break; }
                    vector<int> saved(vars.size());
                    for (size_t i = 0; i < vars.size(); i++) saved[i] = vars[i].cur;
                    for (auto &a : m) vars[a.first].cur = a.second;
                    double v = score();
                    if (v > best + MARGIN) { best = v; climb(best); }
                    else for (size_t i = 0; i < vars.size(); i++) vars[i].cur = saved[i];
                }
            }
            if (ILS && !vars.empty()) {
                vector<int> bestCur(vars.size());
                for (size_t i = 0; i < vars.size(); i++) bestCur[i] = vars[i].cur;
                while (!timeUp && !over()) {
                    vector<vector<pair<int, int>>> macros;
                    if ((KILLS || DEFENCE || GROUPS) && rng() % 2) macros = genMacros();
                    if (!macros.empty()) for (auto &a : macros[rng() % macros.size()]) vars[a.first].cur = a.second;
                    else for (int k = 0; k < KICK; k++) { auto &v = vars[rng() % vars.size()]; v.cur = rng() % v.opts.size(); }
                    double cur = score();
                    climb(cur);
                    if (cur > best + MARGIN) { best = cur; for (size_t i = 0; i < vars.size(); i++) bestCur[i] = vars[i].cur; }
                    for (size_t i = 0; i < vars.size(); i++) vars[i].cur = bestCur[i];
                }
            }
            return toCommands(build(vars));
            }
            return "";
        }

};
}  // namespace bot9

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
