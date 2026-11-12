// arena: local tournament runner with a live dashboard for TryAngle Catch.
//
// Runs games between many strategies (a strategy = a bot source file + parameter overrides) on all cores, rates them
// (Bradley-Terry, Elo scale), can evolve parameter variants of a base strategy, records replays, follows the ladder,
// and submits a strategy to CodinGame only when "Ship it" is pressed in the dashboard (two-step: prepare, confirm).
//
// Build: arena/build.sh      Run: arena/arena [--port 8787] [--jobs 5] [--speedup 7] [--league 2] [--no-ladder]
// Then open http://127.0.0.1:8787
#include "../sim/engine.h"
#include "../bots/api.h"
#include <dlfcn.h>
#include <arpa/inet.h>
#include <atomic>
#include <climits>
#include <curl/curl.h>
#include <deque>
#include <dirent.h>
#include <memory>
#include <mutex>
#include <netinet/in.h>
#include <regex>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <thread>
extern char **environ;

// ------------------------------------------------------------------------------------------------ utilities
static string ROOT, ADIR, DDIR, BDIR;  // repo root, arena/, arena/data/, arena/build/
static double nowS() { return chrono::duration<double>(chrono::system_clock::now().time_since_epoch()).count(); }
static string readFile(const string &p, bool *ok = nullptr) {
    ifstream f(p, ios::binary);
    if (ok) *ok = (bool)f;
    stringstream ss; ss << f.rdbuf(); return ss.str();
}
static bool writeFile(const string &p, const string &s) {
    string tmp = p + ".tmp" + to_string((long long)hash<thread::id>()(this_thread::get_id()) % 100000);
    { ofstream f(tmp, ios::binary); if (!f) return false; f << s; }
    return rename(tmp.c_str(), p.c_str()) == 0;
}
static void appendFile(const string &p, const string &s) { ofstream f(p, ios::app | ios::binary); f << s; }
static uint64_t fnv(const string &s, uint64_t h = 1469598103934665603ULL) { for (unsigned char c : s) { h ^= c; h *= 1099511628211ULL; } return h; }
static string hexs(uint64_t h) { char b[17]; snprintf(b, sizeof b, "%016llx", (unsigned long long)h); return b; }
static string trim(const string &s) { size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n"); return a == string::npos ? "" : s.substr(a, b - a + 1); }
static vector<string> splitStr(const string &s, char c) { vector<string> r; string cur; for (char ch : s) { if (ch == c) { r.push_back(cur); cur.clear(); } else cur += ch; } r.push_back(cur); return r; }
static string fmtd(double v) { char b[32]; snprintf(b, sizeof b, "%.4g", v); return b; }
static string clean(string s) { for (auto &c : s) if (c == '\t' || c == '\n' || c == '\r') c = ' '; return s; }
static string q(const string &s) {  // JSON string literal
    string o = "\"";
    for (unsigned char c : s) {
        if (c == '"') o += "\\\""; else if (c == '\\') o += "\\\\"; else if (c == '\n') o += "\\n"; else if (c == '\r') o += "\\r";
        else if (c == '\t') o += "\\t"; else if (c < 0x20) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); o += b; } else o += (char)c;
    }
    return o + "\"";
}
static string jnum(double v) { if (!isfinite(v)) return "null"; char b[32]; snprintf(b, sizeof b, "%.6g", v); return b; }
static bool validName(const string &s) {
    if (s.empty() || s.size() > 60) return false;
    for (char c : s) if (!isalnum((unsigned char)c) && c != '_' && c != '-' && c != '.' && c != '~') return false;
    return true;
}
// first value of "key" in a JSON text (enough for the flat fields of the CodinGame responses)
static string jfield(const string &js, const string &key) {
    size_t p = js.find("\"" + key + "\"");
    if (p == string::npos) return "";
    p = js.find(':', p); if (p == string::npos) return "";
    p++; while (p < js.size() && isspace((unsigned char)js[p])) p++;
    if (p < js.size() && js[p] == '"') { size_t e = js.find('"', p + 1); return js.substr(p + 1, e - p - 1); }
    size_t e = p; while (e < js.size() && js[e] != ',' && js[e] != '}' && js[e] != ']' && !isspace((unsigned char)js[e])) e++;
    return js.substr(p, e - p);
}

