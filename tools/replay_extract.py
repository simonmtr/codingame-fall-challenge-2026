#!/usr/bin/env python3
"""Split a CodinGame game log into what a local replay needs.
Usage: tools/replay_extract.py <game.log> <outdir>
Writes <outdir>/map.txt (nodes, edges, units lines for sim MAPFILE), <outdir>/cmds0.txt and cmds1.txt
(one stdout line per turn for agent 0 / 1), and prints the agents and final scores."""

import os, re, sys

log, out = sys.argv[1], sys.argv[2]
os.makedirs(out, exist_ok=True)
text = open(log, errors='replace').read()
opts = {k: re.search(k + r'=(\S+)', text).group(1) for k in ('nodes', 'edges', 'units')}
open(os.path.join(out, 'map.txt'), 'w').write('\n'.join(opts[k] for k in ('nodes', 'edges', 'units')) + '\n')
cmds = {'0': [], '1': []}
agent = None
for line in text.split('\n'):
    m = re.match(r'frame \d+ agent (\d)', line)
    if m:
        agent = m.group(1)
        continue
    if line.startswith('frame'):
        agent = None
        continue
    if agent is not None and line.startswith('  stdout: '):
        cmds[agent].append(line[len('  stdout: ') :])
        agent = None
for a in '01':
    open(os.path.join(out, f'cmds{a}.txt'), 'w').write('\n'.join(cmds[a]) + '\n')
agents = re.findall(r'^\s+(\d) (.*)$', text.split('frame 0')[0].split('agents:')[1], re.M)
scores = re.search(r'scores: (.*)', text)
print('agents:', '; '.join(f'{i}={n}' for i, n in agents))
print('turns recorded:', len(cmds['0']), len(cmds['1']))
print('final', scores.group(1) if scores else '?')
