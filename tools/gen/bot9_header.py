#!/usr/bin/env python3
"""Generate bots/bot9.h from versions/bot5.cpp: our ladder bot's turn logic (bot3 growth loop + bot5 engine search, bot9
defaults) as a class with per-instance state, so it runs in the arena and the batch engine. Run from the repo root."""

src = open('versions/bot5.cpp').read().split('\n')
start = next(i for i, l in enumerate(src) if l.startswith('namespace planner {'))
end = next(i for i, l in enumerate(src) if l.startswith('}  // namespace planner'))
body = src[start + 1 : end]
cut = next(i for i, l in enumerate(body) if l.startswith('static Game base;'))
head, rest = body[:cut], body[cut:]
# tunables become per-instance members (the arena and batch engine set them from strategy params); envd stays global
glob = [l for l in head if l.startswith('static double envd')]
memb = [
    '    ' + l.replace('static const ', '') if l.strip() else l for l in head if not l.startswith('static double envd')
]
out = []
for l in rest:
    if l.startswith('static ') and not l.startswith('static const'):
        l = l[len('static ') :]
    out.append(l)
t = '\n'.join(out)


def rep(a, b):
    global t
    assert a in t, a[:70]
    t = t.replace(a, b, 1)


t = t.replace('boss::bossInit(in)', 'boss.init(in)').replace('boss::bossTurn(in, turn)', 'boss.turn(in, turn)')
assert 'boss::' not in t, [l for l in t.split('\n') if 'boss::' in l]
rep('bool readTurn(string &text, int n) {', 'bool readTurn(istream &cin, string &text, int n) {')
i0 = t.index('void run() {')
marker = '    string text;\n    for (int turn = 1; readTurn(text, n); turn++) {'
i1 = t.index(marker)
init = (
    t[i0:i1]
    .replace('void run() {', 'void init(istream &cin) {')
    .replace('    mt19937 rng(7);\n', '')
    .replace('    int n = stoi(line);', '    n = stoi(line);')
)
loop = t[i1 + len(marker) : t.rindex('    }\n}')]
loop = loop.replace('        if (!SEARCH) { cout << mine << endl; continue; }', '        if (!SEARCH) return mine;')
loop = loop.replace('        cout << toCommands(build(vars)) << endl;', '        return toCommands(build(vars));')
loop = loop[: loop.index('#ifdef CG_DEBUG')]
loop = loop.replace(
    '        double budget = (turn == 1 ? 500 : BUDGET_MS) / SPEEDUP;',
    '        double budget = (turn == 1 ? 500 : BUDGET_MS) / (speedup > 0 ? speedup : SPEEDUP);',
)
loop = loop.replace(
    '        auto elapsed = [&]() { return chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count(); };',
    '        auto elapsed = [&]() { return chrono::duration<double, milli>(chrono::steady_clock::now() - t0).count(); };\n'
    '        auto over = [&]() { lastEvals = evals; return evalLimit > 0 ? evals >= evalLimit : elapsed() > budget; };',
)
loop = loop.replace('if (elapsed() > budget)', 'if (over())').replace(
    'while (!timeUp && elapsed() < budget)', 'while (!timeUp && !over())'
)
assert 'if (elapsed() > budget)' not in loop and 'elapsed() < budget' not in loop and 'cout' not in loop
turnfn = (
    '    string turnStep(istream &cin) {\n        if (n == 0) init(cin);\n        string text;\n        if (!readTurn(cin, text, n)) return "";\n'
    '        int turn = ++turnNo;\n        {' + loop + '        }\n        return "";\n    }\n'
)
t = t[:i0] + init + '    }\n' + turnfn
cls = '\n'.join('    ' + l if l.strip() else l for l in t.split('\n'))
hdr = (
    '''#pragma once
// bot9: our ladder bot's turn logic (bot3 growth loop + bot5 engine search with kills, defence and endgame weights), as a
// class with per-instance state so it runs in the arena and batch engine. Generated from versions/bot5.cpp by
// tools/gen/bot9_header.py; do not edit by hand, regenerate.
// Use: bot9::B9 b; b.speedup = 7; (or b.evalLimit = N); string cmds = b.turnStep(in);  // in: referee input stream
#include "growth.h"
#include <array>
#include <chrono>
#include <iostream>

#define BOT5_KILLS_DEFAULT 1
#define BOT5_DEFENCE_DEFAULT 1
#define BOT5_ENDGAME_DEFAULT 1
namespace bot9 {
'''
    + '\n'.join(glob)
    + '''
struct B9 {
    growth::Planner boss;
    int n = 0, turnNo = 0;
    mt19937 rng{7};
    double speedup = 0;  // > 0: overrides the SPEEDUP environment variable
    long evalLimit = 0;  // > 0: search budget in evaluations instead of time (deterministic)
    long lastEvals = 0;  // evaluations of the last turn's search
    // tunables (environment defaults; owners may overwrite them before the first turn)
'''
    + '\n'.join(memb)
    + '\n'
    + cls
    + '''
};
}  // namespace bot9
'''
)
import os, sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bot9_post import post

hdr = post(hdr)
open('bots/bot9.h', 'w').write(hdr)
print('ok')