// run a command (no shell), stdout+stderr to outFile; returns exit status
static int runCmd(const vector<string> &args, const string &outFile) {
    posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, outFile.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    posix_spawn_file_actions_adddup2(&fa, 1, 2);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawnattr_t at; posix_spawnattr_init(&at); posix_spawnattr_setflags(&at, POSIX_SPAWN_CLOEXEC_DEFAULT);
    vector<char *> av; for (auto &a : args) av.push_back((char *)a.c_str()); av.push_back(nullptr);
    pid_t pid; int rc = posix_spawnp(&pid, av[0], &fa, &at, av.data(), environ);
    posix_spawn_file_actions_destroy(&fa); posix_spawnattr_destroy(&at);
    if (rc) return -1;
    int st = 0; waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

// ------------------------------------------------------------------------------------------------ sources
// inline local #include "..." files once each (same as tools/inline.py, without the pragma)
static string inlineSrc(const string &path, set<string> &seen, string &err) {
    char rp[PATH_MAX];
    if (!realpath(path.c_str(), rp)) { err = "missing file " + path; return ""; }
    string p = rp;
    if (seen.count(p)) return "";
    seen.insert(p);
    bool ok; string txt = readFile(p, &ok);
    if (!ok) { err = "cannot read " + p; return ""; }
    string dir = p.substr(0, p.rfind('/')), out, line;
    stringstream in(txt);
    while (getline(in, line)) {
        if (line.find("#include") != string::npos) {
            size_t a = line.find('"');
            size_t b = a == string::npos ? a : line.find('"', a + 1);
            if (a != string::npos && b != string::npos && trim(line).rfind("#include", 0) == 0) { out += inlineSrc(dir + "/" + line.substr(a + 1, b - a - 1), seen, err); continue; }
        }
        if (trim(line) == "#pragma once") continue;
        out += line; out += '\n';
    }
    return out;
}
static string inlineFile(const string &rel, string &err) { set<string> seen; return inlineSrc(ROOT + "/" + rel, seen, err); }

struct Param { string name; double def; bool isInt, mutable_; };
// parameters of a bot: envd("NAME", default) (bot3/bot5 family) and X(NAME, default) (bot_v2 family)
static vector<Param> catalog(const string &src) {
    static const regex defre(R"(^\s*#define\s+([A-Z0-9_]+)\s+(-?[0-9.]+(?:[eE]-?[0-9]+)?)\s*$)");
    static const regex envre(R"re(envd\(\s*"([A-Z0-9_]+)"\s*,\s*([A-Za-z0-9_.\-]+)\s*\))re");
    static const regex xre(R"(X\(\s*([A-Z0-9_]+)\s*,\s*(-?[0-9.]+(?:[eE]-?[0-9]+)?)\s*\))");
    static const set<string> fixed = {"SPEEDUP", "BUDGET_MS", "FIRST_TURN_MS", "WIN_VALUE", "ONLY_BOSS", "FASTCHECK", "LEAGUE", "SEED"};
    map<string, string> defs; vector<Param> out; set<string> seen;
    stringstream in(src); string line;
    while (getline(in, line)) {
        smatch m;
        if (line.find("#define") != string::npos && regex_search(line, m, defre)) { if (!defs.count(m[1])) defs[m[1]] = m[2]; continue; }
        if (line.find("envd(") != string::npos) {
            for (sregex_iterator it(line.begin(), line.end(), envre), e; it != e; ++it) {
                string n = (*it)[1], v = (*it)[2];
                if (seen.count(n)) continue;
                if (!isdigit((unsigned char)v[0]) && v[0] != '-' && v[0] != '.') { if (!defs.count(v)) continue; v = defs[v]; }
                bool isInt = line.find("const int") != string::npos && line.find("double") == string::npos;
                double d = atof(v.c_str());
                seen.insert(n); out.push_back({n, d, isInt, !fixed.count(n) && !(isInt && (d == 0 || d == 1))});
            }
        } else if (line.find("X(") != string::npos) {
            for (sregex_iterator it(line.begin(), line.end(), xre), e; it != e; ++it) {
                string n = (*it)[1], v = (*it)[2];
                if (seen.count(n) || n == "name") continue;
                double d = atof(v.c_str());
                bool isInt = v.find('.') == string::npos && n.rfind("W_", 0) != 0;
                seen.insert(n); out.push_back({n, d, isInt, !fixed.count(n) && !(isInt && (d == 0 || d == 1))});
            }
        }
    }
    return out;
}
static map<string, string> parseParams(const string &s) {
    map<string, string> m;
    stringstream ss(s); string kv;
    while (ss >> kv) { size_t e = kv.find('='); if (e != string::npos && e > 0) m[kv.substr(0, e)] = kv.substr(e + 1); }
    return m;
}
static string joinParams(const map<string, string> &m) { string s; for (auto &kv : m) { if (!s.empty()) s += ' '; s += kv.first + "=" + kv.second; } return s; }

// ------------------------------------------------------------------------------------------------ state
struct Strategy {
    string name, source, params, note, origin;  // origin: "file", "ui", "evo:<base>"
    bool retired = false; double created = 0;
    string srcHash, ver, bin, err; bool ok = false; vector<Param> cat;
    BotBase *(*make)(const ParamGet *) = nullptr;  // plugin bots (bots/api.h): run in-process, ITERS budget
};
using MakeFn = BotBase *(*)(const ParamGet *);
struct Res { long long id; double t; int league; double speedup; uint64_t seed; string n[2], v[2]; int s[2]; string why[2]; int turns; float ms[2]; };
struct Rating { double elo = 1500, se = 0; int g = 0, w = 0, l = 0, d = 0, fw = 0, fl = 0, fd = 0, crashes = 0; double msMax = 0, msSum = 0; };
struct Cfg {
    int jobs = 8; double speedup = 7; int league = 2, iters = 100; bool paused = false; string focus;
    bool evoOn = false; string evoBase; int evoPop = 8, evoMin = 60; double evoSigma = 0.3, evoRate = 0.3;
};
struct Job { long long id; int league; double speedup; uint64_t seed; string n[2], bin[2], ver[2]; vector<string> env[2]; bool smoke = false; MakeFn mk[2] = {nullptr, nullptr}; map<string, string> prm[2]; };
struct WStat { string state = "idle"; long long game = -1; string p[2]; int turn = 0, s[2] = {0, 0}; double since = 0; };
struct Frame { int turn, s[2], tv, ev; vector<int> u[2], own; string cmd[2], err[2]; float ms[2]; };
struct Replay {
    mutex m; long long id; string p[2]; uint64_t seed; int league; double speedup; bool done = false, smoke = false;
    int n = 0, s[2] = {0, 0}, turns = 0; string why[2]; vector<int> X, Y;
    vector<vector<pair<int, int>>> edgeSets; vector<vector<array<int, 3>>> triSets; vector<Frame> fr;
};
struct Ladder { string raw, err; double fetched = 0; int bw = 0, bt = 0; double battlesFetched = 0; string battlesFor; };
struct ShipPrep { string token, name, code, params, bin; double t; int league; };

static mutex M;  // guards everything below
static vector<shared_ptr<Strategy>> strategies;
static vector<Res> results;
static Cfg cfg;
static deque<Job> jobQueue;
static map<string, int> inflight;
static map<pair<string, string>, int> inflightPair;
static vector<WStat> wstats(16);
static deque<pair<double, string>> events;
static deque<double> finishTimes;
static long long nextGameId = 1;
static map<long long, shared_ptr<Replay>> replays;
static deque<long long> replayOrder;
static map<string, Rating> ratings;
static map<pair<string, string>, array<int, 3>> pairStats;  // (a,b) -> wins of a, losses of a, draws
static deque<pair<double, map<string, double>>> history;
static int ratedGames = 0, hiddenGames = 0;
static Ladder ladder;
static map<string, ShipPrep> shipPreps;
static vector<string> ships;  // tsv lines
static vector<string> cgHist;  // cg_history.tsv lines (every ladder poll)
static vector<string> eloHist;  // elo_history.tsv lines: time, name, ver, elo, se, games (top 5, >= 30 games, every 5 min)
static double startedAt = nowS();
static atomic<bool> quitting{false};
static mt19937_64 grng(random_device{}());

static void event(const string &msg) {  // caller holds M
    events.emplace_back(nowS(), msg);
    while (events.size() > 300) events.pop_front();
    time_t t = time(nullptr); char b[32]; strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S", localtime(&t));
    appendFile(DDIR + "/events.log", string(b) + " " + msg + "\n");
    fprintf(stderr, "%s %s\n", b, msg.c_str());
}
static shared_ptr<Strategy> findS(const string &n) { for (auto &s : strategies) if (s->name == n) return s; return nullptr; }

static void saveStrategies() {  // caller holds M
    string o = "# name\tsource\tparams\tnote\tretired\torigin\tcreated\n";
    for (auto &s : strategies) o += s->name + "\t" + s->source + "\t" + s->params + "\t" + clean(s->note) + "\t" + (s->retired ? "1" : "0") + "\t" + s->origin + "\t" + to_string((long long)s->created) + "\n";
    writeFile(DDIR + "/strategies.tsv", o);
}
static void saveCfg() {  // caller holds M
    stringstream o;
    o << "jobs=" << cfg.jobs << "\nspeedup=" << cfg.speedup << "\nleague=" << cfg.league << "\niters=" << cfg.iters << "\npaused=" << cfg.paused << "\nfocus=" << cfg.focus
      << "\nevoOn=" << cfg.evoOn << "\nevoBase=" << cfg.evoBase << "\nevoPop=" << cfg.evoPop << "\nevoMin=" << cfg.evoMin << "\nevoSigma=" << cfg.evoSigma
      << "\nevoRate=" << cfg.evoRate << "\n";
    writeFile(DDIR + "/config.txt", o.str());
}
static void applyCfgKV(const string &k, const string &v) {
    if (k == "jobs") cfg.jobs = max(0, min(16, atoi(v.c_str())));
    else if (k == "speedup") cfg.speedup = max(0.25, min(100.0, atof(v.c_str())));
    else if (k == "league") cfg.league = max(1, min(3, atoi(v.c_str())));
    else if (k == "iters") cfg.iters = max(0, min(100000, atoi(v.c_str())));  // 0: wall time (budget / speedup)
    else if (k == "paused") {
        cfg.paused = v == "1" || v == "true";
        // arena/data/PAUSED: batch/batch, tools/flag_search.py and tools/top_games.py wait while it exists
        if (cfg.paused) writeFile(DDIR + "/PAUSED", "paused from the arena dashboard\n"); else unlink((DDIR + "/PAUSED").c_str());
    }
    else if (k == "focus") cfg.focus = v;
    else if (k == "evoOn") cfg.evoOn = v == "1" || v == "true";
    else if (k == "evoBase") cfg.evoBase = v;
    else if (k == "evoPop") cfg.evoPop = max(2, min(100, atoi(v.c_str())));
    else if (k == "evoMin") cfg.evoMin = max(10, min(2000, atoi(v.c_str())));
    else if (k == "evoSigma") cfg.evoSigma = max(0.02, min(2.0, atof(v.c_str())));
    else if (k == "evoRate") cfg.evoRate = max(0.05, min(1.0, atof(v.c_str())));
}
static string resLine(const Res &r) {
    stringstream o;
    o << r.id << "\t" << (long long)r.t << "\t" << r.league << "\t" << r.speedup << "\t" << r.seed << "\t" << r.n[0] << "\t" << r.v[0] << "\t" << r.n[1] << "\t"
      << r.v[1] << "\t" << r.s[0] << "\t" << r.s[1] << "\t" << clean(r.why[0]) << "\t" << clean(r.why[1]) << "\t" << r.turns << "\t" << fmtd(r.ms[0]) << "\t" << fmtd(r.ms[1]) << "\n";
    return o.str();
}
static void loadAll() {
    // strategies: runtime state first, then arena/strategies.txt (hand-written list; adds new names, updates source/params/note)
    {
        stringstream in(readFile(DDIR + "/strategies.tsv")); string line;
        while (getline(in, line)) {
            if (line.empty() || line[0] == '#') continue;
            auto c = splitStr(line, '\t'); if (c.size() < 7) continue;
            auto s = make_shared<Strategy>();
            s->name = c[0]; s->source = c[1]; s->params = c[2]; s->note = c[3]; s->retired = c[4] == "1"; s->origin = c[5]; s->created = atof(c[6].c_str());
            if (validName(s->name) && !findS(s->name)) strategies.push_back(s);
        }
    }
    {
        stringstream in(readFile(ADIR + "/strategies.txt")); string line;
        while (getline(in, line)) {
            if (trim(line).empty() || trim(line)[0] == '#') continue;
            auto c = splitStr(line, '|'); if (c.size() < 2) continue;
            string name = trim(c[0]), src = trim(c[1]), params = c.size() > 2 ? joinParams(parseParams(c[2])) : "", note = c.size() > 3 ? trim(c[3]) : "";
            if (!validName(name)) { fprintf(stderr, "strategies.txt: bad name %s\n", name.c_str()); continue; }
            auto s = findS(name);
            if (!s) { s = make_shared<Strategy>(); s->name = name; s->origin = "file"; s->created = nowS(); strategies.push_back(s); }
            s->source = src; s->params = params; s->note = note;
        }
    }
    saveStrategies();
    {
        stringstream in(readFile(DDIR + "/config.txt")); string line;
        while (getline(in, line)) { size_t e = line.find('='); if (e != string::npos) applyCfgKV(line.substr(0, e), line.substr(e + 1)); }
    }
    {
        stringstream in(readFile(DDIR + "/results.tsv")); string line;
        while (getline(in, line)) {
            auto c = splitStr(line, '\t'); if (c.size() < 16) continue;
            Res r; r.id = atoll(c[0].c_str()); r.t = atof(c[1].c_str()); r.league = atoi(c[2].c_str()); r.speedup = atof(c[3].c_str()); r.seed = strtoull(c[4].c_str(), nullptr, 10);
            r.n[0] = c[5]; r.v[0] = c[6]; r.n[1] = c[7]; r.v[1] = c[8]; r.s[0] = atoi(c[9].c_str()); r.s[1] = atoi(c[10].c_str()); r.why[0] = c[11]; r.why[1] = c[12];
            r.turns = atoi(c[13].c_str()); r.ms[0] = atof(c[14].c_str()); r.ms[1] = atof(c[15].c_str());
            results.push_back(r); nextGameId = max(nextGameId, r.id + 1);
        }
    }
    {
        stringstream in(readFile(DDIR + "/ships.tsv")); string line;
        while (getline(in, line)) if (!line.empty()) ships.push_back(line);
    }
    {
        stringstream in(readFile(DDIR + "/elo_history.tsv")); string line;
        while (getline(in, line)) if (!line.empty()) eloHist.push_back(line);
    }
    {
        stringstream in(readFile(DDIR + "/cg_history.tsv")); string line;
        while (getline(in, line)) if (!line.empty()) cgHist.push_back(line);
    }
}

// ------------------------------------------------------------------------------------------------ building
static mutex buildMu;
static set<string> building;
// make sure the strategy's current source is compiled; updates srcHash/ver/bin/ok/err/cat
struct InlineCache { mutex m; map<string, pair<string, string>> c; };  // source -> (inlined, error), per refresh pass
static void refreshStrategy(shared_ptr<Strategy> s, InlineCache *cache = nullptr) {
    string source, params;
    { lock_guard<mutex> l(M); source = s->source; params = s->params; }
    string err, src;
    if (cache) {
        unique_lock<mutex> cl(cache->m);
        auto it = cache->c.find(source);
        if (it != cache->c.end()) { src = it->second.first; err = it->second.second; }
        else { cl.unlock(); src = inlineFile(source, err); cl.lock(); cache->c[source] = {src, err}; }
    } else src = inlineFile(source, err);
    string srcHash = err.empty() ? hexs(fnv(src)) : "";
    bool plugin = src.find("BOT_MAIN(") != string::npos;
    int iters; { lock_guard<mutex> l(M); iters = cfg.iters; }
    string ver = hexs(fnv(srcHash + "|" + joinParams(parseParams(params)) + (plugin ? "|iters=" + to_string(iters) : ""))).substr(0, 12);
    {
        lock_guard<mutex> l(M);
        if (!err.empty()) { if (s->ok || s->err != err) event("strategy " + s->name + ": " + err); s->ok = false; s->err = err; return; }
        if (s->srcHash == srcHash && (s->ok || !s->err.empty())) { s->ver = ver; return; }  // built, or this source already failed to compile
    }
    string bin = BDIR + "/" + srcHash + (plugin ? ".dylib" : "");
    {
        unique_lock<mutex> bl(buildMu);
        while (building.count(srcHash)) { bl.unlock(); this_thread::sleep_for(chrono::milliseconds(200)); bl.lock(); }
        building.insert(srcHash);
    }
    bool good = access(bin.c_str(), X_OK) == 0;
    string log;
    if (!good) {
        { lock_guard<mutex> l(M); event("compiling " + s->name + " (" + source + ")"); }
        string cpp = bin + ".cpp", tmp = bin + ".tmp";
        writeFile(cpp, src);
        vector<string> cmd = {"c++", "-std=c++17", "-O2", "-w", "-o", tmp, cpp};
        if (plugin) { cmd.insert(cmd.begin() + 3, {"-shared", "-fPIC", "-DPLUGIN"}); }
        int rc = runCmd(cmd, bin + ".log");
        good = rc == 0 && rename(tmp.c_str(), bin.c_str()) == 0;
        if (!good) log = readFile(bin + ".log").substr(0, 2000);
    }
    { lock_guard<mutex> bl(buildMu); building.erase(srcHash); }
    MakeFn mk = nullptr;
    if (good && plugin) {  // each source version is its own file, so old and new versions can be loaded side by side
        void *h = dlopen(bin.c_str(), RTLD_NOW | RTLD_LOCAL);
        mk = h ? (MakeFn)dlsym(h, "arena_make_bot") : nullptr;
        if (!mk) { good = false; log = string("dlopen failed: ") + (h ? "no arena_make_bot" : dlerror()); }
    }
    auto cat = catalog(src);
    lock_guard<mutex> l(M);
    bool changed = !s->srcHash.empty() && s->srcHash != srcHash;
    s->srcHash = srcHash; s->ver = ver; s->bin = bin; s->ok = good; s->err = good ? "" : "compile failed: " + log; s->cat = cat; s->make = mk;
    if (!good) event("strategy " + s->name + ": compile failed");
    else if (changed) event("strategy " + s->name + ": source changed, rebuilt (new version " + ver + ", old results no longer rated)");
}
static void refreshAll() {
    vector<shared_ptr<Strategy>> list;
    { lock_guard<mutex> l(M); list = strategies; }
    vector<thread> th; atomic<size_t> idx{0}; InlineCache cache;
    int nt = min<int>(8, list.size());
    for (int t = 0; t < nt; t++) th.emplace_back([&] { size_t i; while ((i = idx++) < list.size()) refreshStrategy(list[i], &cache); });
    for (auto &t : th) t.join();
}

// ------------------------------------------------------------------------------------------------ bot processes
struct Proc {
    pid_t pid = -1; int in = -1, out = -1, err = -1; string ob, eb;
    bool start(const string &bin, const vector<string> &env) {
        int a[2], b[2], c[2];
        if (pipe(a)) return false;
        if (pipe(b)) { close(a[0]); close(a[1]); return false; }
        if (pipe(c)) { close(a[0]); close(a[1]); close(b[0]); close(b[1]); return false; }
        posix_spawn_file_actions_t fa; posix_spawn_file_actions_init(&fa);
        posix_spawn_file_actions_adddup2(&fa, a[0], 0); posix_spawn_file_actions_adddup2(&fa, b[1], 1); posix_spawn_file_actions_adddup2(&fa, c[1], 2);
        posix_spawnattr_t at; posix_spawnattr_init(&at); posix_spawnattr_setflags(&at, POSIX_SPAWN_CLOEXEC_DEFAULT);
        vector<char *> av{(char *)bin.c_str(), nullptr}, ev;
        for (auto &e : env) ev.push_back((char *)e.c_str());
        ev.push_back(nullptr);
        int rc = posix_spawn(&pid, bin.c_str(), &fa, &at, av.data(), ev.data());
        posix_spawn_file_actions_destroy(&fa); posix_spawnattr_destroy(&at);
        close(a[0]); close(b[1]); close(c[1]);
        in = a[1]; out = b[0]; err = c[0];
        fcntl(err, F_SETFL, O_NONBLOCK);
        if (rc) { pid = -1; stop(); return false; }
        return true;
    }
    void send(const string &s) { size_t off = 0; while (off < s.size()) { ssize_t w = write(in, s.data() + off, s.size() - off); if (w <= 0) break; off += w; } }
    void readErr() {
        if (err < 0) return;
        char buf[4096]; ssize_t n;
        while ((n = read(err, buf, sizeof buf)) > 0) if (eb.size() < 4000) eb.append(buf, min<size_t>(n, 4000 - eb.size()));
        if (n == 0) { close(err); err = -1; }  // stderr closed: stop polling it
    }
    bool readLine(string &line, int timeoutMs) {
        auto st = chrono::steady_clock::now();
        while (true) {
            size_t p = ob.find('\n');
            if (p != string::npos) { line = ob.substr(0, p); ob.erase(0, p + 1); if (!line.empty() && line.back() == '\r') line.pop_back(); return true; }
            int el = chrono::duration_cast<chrono::milliseconds>(chrono::steady_clock::now() - st).count();
            if (el >= timeoutMs) return false;
            pollfd pf[2] = {{out, POLLIN, 0}, {err, POLLIN, 0}};
            if (poll(pf, 2, timeoutMs - el) <= 0) return false;
            if (pf[1].revents) readErr();
            if (pf[0].revents & (POLLIN | POLLHUP)) {
                char buf[4096]; ssize_t n = read(out, buf, sizeof buf);
                if (n <= 0) return false;
                ob.append(buf, n);
            }
        }
    }
    string takeErr() { readErr(); string s = eb; eb.clear(); return s; }
    void stop() {
        for (int *f : {&in, &out, &err}) if (*f >= 0) { close(*f); *f = -1; }
        if (pid > 0) { kill(pid, SIGKILL); waitpid(pid, nullptr, 0); pid = -1; }
    }
    ~Proc() { stop(); }
};

static vector<string> botEnv(const string &params, double speedup, int league) {
    auto pm = parseParams(params);
    pm["SPEEDUP"] = fmtd(speedup); pm["LEAGUE"] = to_string(league);
    vector<string> env;
    for (char **e = environ; *e; e++) { string s = *e; size_t q = s.find('='); if (q != string::npos && pm.count(s.substr(0, q))) continue; env.push_back(s); }
    for (auto &kv : pm) env.push_back(kv.first + "=" + kv.second);
    return env;
}

// ------------------------------------------------------------------------------------------------ playing
static void snapshotGeometry(const Game &g, Replay &rp) {  // caller holds rp.m
    vector<pair<int, int>> e; for (int i = 0; i < g.n; i++) for (int j : g.nb[i]) if (j > i) e.emplace_back(i, j);
    vector<array<int, 3>> t; for (auto &x : g.tri) t.push_back({x.a, x.b, x.c});
    if (rp.edgeSets.empty() || rp.edgeSets.back() != e) rp.edgeSets.push_back(e);
    if (rp.triSets.empty() || rp.triSets.back() != t) rp.triSets.push_back(t);
}
static void recordFrame(const Game &g, Replay &rp, int turn, const string *cmd, const string *err, const float *ms) {
    lock_guard<mutex> l(rp.m);
    snapshotGeometry(g, rp);
    Frame f; f.turn = turn; f.s[0] = g.score[0]; f.s[1] = g.score[1]; f.tv = rp.triSets.size() - 1; f.ev = rp.edgeSets.size() - 1;
    for (int p = 0; p < 2; p++) { f.u[p].assign(g.units[p], g.units[p] + g.n); f.cmd[p] = cmd ? cmd[p] : ""; f.err[p] = err ? err[p] : ""; f.ms[p] = ms ? ms[p] : 0; }
    for (auto &t : g.tri) f.own.push_back(t.owner);
    rp.fr.push_back(move(f));
}

// plays one game; the loop is the one of sim/sim.cpp (replay-verified against online games)
static void playGame(const Job &j, Replay &rp, int wid) {
    Game g; g.league = j.league;
    { mt19937_64 rng(j.seed); g.generate(rng); }
    { lock_guard<mutex> l(rp.m); rp.n = g.n; rp.X.assign(g.X, g.X + g.n); rp.Y.assign(g.Y, g.Y + g.n); }
    Proc bots[2];
    unique_ptr<BotBase> plug[2];
    bool dead[2] = {false, false}; string why[2];
    for (int p = 0; p < 2; p++) {
        if (j.mk[p]) {
            const map<string, string> &m = j.prm[p];
            ParamGet get = [&m](const char *k) -> const char * { auto it = m.find(k); return it == m.end() ? nullptr : it->second.c_str(); };
            plug[p].reset(j.mk[p](&get));
        } else if (!bots[p].start(j.bin[p], j.env[p])) { dead[p] = true; why[p] = "could not start"; }
    }
    int turn;
    for (turn = 1; turn <= 200 && !dead[0] && !dead[1] && !quitting; turn++) {
        while (g.finalizeTurn()) {}
        for (int p = 0; p < 2; p++) {
            int o = 1 - p;
            if (g.totalUnits(p) == 0 && g.ownedTris(p) == 0) { dead[p] = true; why[p] = "no units or triangles"; continue; }
            if (g.totalUnits(p) == 1 && g.ownedTris(p) == 0 && g.score[p] < g.score[o]) { dead[p] = true; why[p] = "can't score any more points"; continue; }
            if (g.ownedTris(o) >= g.tri.size() * 0.8) { dead[p] = true; why[p] = "dominated"; continue; }
        }
        if (dead[0] || dead[1]) break;
        string in[2];
        for (int p = 0; p < 2; p++) { in[p] = g.input(p, turn == 1, g.league >= 3); if (!plug[p]) bots[p].send(in[p]); }
        vector<Game::Task> tasks;
        string line[2], errs[2]; float ms[2] = {0, 0};
        for (int p = 0; p < 2; p++) {
            auto st = chrono::steady_clock::now();
            bool ok;
            if (plug[p]) { istringstream is(in[p]); line[p] = plug[p]->turn(is); ok = !line[p].empty(); }
            else ok = bots[p].readLine(line[p], turn == 1 ? 3000 : 1000);
            ms[p] = chrono::duration<double, milli>(chrono::steady_clock::now() - st).count();
            if (!plug[p]) errs[p] = bots[p].takeErr();
            if (!ok) { dead[p] = true; why[p] = "timeout/crash"; continue; }
            string e;
            if (!g.parse(p, line[p], tasks, e)) { dead[p] = true; why[p] = e; }
        }
        recordFrame(g, rp, turn, line, errs, ms);
        if (wid >= 0) { lock_guard<mutex> l(M); auto &w = wstats[wid]; w.turn = turn; w.s[0] = g.score[0]; w.s[1] = g.score[1]; }
        if (dead[0] || dead[1]) break;
        g.runTasks(tasks);
    }
    // no final finalizeTurn: final scores as in sim/sim (replay-verified against online games)
    recordFrame(g, rp, min(turn, 200), nullptr, nullptr, nullptr);
    lock_guard<mutex> l(rp.m);
    for (int p = 0; p < 2; p++) { rp.s[p] = dead[p] ? -1 : g.score[p]; rp.why[p] = why[p]; }
    rp.turns = min(turn, 200); rp.done = true;
}
static shared_ptr<Replay> newReplay(const Job &j) {  // caller holds M
    auto rp = make_shared<Replay>();
    rp->id = j.id; rp->p[0] = j.n[0]; rp->p[1] = j.n[1]; rp->seed = j.seed; rp->league = j.league; rp->speedup = j.speedup; rp->smoke = j.smoke;
    replays[j.id] = rp; replayOrder.push_back(j.id);
    while (replayOrder.size() > 400) { replays.erase(replayOrder.front()); replayOrder.pop_front(); }
    return rp;
}

// ------------------------------------------------------------------------------------------------ scheduling
static bool makeJob(shared_ptr<Strategy> a, shared_ptr<Strategy> b, uint64_t seed, Job &j) {  // caller holds M
    j.id = nextGameId++; j.league = cfg.league; j.speedup = cfg.speedup; j.seed = seed;
    shared_ptr<Strategy> s[2] = {a, b};
    for (int p = 0; p < 2; p++) {
        j.n[p] = s[p]->name; j.bin[p] = s[p]->bin; j.ver[p] = s[p]->ver; j.mk[p] = s[p]->make;
        if (j.mk[p]) { j.prm[p] = parseParams(s[p]->params); if (!j.prm[p].count("ITERS")) j.prm[p]["ITERS"] = to_string(cfg.iters); j.prm[p]["LEAGUE"] = to_string(cfg.league); j.prm[p]["SPEEDUP"] = fmtd(cfg.speedup); }
        else j.env[p] = botEnv(s[p]->params, cfg.speedup, cfg.league);
    }
    return true;
}
static int pairGames(const string &a, const string &b) {
    auto it = pairStats.find({a, b}); int n = it == pairStats.end() ? 0 : it->second[0] + it->second[1] + it->second[2];
    auto jt = inflightPair.find({min(a, b), max(a, b)}); return n + (jt == inflightPair.end() ? 0 : jt->second);
}
static void refillQueue() {  // caller holds M: one map, both seats
    vector<shared_ptr<Strategy>> act;
    for (auto &s : strategies) if (s->ok && !s->retired) act.push_back(s);
    if (act.size() < 2) return;
    uniform_real_distribution<double> U(0, 1);
    auto games = [&](const string &n) { auto it = ratings.find(n); return (it == ratings.end() ? 0 : it->second.g) + inflight[n]; };
    shared_ptr<Strategy> a;
    auto f = findS(cfg.focus);
    if (f && f->ok && !f->retired && U(grng) < 0.7) a = f;
    else { double best = 1e18; for (auto &s : act) { double v = games(s->name) * (0.8 + 0.4 * U(grng)) + U(grng); if (v < best) { best = v; a = s; } } }
    shared_ptr<Strategy> b; double best = 1e18;
    for (auto &s : act) if (s != a) { double v = pairGames(a->name, s->name) * (0.7 + 0.6 * U(grng)) + 2 * U(grng); if (v < best) { best = v; b = s; } }
    if (!b) return;
    uint64_t seed = grng() >> 1;
    Job j1, j2; makeJob(a, b, seed, j1); makeJob(b, a, seed, j2);
    jobQueue.push_back(j1); jobQueue.push_back(j2);
    inflight[a->name] += 2; inflight[b->name] += 2; inflightPair[{min(a->name, b->name), max(a->name, b->name)}] += 2;
}
static void clearQueue() {  // caller holds M
    for (auto &j : jobQueue) { for (int p = 0; p < 2; p++) inflight[j.n[p]]--; inflightPair[{min(j.n[0], j.n[1]), max(j.n[0], j.n[1])}]--; }
    jobQueue.clear();
}
static void finishJob(const Job &j, Replay &rp) {  // caller holds M
    Res r; r.id = j.id; r.t = nowS(); r.league = j.league; r.speedup = j.speedup; r.seed = j.seed; r.turns = rp.turns;
    for (int p = 0; p < 2; p++) {
        r.n[p] = j.n[p]; r.v[p] = j.ver[p]; r.s[p] = rp.s[p]; r.why[p] = rp.why[p]; r.ms[p] = 0;
        for (auto &f : rp.fr) if (f.turn > 1) r.ms[p] = max(r.ms[p], f.ms[p]);
    }
    results.push_back(r);
    appendFile(DDIR + "/results.tsv", resLine(r));
    for (int p = 0; p < 2; p++) inflight[j.n[p]]--;
    inflightPair[{min(j.n[0], j.n[1]), max(j.n[0], j.n[1])}]--;
    finishTimes.push_back(r.t);
    while (!finishTimes.empty() && finishTimes.front() < r.t - 600) finishTimes.pop_front();
}
static void worker(int wid) {
    while (!quitting) {
        Job j; shared_ptr<Replay> rp;
        {
            lock_guard<mutex> l(M);
            if (cfg.paused || wid >= cfg.jobs) { wstats[wid] = WStat(); wstats[wid].state = wid >= cfg.jobs ? "off" : "paused"; }
            else {
                if (jobQueue.empty()) refillQueue();
                if (!jobQueue.empty()) {
                    j = jobQueue.front(); jobQueue.pop_front();
                    rp = newReplay(j);
                    auto &w = wstats[wid]; w.state = "playing"; w.game = j.id; w.p[0] = j.n[0]; w.p[1] = j.n[1]; w.turn = 0; w.s[0] = w.s[1] = 0; w.since = nowS();
                } else wstats[wid].state = "idle";
            }
        }
        if (!rp) { this_thread::sleep_for(chrono::milliseconds(250)); continue; }
        playGame(j, *rp, wid);
        lock_guard<mutex> l(M);
        finishJob(j, *rp);
        wstats[wid].state = "idle";
    }
}

// ------------------------------------------------------------------------------------------------ ratings + evolution
static void recomputeRatings() {
    vector<string> names; map<string, string> curVer; string focus; int league; double speedup;
    {
        lock_guard<mutex> l(M);
        for (auto &s : strategies) if (s->ok) { names.push_back(s->name); curVer[s->name] = s->ver; }
        focus = cfg.focus; league = cfg.league; speedup = cfg.speedup;
    }
    int k = names.size();
    map<string, int> idx; for (int i = 0; i < k; i++) idx[names[i]] = i;
    vector<vector<double>> N(k, vector<double>(k, 0)); vector<double> W(k, 0);
    map<string, Rating> R; map<pair<string, string>, array<int, 3>> P;
    int rated = 0, hidden = 0;
    {
        lock_guard<mutex> l(M);
        for (auto &r : results) {
            auto a = idx.find(r.n[0]), b = idx.find(r.n[1]);
            if (a == idx.end() || b == idx.end() || r.league != league || fabs(r.speedup - speedup) > 1e-9 || r.v[0] != curVer[r.n[0]] || r.v[1] != curVer[r.n[1]]) { hidden++; continue; }
            if (r.n[0] == r.n[1]) continue;
            rated++;
            int i = a->second, jj = b->second;
            N[i][jj]++; N[jj][i]++;
            double sa = r.s[0] > r.s[1] ? 1 : r.s[0] < r.s[1] ? 0 : 0.5;
            W[i] += sa; W[jj] += 1 - sa;
            for (int p = 0; p < 2; p++) {
                auto &x = R[r.n[p]]; double me = p == 0 ? sa : 1 - sa;
                x.g++; if (me == 1) x.w++; else if (me == 0) x.l++; else x.d++;
                if (r.s[p] < 0 && r.why[p] == "timeout/crash") x.crashes++;
                x.msMax = max<double>(x.msMax, r.ms[p]); x.msSum += r.ms[p];
                const string &other = r.n[1 - p];
                auto &ps = P[{r.n[p], other}]; if (me == 1) ps[0]++; else if (me == 0) ps[1]++; else ps[2]++;
                if (other == focus) { if (me == 1) x.fw++; else if (me == 0) x.fl++; else x.fd++; }
            }
        }
    }
    // Bradley-Terry by minorization-maximization; prior: one virtual draw pair against an average player
    vector<double> r(k, 1.0);
    for (int it = 0; it < 200; it++) {
        vector<double> nr(k);
        for (int i = 0; i < k; i++) {
            double den = 2.0 / (r[i] + 1.0);
            for (int j = 0; j < k; j++) if (N[i][j] > 0) den += N[i][j] / (r[i] + r[j]);
            nr[i] = (W[i] + 1.0) / den;
        }
        double lg = 0; for (int i = 0; i < k; i++) lg += log(nr[i]);
        double gm = k ? exp(lg / k) : 1;
        for (int i = 0; i < k; i++) r[i] = nr[i] / gm;
    }
    for (int i = 0; i < k; i++) {
        auto &x = R[names[i]];
        double info = 2.0 * r[i] / ((r[i] + 1) * (r[i] + 1));
        for (int j = 0; j < k; j++) if (N[i][j] > 0) { double p = r[i] / (r[i] + r[j]); info += N[i][j] * p * (1 - p); }
        x.elo = 1500 + 400 * log10(r[i]);
        x.se = 400 / log(10.0) / sqrt(info);
    }
    lock_guard<mutex> l(M);
    ratings = R; pairStats = P; ratedGames = rated; hiddenGames = hidden;
}
static string mutateParams(const shared_ptr<Strategy> &parent, const shared_ptr<Strategy> &mate, string &diff) {  // caller holds M
    auto pm = parseParams(parent->params), other = parseParams(mate->params);
    normal_distribution<double> nd(0, cfg.evoSigma); uniform_real_distribution<double> U(0, 1);
    vector<const Param *> mut; for (auto &p : parent->cat) if (p.mutable_) mut.push_back(&p);
    if (mut.empty()) return "";
    // Recombine numeric genes from both parents before mutation.
    bool crossed = false;
    for (auto *p : mut) if (other.count(p->name) && U(grng) < 0.5 && pm[p->name] != other[p->name]) { pm[p->name] = other[p->name]; crossed = true; }
    bool any = false;
    for (int tries = 0; !any && tries < 20; tries++) {
        for (auto *p : mut) {
            if (U(grng) >= cfg.evoRate) continue;
            double cur = pm.count(p->name) ? atof(pm[p->name].c_str()) : p->def, nv;
            if (cur == 0) nv = (U(grng) < 0.5 ? -1 : 1) * fabs(nd(grng)) * (p->isInt ? 2 : 1);
            else nv = cur * exp(nd(grng));
            if (p->isInt) { nv = round(nv); if (nv == cur) nv = cur + (U(grng) < 0.5 ? -1 : 1); if (cur >= 0 && nv < 0) nv = 0; }
            if (fmtd(nv) == fmtd(cur)) continue;
            if (!diff.empty()) diff += ", ";
            diff += p->name + " " + fmtd(cur) + "→" + fmtd(nv);
            pm[p->name] = fmtd(nv); any = true;
        }
    }
    return (any || crossed) ? joinParams(pm) : "";
}
static void evolveStep() {
    lock_guard<mutex> l(M);
    if (!cfg.evoOn) return;
    auto base = findS(cfg.evoBase);
    if (!base || !base->ok) return;
    string tag = "evo:" + base->name;
    vector<shared_ptr<Strategy>> pop;
    for (auto &s : strategies) if (!s->retired && s->origin == tag) pop.push_back(s);
    auto elo = [&](const shared_ptr<Strategy> &s) { auto it = ratings.find(s->name); return it == ratings.end() ? 1500.0 : it->second.elo; };
    auto games = [&](const shared_ptr<Strategy> &s) { auto it = ratings.find(s->name); return it == ratings.end() ? 0 : it->second.g; };
    auto fitness = [&](const shared_ptr<Strategy> &s) { auto it = ratings.find(s->name); return it == ratings.end() ? 1500.0 : it->second.elo - it->second.se; };
    // Keep the strongest 10% as elites; replace only a well-tested weak member.
    if ((int)pop.size() >= cfg.evoPop) {
        vector<shared_ptr<Strategy>> ranked=pop;
        sort(ranked.begin(),ranked.end(),[&](const auto&a,const auto&b){return fitness(a)>fitness(b);});
        int elite=max(1,(int)ranked.size()/10);
        shared_ptr<Strategy> worst;
        for (int i=(int)ranked.size()-1;i>=elite;--i) if(games(ranked[i])>=cfg.evoMin) { worst=ranked[i]; break; }
        if (worst) {
            auto &rt = ratings[worst->name];
            worst->retired = true; saveStrategies();
            event("evolve: retired " + worst->name + " (" + to_string((int)rt.elo) + "±" + to_string((int)(2 * rt.se)) + ", " + to_string(rt.g) + " games)");
            pop.erase(find(pop.begin(), pop.end(), worst));
        }
    }
    // fill the population with mutants of tournament-selected parents
    int maxId = 0;
    for (auto &s : strategies) { size_t t = s->name.rfind('~'); if (t != string::npos && s->name.substr(0, t) == base->name) maxId = max(maxId, atoi(s->name.c_str() + t + 1)); }
    while ((int)pop.size() < cfg.evoPop) {
        vector<shared_ptr<Strategy>> cand{base};
        for (auto &s : pop) if (games(s) >= cfg.evoMin / 2 && s->ok) cand.push_back(s);
        auto tournament=[&](){ auto a=cand[grng()%cand.size()], b=cand[grng()%cand.size()]; return fitness(a)>=fitness(b)?a:b; };
        auto p1=tournament(), p2=tournament();
        if(p1==p2 && cand.size()>1) for(auto &x:cand) if(x!=p1){p2=x;break;}
        string diff, params = mutateParams(p1,p2,diff);
        if (params.empty()) { event("evolve: " + base->name + " has no tunable parameters"); cfg.evoOn = false; saveCfg(); return; }
        auto s = make_shared<Strategy>();
        s->name = base->name + "~" + to_string(++maxId); s->source = base->source; s->params = params; s->origin = tag; s->created = nowS();
        s->note = "cross " + p1->name + " × " + p2->name + ": " + diff;
        s->srcHash = p1->srcHash; s->bin = p1->bin; s->ok = p1->ok; s->cat = p1->cat; s->make = p1->make;
        s->ver = hexs(fnv(s->srcHash + "|" + joinParams(parseParams(params)) + (s->make ? "|iters=" + to_string(cfg.iters) : ""))).substr(0, 12);
        strategies.push_back(s); pop.push_back(s);
        event("evolve: added " + s->name + " (" + s->note + ")");
    }
    saveStrategies();
}

// ------------------------------------------------------------------------------------------------ CodinGame
static const string CG_API = "https://www.codingame.com/api/v1", CG_GAME = "fall-challenge-2026";
static size_t curlWrite(char *p, size_t s, size_t n, void *ud) { ((string *)ud)->append(p, s * n); return s * n; }
static string cgRequest(const string &method, const string &path, const string &body, long &code) {
    code = 0;
    string token = trim(readFile(string(getenv("HOME")) + "/.config/codingame/token"));
    if (token.empty()) return "no token in ~/.config/codingame/token";
    CURL *c = curl_easy_init(); string out;
    struct curl_slist *h = nullptr;
    h = curl_slist_append(h, ("Authorization: Bearer " + token).c_str());
    h = curl_slist_append(h, "Content-Type: application/json");
    h = curl_slist_append(h, "Accept: application/json");
    curl_easy_setopt(c, CURLOPT_URL, (CG_API + path).c_str());
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, curlWrite);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "tryangle-arena/1.0");
    if (method == "POST") { curl_easy_setopt(c, CURLOPT_POST, 1L); curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.c_str()); curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)body.size()); }
    CURLcode rc = curl_easy_perform(c);
    if (rc != CURLE_OK) out = string("network error: ") + curl_easy_strerror(rc);
    else curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &code);
    curl_slist_free_all(h); curl_easy_cleanup(c);
    return out;
}
static void ladderLoop(bool enabled) {
    double lastBattles = 0;
    while (!quitting) {
        if (enabled) {
            long code; string js = cgRequest("GET", "/challenges/" + CG_GAME + "/progress", "", code);
            {
                lock_guard<mutex> l(M);
                if (code == 200) {
                    ladder.raw = js; ladder.err = ""; ladder.fetched = nowS();
                    // CodinGame history: time, submission, score, rank, total, league rank, league total, ranking %
                    string line = to_string((long long)nowS()) + "\t" + jfield(js, "submission_id") + "\t" + jfield(js, "score") + "\t" + jfield(js, "rank") + "\t" + jfield(js, "total") + "\t" +
                                  jfield(js, "league_rank") + "\t" + jfield(js, "league_total") + "\t" + jfield(js, "percentage");
                    cgHist.push_back(line); appendFile(DDIR + "/cg_history.tsv", line + "\n");
                }
                else ladder.err = "progress: HTTP " + to_string(code) + " " + js.substr(0, 200);
            }
            string sub = jfield(js, "submission_id");
            bool ranking = jfield(js, "in_progress") == "true";
            if (code == 200 && !sub.empty() && (nowS() - lastBattles > (ranking ? 60 : 300) || ladder.battlesFor != sub)) {
                int w = 0, t = 0; string before;
                for (int page = 0; page < 40; page++) {
                    long c2; string b = cgRequest("GET", "/challenges/" + CG_GAME + "/battles?submission=" + sub + (before.empty() ? "" : "&before=" + before), "", c2);
                    if (c2 != 200) break;
                    static const regex posre(R"("my_position"\s*:\s*(\d+))");
                    for (sregex_iterator it(b.begin(), b.end(), posre), e; it != e; ++it) { t++; if ((*it)[1] == "0") w++; }
                    before = jfield(b, "next_before");
                    if (before.empty() || before == "null") break;
                }
                lastBattles = nowS();
                lock_guard<mutex> l(M); ladder.bw = w; ladder.bt = t; ladder.battlesFetched = nowS(); ladder.battlesFor = sub;
            }
        }
        bool fast; { lock_guard<mutex> l(M); fast = jfield(ladder.raw, "in_progress") == "true" || ladder.fetched == 0; }
        for (int i = 0; i < (fast ? 20 : 60) && !quitting; i++) { this_thread::sleep_for(chrono::seconds(1)); lock_guard<mutex> l(M); if (ladder.fetched == 0) break; }
    }
}

// ship: the strategy's source inlined into one file with the O3 pragma, its parameters baked in as defaults (setenv
// without overwrite, before every other static initializer of the file), and LEAGUE set to the arena's league
// shrink C++ source for CodinGame's 100000 character limit: drop comments, indentation, trailing spaces and blank
// lines (string and character literals are kept as they are)
static string minify(const string &in) {
    string out, line;
    bool block = false;
    stringstream ss(in);
    while (getline(ss, line)) {
        string o;
        char q = 0;
        for (size_t i = 0; i < line.size(); i++) {
            char c = line[i];
            if (block) { if (c == '*' && i + 1 < line.size() && line[i + 1] == '/') { block = false; i++; } continue; }
            if (q) { o += c; if (c == '\\' && i + 1 < line.size()) { o += line[++i]; } else if (c == q) q = 0; continue; }
            if (c == '"' || c == '\'') { q = c; o += c; continue; }
            if (c == '/' && i + 1 < line.size() && line[i + 1] == '/') break;
            if (c == '/' && i + 1 < line.size() && line[i + 1] == '*') { block = true; i++; continue; }
            o += c;
        }
        size_t a = o.find_first_not_of(" \t"), b = o.find_last_not_of(" \t\r");
        if (a == string::npos) continue;
        out += o.substr(a, b - a + 1); out += '\n';
    }
    return out;
}
static string shipCode(const shared_ptr<Strategy> &s, int league, string &err) {
    string src = inlineFile(s->source, err);
    if (!err.empty()) return "";
    auto pm = parseParams(s->params); pm["LEAGUE"] = to_string(league);
    string block = "#include <cstdlib>\nstatic const int arena_params_ = (";
    for (auto &kv : pm) block += "setenv(\"" + kv.first + "\", \"" + kv.second + "\", 0), ";
    block += "0);  // arena strategy " + s->name + "\n";
    string code = "#pragma GCC optimize(\"O3\")\n#define ONLINE\n" + block + minify(src);
    if (code.size() > 100000) err = "the single-file code has " + to_string(code.size()) + " characters, CodinGame allows 100000";
    return code;
}
static string shipPrepare(const string &name) {
    shared_ptr<Strategy> s; int league; double speedup;
    { lock_guard<mutex> l(M); s = findS(name); league = cfg.league; speedup = cfg.speedup; }
    if (!s || !s->ok) return "{\"error\":" + q("unknown or unbuilt strategy " + name) + "}";
    string err, code = shipCode(s, league, err);
    if (!err.empty()) return "{\"error\":" + q(err) + "}";
    string h = hexs(fnv(code)), bin = BDIR + "/ship_" + h, cpp = bin + ".cpp";
    writeFile(cpp, code);
    if (access(bin.c_str(), X_OK) != 0) {
        int rc = runCmd({"c++", "-std=c++17", "-O2", "-w", "-o", bin, cpp}, bin + ".log");
        if (rc != 0) return "{\"error\":" + q("the single-file code does not compile:\n" + readFile(bin + ".log").substr(0, 3000)) + "}";
    }
    // smoke test: the exact shipped code (no parameter environment) against the strategy itself, one game
    Job j; shared_ptr<Replay> rp;
    {
        lock_guard<mutex> l(M);
        j.id = nextGameId++; j.league = league; j.speedup = speedup; j.seed = grng() >> 1; j.smoke = true;
        j.n[0] = "SHIP:" + name; j.bin[0] = bin; j.ver[0] = "ship"; j.env[0] = botEnv("", speedup, league);
        for (auto it = j.env[0].begin(); it != j.env[0].end();) if (it->rfind("LEAGUE=", 0) == 0) it = j.env[0].erase(it); else ++it;
        j.n[1] = name; j.bin[1] = s->bin; j.ver[1] = s->ver; j.mk[1] = s->make;
        if (s->make) { j.prm[1] = parseParams(s->params); if (!j.prm[1].count("ITERS")) j.prm[1]["ITERS"] = to_string(cfg.iters); j.prm[1]["LEAGUE"] = to_string(league); }
        else j.env[1] = botEnv(s->params, speedup, league);
        rp = newReplay(j);
    }
    playGame(j, *rp, -1);
    float mx = 0; for (auto &f : rp->fr) if (f.turn > 1) mx = max(mx, f.ms[0]);
    bool crashed = rp->s[0] < 0 && (rp->why[0] == "timeout/crash" || rp->why[0].rfind("Unknown", 0) == 0 || rp->why[0] == "could not start");
    ShipPrep sp; sp.token = hexs(grng()); sp.name = name; sp.code = code; sp.params = s->params; sp.bin = bin; sp.t = nowS(); sp.league = league;
    Rating rt; string ladderRaw;
    {
        lock_guard<mutex> l(M);
        if (!crashed) shipPreps[sp.token] = sp;
        if (ratings.count(name)) rt = ratings[name];
        ladderRaw = ladder.raw;
        event("ship: prepared " + name + " (" + to_string(code.size()) + " bytes, smoke game " + to_string(rp->s[0]) + "-" + to_string(rp->s[1]) + (crashed ? ", CRASHED" : "") + ")");
    }
    int lines = count(code.begin(), code.end(), '\n');
    stringstream o;
    o << "{\"token\":" << (crashed ? "null" : q(sp.token)) << ",\"name\":" << q(name) << ",\"source\":" << q(s->source) << ",\"params\":" << q(s->params)
      << ",\"league\":" << league << ",\"bytes\":" << code.size() << ",\"lines\":" << lines << ",\"limit\":100000"
      << ",\"smoke\":{\"game\":" << j.id << ",\"s\":[" << rp->s[0] << "," << rp->s[1] << "],\"why\":" << q(rp->why[0]) << ",\"maxMs\":" << jnum(mx) << ",\"turns\":" << rp->turns << ",\"crashed\":" << (crashed ? "true" : "false") << "}"
      << ",\"elo\":" << jnum(rt.elo) << ",\"se\":" << jnum(rt.se) << ",\"games\":" << rt.g
      << ",\"current\":{\"submission\":" << q(jfield(ladderRaw, "submission_id")) << ",\"rank\":" << q(jfield(ladderRaw, "rank")) << ",\"total\":" << q(jfield(ladderRaw, "total")) << "}}";
    return o.str();
}
static void addResultsRow(const string &sid, const string &name, const string &file, const string &desc) {
    string p = ROOT + "/docs/RESULTS.md"; bool ok; string md = readFile(p, &ok);
    if (!ok) return;
    vector<string> lines = splitStr(md, '\n'); int last = -1;
    for (int i = 0; i < (int)lines.size(); i++) { if (lines[i].rfind("## ", 0) == 0 && last >= 0) break; if (lines[i].size() > 2 && lines[i].rfind("| ", 0) == 0 && isdigit((unsigned char)lines[i][2])) last = i; }
    if (last < 0) return;
    time_t t = time(nullptr); char d[16]; strftime(d, sizeof d, "%Y-%m-%d", gmtime(&t));
    lines.insert(lines.begin() + last + 1, "| " + sid + " | " + d + " | " + name + ": " + desc + " | `" + file + "` | ranking | | |");
    string out; for (size_t i = 0; i < lines.size(); i++) { out += lines[i]; if (i + 1 < lines.size()) out += '\n'; }
    writeFile(p, out);
}
static string shipConfirm(const string &token) {
    ShipPrep sp;
    {
        lock_guard<mutex> l(M);
        auto it = shipPreps.find(token);
        if (it == shipPreps.end()) return "{\"error\":\"unknown or used ship token: prepare again\"}";
        sp = it->second; shipPreps.erase(it);
        if (nowS() - sp.t > 900) return "{\"error\":\"prepared more than 15 minutes ago: prepare again\"}";
    }
    string body = "{\"language\":\"C++\",\"code\":" + q(sp.code) + "}";
    long code; string resp = cgRequest("POST", "/challenges/" + CG_GAME + "/submissions", body, code);
    string sid = jfield(resp, "submission_id");
    lock_guard<mutex> l(M);
    if (code != 201 || sid.empty()) { event("ship: " + sp.name + " FAILED: HTTP " + to_string(code) + " " + resp.substr(0, 300)); return "{\"error\":" + q("CodinGame answered HTTP " + to_string(code) + ": " + resp.substr(0, 500)) + "}"; }
    string safe = sp.name; for (auto &c : safe) if (c == '~' || c == '.') c = '_';
    string file = "versions/submitted_" + sid + "_" + safe + ".cpp";
    writeFile(ROOT + "/" + file, sp.code);
    auto s = findS(sp.name);
    string desc = "arena strategy (" + (s ? s->source : string("?")) + (sp.params.empty() ? "" : ", " + sp.params) + ")";
    addResultsRow(sid, sp.name, file, desc);
    string line = to_string((long long)nowS()) + "\t" + sid + "\t" + sp.name + "\t" + file + "\t" + clean(sp.params) + "\t" + (ratings.count(sp.name) ? fmtd(ratings[sp.name].elo) : "");
    ships.push_back(line); appendFile(DDIR + "/ships.tsv", line + "\n");
    event("ship: SUBMITTED " + sp.name + " as " + sid + " (" + file + ")");
    ladder.fetched = 0;
    return "{\"ok\":true,\"submission_id\":" + q(sid) + ",\"file\":" + q(file) + "}";
}

// ------------------------------------------------------------------------------------------------ JSON views
static string stateJson() {
    lock_guard<mutex> l(M);
    double t = nowS(); int last5 = 0; for (double x : finishTimes) if (x > t - 300) last5++;
    stringstream o;
    o << "{\"now\":" << jnum(t) << ",\"started\":" << jnum(startedAt) << ",\"cores\":" << thread::hardware_concurrency()
      << ",\"cfg\":{\"jobs\":" << cfg.jobs << ",\"speedup\":" << jnum(cfg.speedup) << ",\"league\":" << cfg.league << ",\"iters\":" << cfg.iters << ",\"paused\":" << (cfg.paused ? "true" : "false")
      << ",\"focus\":" << q(cfg.focus) << ",\"evoOn\":" << (cfg.evoOn ? "true" : "false") << ",\"evoBase\":" << q(cfg.evoBase) << ",\"evoPop\":" << cfg.evoPop
      << ",\"evoMin\":" << cfg.evoMin << ",\"evoSigma\":" << jnum(cfg.evoSigma) << ",\"evoRate\":" << jnum(cfg.evoRate) << "}"
      << ",\"games\":" << results.size() << ",\"rated\":" << ratedGames << ",\"hidden\":" << hiddenGames << ",\"gpm\":" << jnum(last5 / 5.0) << ",\"queue\":" << jobQueue.size();
    o << ",\"workers\":[";
    for (int i = 0; i < 16; i++) {
        auto &w = wstats[i]; if (i) o << ",";
        o << "{\"id\":" << i << ",\"state\":" << q(w.state) << ",\"game\":" << w.game << ",\"p\":[" << q(w.p[0]) << "," << q(w.p[1]) << "],\"turn\":" << w.turn
          << ",\"s\":[" << w.s[0] << "," << w.s[1] << "],\"since\":" << jnum(w.since) << "}";
    }
    o << "],\"ladder\":{\"raw\":" << (ladder.raw.empty() ? "null" : ladder.raw) << ",\"err\":" << q(ladder.err) << ",\"fetched\":" << jnum(ladder.fetched)
      << ",\"bw\":" << ladder.bw << ",\"bt\":" << ladder.bt << ",\"battlesFor\":" << q(ladder.battlesFor) << "}";
    o << ",\"events\":[";
    for (size_t i = 0; i < events.size(); i++) { if (i) o << ","; o << "[" << jnum(events[i].first) << "," << q(events[i].second) << "]"; }
    o << "],\"ships\":[";
    for (size_t i = 0; i < ships.size(); i++) { auto c = splitStr(ships[i], '\t'); if (i) o << ","; o << "{\"t\":" << q(c[0]) << ",\"id\":" << q(c.size() > 1 ? c[1] : "") << ",\"name\":" << q(c.size() > 2 ? c[2] : "") << ",\"file\":" << q(c.size() > 3 ? c[3] : "") << "}"; }
    o << "]}";
    return o.str();
}
static string ratingsJson() {
    lock_guard<mutex> l(M);
    stringstream o; o << "{\"rows\":[";
    bool first = true;
    for (auto &s : strategies) {
        Rating r; auto it = ratings.find(s->name); if (it != ratings.end()) r = it->second;
        if (!first) o << ","; first = false;
        o << "{\"name\":" << q(s->name) << ",\"source\":" << q(s->source) << ",\"params\":" << q(s->params) << ",\"note\":" << q(s->note) << ",\"origin\":" << q(s->origin)
          << ",\"retired\":" << (s->retired ? "true" : "false") << ",\"ok\":" << (s->ok ? "true" : "false") << ",\"plugin\":" << (s->make ? "true" : "false") << ",\"err\":" << q(s->err) << ",\"ver\":" << q(s->ver)
          << ",\"elo\":" << jnum(r.elo) << ",\"se\":" << jnum(r.se) << ",\"g\":" << r.g << ",\"w\":" << r.w << ",\"l\":" << r.l << ",\"d\":" << r.d
          << ",\"fw\":" << r.fw << ",\"fl\":" << r.fl << ",\"fd\":" << r.fd << ",\"crashes\":" << r.crashes << ",\"msMax\":" << jnum(r.msMax) << ",\"msAvg\":" << jnum(r.g ? r.msSum / r.g : 0)
          << ",\"inflight\":" << (inflight.count(s->name) ? inflight[s->name] : 0) << "}";
    }
    o << "],\"pairs\":[";
    first = true;
    for (auto &kv : pairStats) { if (!first) o << ","; first = false; o << "[" << q(kv.first.first) << "," << q(kv.first.second) << "," << kv.second[0] << "," << kv.second[1] << "," << kv.second[2] << "]"; }
    o << "]}";
    return o.str();
}
static string historyJson() {
    lock_guard<mutex> l(M);
    stringstream o; o << "{\"history\":[";
    for (size_t i = 0; i < history.size(); i++) {
        if (i) o << ",";
        o << "{\"t\":" << jnum(history[i].first) << ",\"e\":{";
        bool f2 = true; for (auto &kv : history[i].second) { if (!f2) o << ","; f2 = false; o << q(kv.first) << ":" << jnum(kv.second); }
        o << "}}";
    }
    o << "]}";
    return o.str();
}
static string gamesJson(int limit, const string &name) {
    lock_guard<mutex> l(M);
    map<string, string> curVer; for (auto &s : strategies) curVer[s->name] = s->ver;
    stringstream o; o << "{\"games\":[";
    int cnt = 0;
    for (int i = (int)results.size() - 1; i >= 0 && cnt < limit; i--) {
        auto &r = results[i];
        if (!name.empty() && r.n[0] != name && r.n[1] != name) continue;
        bool rated = r.league == cfg.league && fabs(r.speedup - cfg.speedup) < 1e-9 && curVer[r.n[0]] == r.v[0] && curVer[r.n[1]] == r.v[1];
        if (cnt++) o << ",";
        o << "{\"id\":" << r.id << ",\"t\":" << jnum(r.t) << ",\"p\":[" << q(r.n[0]) << "," << q(r.n[1]) << "],\"s\":[" << r.s[0] << "," << r.s[1] << "],\"why\":[" << q(r.why[0]) << "," << q(r.why[1])
          << "],\"turns\":" << r.turns << ",\"ms\":[" << jnum(r.ms[0]) << "," << jnum(r.ms[1]) << "],\"seed\":" << q(to_string(r.seed)) << ",\"league\":" << r.league
          << ",\"rated\":" << (rated ? "true" : "false") << ",\"replay\":" << (replays.count(r.id) ? "true" : "false") << "}";
    }
    o << "]}";
    return o.str();
}
static string replayJson(long long id, int from) {
    shared_ptr<Replay> rp;
    { lock_guard<mutex> l(M); auto it = replays.find(id); if (it != replays.end()) rp = it->second; }
    if (!rp) return "{\"error\":\"replay not in memory (only the last 400 games are kept)\"}";
    lock_guard<mutex> l(rp->m);
    stringstream o;
    o << "{\"id\":" << rp->id << ",\"p\":[" << q(rp->p[0]) << "," << q(rp->p[1]) << "],\"seed\":" << q(to_string(rp->seed)) << ",\"league\":" << rp->league << ",\"speedup\":" << jnum(rp->speedup)
      << ",\"done\":" << (rp->done ? "true" : "false") << ",\"smoke\":" << (rp->smoke ? "true" : "false") << ",\"s\":[" << rp->s[0] << "," << rp->s[1] << "],\"why\":[" << q(rp->why[0]) << "," << q(rp->why[1])
      << "],\"n\":" << rp->n << ",\"x\":[";
    for (int i = 0; i < rp->n; i++) o << (i ? "," : "") << rp->X[i];
    o << "],\"y\":[";
    for (int i = 0; i < rp->n; i++) o << (i ? "," : "") << rp->Y[i];
    o << "],\"edges\":[";
    for (size_t k = 0; k < rp->edgeSets.size(); k++) { o << (k ? "," : "") << "["; for (size_t i = 0; i < rp->edgeSets[k].size(); i++) o << (i ? "," : "") << rp->edgeSets[k][i].first << "," << rp->edgeSets[k][i].second; o << "]"; }
    o << "],\"tris\":[";
    for (size_t k = 0; k < rp->triSets.size(); k++) { o << (k ? "," : "") << "["; for (size_t i = 0; i < rp->triSets[k].size(); i++) o << (i ? "," : "") << rp->triSets[k][i][0] << "," << rp->triSets[k][i][1] << "," << rp->triSets[k][i][2]; o << "]"; }
    o << "],\"from\":" << from << ",\"frames\":[";
    for (size_t i = max(0, from); i < rp->fr.size(); i++) {
        auto &f = rp->fr[i];
        if (i > (size_t)max(0, from)) o << ",";
        o << "{\"t\":" << f.turn << ",\"s\":[" << f.s[0] << "," << f.s[1] << "],\"tv\":" << f.tv << ",\"ev\":" << f.ev << ",\"u\":[[";
        for (size_t k = 0; k < f.u[0].size(); k++) o << (k ? "," : "") << f.u[0][k];
        o << "],[";
        for (size_t k = 0; k < f.u[1].size(); k++) o << (k ? "," : "") << f.u[1][k];
        o << "]],\"o\":[";
        for (size_t k = 0; k < f.own.size(); k++) o << (k ? "," : "") << f.own[k];
        o << "],\"c\":[" << q(f.cmd[0]) << "," << q(f.cmd[1]) << "],\"e\":[" << q(f.err[0]) << "," << q(f.err[1]) << "],\"ms\":[" << jnum(f.ms[0]) << "," << jnum(f.ms[1]) << "]}";
    }
    o << "]}";
    return o.str();
}
static string paramsJson(const string &name) {
    lock_guard<mutex> l(M);
    auto s = findS(name);
    if (!s) return "{\"error\":\"unknown strategy\"}";
    auto pm = parseParams(s->params);
    stringstream o; o << "{\"name\":" << q(name) << ",\"params\":[";
    for (size_t i = 0; i < s->cat.size(); i++) {
        auto &p = s->cat[i];
        o << (i ? "," : "") << "{\"name\":" << q(p.name) << ",\"def\":" << jnum(p.def) << ",\"int\":" << (p.isInt ? "true" : "false") << ",\"tunable\":" << (p.mutable_ ? "true" : "false")
          << ",\"value\":" << (pm.count(p.name) ? q(pm[p.name]) : "null") << "}";
    }
    o << "]}";
    return o.str();
}
static string sourcesJson() {
    vector<string> files;
    for (string sub : {"bots/", "bots/frozen/", "versions/"}) {
        vector<string> part;
        if (DIR *d = opendir((ROOT + "/" + sub).c_str())) { while (auto *e = readdir(d)) { string n = e->d_name; if (n.size() > 4 && n.substr(n.size() - 4) == ".cpp" && n.rfind("submit_", 0) != 0 && n != "submit.cpp") part.push_back(sub + n); } closedir(d); }
        sort(part.begin(), part.end());
        files.insert(files.end(), part.begin(), part.end());
    }
    string o = "{\"files\":["; for (size_t i = 0; i < files.size(); i++) o += (i ? "," : "") + q(files[i]); return o + "]}";
}

// ------------------------------------------------------------------------------------------------ HTTP
static string urldec(const string &s) {
    string o;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '+') o += ' ';
        else if (s[i] == '%' && i + 2 < s.size()) { o += (char)strtol(s.substr(i + 1, 2).c_str(), nullptr, 16); i += 2; }
        else o += s[i];
    }
    return o;
}
static map<string, string> parseForm(const string &s) {
    map<string, string> m;
    for (auto &kv : splitStr(s, '&')) { size_t e = kv.find('='); if (e == string::npos) { if (!kv.empty()) m[urldec(kv)] = ""; } else m[urldec(kv.substr(0, e))] = urldec(kv.substr(e + 1)); }
    return m;
}
static string handlePost(const string &path, map<string, string> f, int &status) {
    if (path == "/api/config") {
        lock_guard<mutex> l(M);
        int oldLeague = cfg.league, oldIters = cfg.iters; double oldSpeed = cfg.speedup;
        for (auto &kv : f) applyCfgKV(kv.first, kv.second);
        if (cfg.iters != oldIters) { clearQueue(); thread([] { refreshAll(); }).detach(); }
        if (cfg.league != oldLeague || cfg.speedup != oldSpeed) { clearQueue(); event("config: league " + to_string(cfg.league) + ", speedup " + fmtd(cfg.speedup) + " (ratings now use only games with these settings)"); }
        string ch; for (auto &kv : f) ch += " " + kv.first + "=" + kv.second;
        event("config:" + ch);
        saveCfg();
        return "{\"ok\":true}";
    }
    if (path == "/api/strategy") {
        string act = f["action"], name = trim(f["name"]);
        if (act == "add") {
            string src = trim(f["source"]), params = joinParams(parseParams(f["params"]));
            if (!validName(name)) { status = 400; return "{\"error\":\"name: letters, digits, _ - . ~ only (max 60)\"}"; }
            if (src.empty() || src.find("..") != string::npos || src[0] == '/') { status = 400; return "{\"error\":\"source: a .cpp file of the repo\"}"; }
            shared_ptr<Strategy> s;
            {
                lock_guard<mutex> l(M);
                if (findS(name)) { status = 400; return "{\"error\":\"a strategy with this name exists\"}"; }
                s = make_shared<Strategy>(); s->name = name; s->source = src; s->params = params; s->note = f["note"]; s->origin = "ui"; s->created = nowS();
                strategies.push_back(s); saveStrategies(); event("strategy added: " + name + " (" + src + (params.empty() ? "" : " " + params) + ")");
            }
            thread([s] { refreshStrategy(s); }).detach();
            return "{\"ok\":true}";
        }
        if (act == "freeze") {
            string src, params, ver, note;
            { lock_guard<mutex> l(M); auto s = findS(name); if (!s || !s->ok) { status = 404; return "{\"error\":\"unknown or unbuilt strategy\"}"; } src = s->source; params = s->params; ver = s->ver; }
            string err, code = inlineFile(src, err);
            if (!err.empty()) { status = 400; return "{\"error\":" + q(err) + "}"; }
            string fname = name.substr(0, 40) + ".f" + ver.substr(0, 6);
            mkdir((ROOT + "/bots").c_str(), 0755); mkdir((ROOT + "/bots/frozen").c_str(), 0755);
            string rel = "bots/frozen/" + fname + ".cpp";
            writeFile(ROOT + "/" + rel, "// frozen copy of arena strategy " + name + " (" + src + ", version " + ver + ")\n" + code);
            shared_ptr<Strategy> s;
            {
                lock_guard<mutex> l(M);
                if (findS(fname)) return "{\"ok\":true,\"name\":" + q(fname) + "}";
                s = make_shared<Strategy>(); s->name = fname; s->source = rel; s->params = params; s->origin = "freeze"; s->created = nowS();
                s->note = "frozen " + name + " at version " + ver;
                strategies.push_back(s); saveStrategies(); event("strategy frozen: " + fname + " (" + rel + ")");
            }
            thread([s] { refreshStrategy(s); }).detach();
            return "{\"ok\":true,\"name\":" + q(fname) + "}";
        }
        lock_guard<mutex> l(M);
        auto s = findS(name);
        if (!s) { status = 404; return "{\"error\":\"unknown strategy\"}"; }
        if (act == "retire" || act == "activate") { s->retired = act == "retire"; saveStrategies(); event("strategy " + name + (s->retired ? " retired" : " activated")); return "{\"ok\":true}"; }
        if (act == "note") { s->note = f["note"]; saveStrategies(); return "{\"ok\":true}"; }
        status = 400; return "{\"error\":\"unknown action\"}";
    }
    if (path == "/api/ship/prepare") return shipPrepare(f["name"]);
    if (path == "/api/ship/confirm") return shipConfirm(f["token"]);
    status = 404; return "{\"error\":\"not found\"}";
}
static void handleConn(int c) {
    string req; char buf[65536];
    size_t hdrEnd = string::npos;
    while (hdrEnd == string::npos && req.size() < 1 << 20) {
        ssize_t n = recv(c, buf, sizeof buf, 0);
        if (n <= 0) return;
        req.append(buf, n); hdrEnd = req.find("\r\n\r\n");
    }
    if (hdrEnd == string::npos) return;
    string head = req.substr(0, hdrEnd), body = req.substr(hdrEnd + 4);
    string lower = head; for (auto &ch : lower) ch = tolower(ch);
    size_t clp = lower.find("content-length:");
    size_t cl = clp == string::npos ? 0 : strtoul(lower.c_str() + clp + 15, nullptr, 10);
    while (body.size() < cl && body.size() < (8u << 20)) { ssize_t n = recv(c, buf, sizeof buf, 0); if (n <= 0) break; body.append(buf, n); }
    stringstream hs(head); string method, target; hs >> method >> target;
    size_t hp = lower.find("\nhost:");
    string host = hp == string::npos ? "" : trim(lower.substr(hp + 6, lower.find('\n', hp + 1) - hp - 6));
    int status = 200; string ctype = "application/json", out;
    if (host.rfind("127.0.0.1", 0) != 0 && host.rfind("localhost", 0) != 0) { status = 403; out = "{\"error\":\"forbidden host\"}"; }
    else {
        string path = target, query; size_t qp = target.find('?');
        if (qp != string::npos) { path = target.substr(0, qp); query = target.substr(qp + 1); }
        auto qs = parseForm(query);
        if (method == "GET" && (path == "/" || path == "/index.html")) { ctype = "text/html; charset=utf-8"; bool ok; out = readFile(ADIR + "/dashboard.html", &ok); if (!ok) { status = 500; out = "dashboard.html missing"; } }
        else if (method == "GET" && path == "/api/state") out = stateJson();
        else if (method == "GET" && path == "/api/ratings") out = ratingsJson();
        else if (method == "GET" && path == "/api/history") out = historyJson();
        else if (method == "GET" && path == "/api/games") out = gamesJson(qs.count("limit") ? atoi(qs["limit"].c_str()) : 200, qs["name"]);
        else if (method == "GET" && path == "/api/game") out = replayJson(atoll(qs["id"].c_str()), atoi(qs["from"].c_str()));
        else if (method == "GET" && path == "/api/params") out = paramsJson(qs["name"]);
        else if (method == "GET" && path == "/api/sources") out = sourcesJson();
        else if (method == "GET" && path == "/api/cg_history") {
            lock_guard<mutex> l(M);
            stringstream o; o << "{\"rows\":["; bool first = true;
            for (auto &ln : cgHist) {
                auto c = splitStr(ln, '\t'); if (c.size() < 8) continue;
                auto n = [](const string &v) { return v.empty() ? string("null") : v; };
                o << (first ? "" : ",") << "[" << n(c[0]) << "," << q(c[1]) << "," << n(c[2]) << "," << n(c[3]) << "," << n(c[4]) << "," << n(c[5]) << "," << n(c[6]) << "," << n(c[7]) << "]"; first = false;
            }
            o << "]}"; out = o.str();
        }
        else if (method == "GET" && path == "/api/elo_history") {
            lock_guard<mutex> l(M);
            stringstream o; o << "{\"rows\":[";
            for (size_t i = 0; i < eloHist.size(); i++) { auto c = splitStr(eloHist[i], '\t'); if (c.size() < 6) continue; o << (i ? "," : "") << "[" << c[0] << "," << q(c[1]) << "," << q(c[2]) << "," << c[3] << "," << c[4] << "," << c[5] << "]"; }
            o << "],\"ships\":[";
            for (size_t i = 0; i < ships.size(); i++) { auto c = splitStr(ships[i], '\t'); o << (i ? "," : "") << "[" << q(c[0]) << "," << q(c.size() > 1 ? c[1] : "") << "," << q(c.size() > 2 ? c[2] : "") << "," << q(c.size() > 5 ? c[5] : "") << "]"; }
            o << "]}"; out = o.str();
        }
        else if (method == "GET" && path == "/api/code") {  // read-only: the single file the ship flow would submit
            shared_ptr<Strategy> st; int lg;
            { lock_guard<mutex> l(M); st = findS(qs["name"]); lg = cfg.league; }
            string err;
            if (!st) { status = 404; out = "{\"error\":\"unknown strategy\"}"; }
            else { out = shipCode(st, lg, err); if (!err.empty()) { status = 400; out = "{\"error\":" + q(err) + "}"; } else ctype = "text/plain; charset=utf-8"; }
        }
        else if (method == "POST") {
            string origin; size_t op = lower.find("\norigin:");
            if (op != string::npos) origin = trim(lower.substr(op + 8, lower.find('\n', op + 1) - op - 8));
            if (!origin.empty() && origin.find("://127.0.0.1") == string::npos && origin.find("://localhost") == string::npos) { status = 403; out = "{\"error\":\"forbidden origin\"}"; }
            else out = handlePost(path, parseForm(body), status);
        } else { status = 404; out = "{\"error\":\"not found\"}"; }
    }
    string resp = "HTTP/1.1 " + to_string(status) + (status == 200 ? " OK" : " Error") + "\r\nContent-Type: " + ctype + "\r\nContent-Length: " + to_string(out.size()) +
                  "\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n" + out;
    size_t off = 0; while (off < resp.size()) { ssize_t w = send(c, resp.data() + off, resp.size() - off, 0); if (w <= 0) break; off += w; }
}

// ------------------------------------------------------------------------------------------------ main
int main(int argc, char **argv) {
    signal(SIGPIPE, SIG_IGN);
    char rp[PATH_MAX];
    if (!realpath(argv[0], rp)) { fprintf(stderr, "cannot resolve %s\n", argv[0]); return 1; }
    ADIR = string(rp).substr(0, string(rp).rfind('/'));
    ROOT = ADIR.substr(0, ADIR.rfind('/'));
    DDIR = ADIR + "/data"; BDIR = ADIR + "/build";
    mkdir(DDIR.c_str(), 0755); mkdir(BDIR.c_str(), 0755);
    int port = 8787; bool ladderOn = true;
    loadAll();
    for (int i = 1; i < argc; i++) {
        string a = argv[i];
        auto val = [&]() { return i + 1 < argc ? string(argv[++i]) : string(); };
        if (a == "--port") port = atoi(val().c_str());
        else if (a == "--jobs") applyCfgKV("jobs", val());
        else if (a == "--speedup") applyCfgKV("speedup", val());
        else if (a == "--league") applyCfgKV("league", val());
        else if (a == "--no-ladder") ladderOn = false;
        else { fprintf(stderr, "usage: arena [--port 8787] [--jobs N] [--speedup 7] [--league 2] [--no-ladder]\n"); return 1; }
    }
    curl_global_init(CURL_GLOBAL_DEFAULT);
    int s = socket(AF_INET, SOCK_STREAM, 0); int one = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    sockaddr_in addr{}; addr.sin_family = AF_INET; addr.sin_port = htons(port); addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (::bind(s, (sockaddr *)&addr, sizeof addr) || listen(s, 64)) { fprintf(stderr, "cannot listen on 127.0.0.1:%d (already running?)\n", port); return 1; }
    { lock_guard<mutex> l(M); event("arena started: " + to_string(strategies.size()) + " strategies, " + to_string(results.size()) + " stored games; dashboard http://127.0.0.1:" + to_string(port)); }
    refreshAll();
    recomputeRatings();
    for (int i = 0; i < 16; i++) thread(worker, i).detach();
    thread([] {  // ratings every 2 s, rating history every 30 s, evolution every 10 s
        double lastHist = 0, lastEvo = 0, lastElo = 0;
        while (!quitting) {
            recomputeRatings();
            double t = nowS();
            if (t - lastHist > 30) {
                lastHist = t; lock_guard<mutex> l(M);
                map<string, double> e; for (auto &s : strategies) if (!s->retired && ratings.count(s->name) && ratings[s->name].g > 0) e[s->name] = ratings[s->name].elo;
                history.emplace_back(t, e); while (history.size() > 2880) history.pop_front();
            }
            if (t - lastElo > 300) {  // persistent best-Elo history
                lastElo = t; lock_guard<mutex> l(M);
                vector<pair<double, shared_ptr<Strategy>>> top;
                for (auto &s : strategies) if (!s->retired && ratings.count(s->name) && ratings[s->name].g >= 30) top.push_back({ratings[s->name].elo, s});
                sort(top.begin(), top.end(), [](auto &a, auto &b) { return a.first > b.first; });
                for (size_t i = 0; i < top.size() && i < 5; i++) {
                    auto &r = ratings[top[i].second->name];
                    string line = to_string((long long)t) + "\t" + top[i].second->name + "\t" + top[i].second->ver + "\t" + fmtd(r.elo) + "\t" + fmtd(r.se) + "\t" + to_string(r.g);
                    eloHist.push_back(line); appendFile(DDIR + "/elo_history.tsv", line + "\n");
                }
            }
            if (t - lastEvo > 10) { lastEvo = t; evolveStep(); }
            this_thread::sleep_for(chrono::seconds(2));
        }
    }).detach();
    thread([] { while (!quitting) { this_thread::sleep_for(chrono::seconds(5)); refreshAll(); } }).detach();
    thread(ladderLoop, ladderOn).detach();
    while (true) {
        int c = accept(s, nullptr, nullptr);
        if (c < 0) continue;
        int on = 1; setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof on);
        thread([c] { handleConn(c); close(c); }).detach();
    }
}
