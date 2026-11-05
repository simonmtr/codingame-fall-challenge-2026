import json, sys
d = json.load(open(sys.argv[1]))
m = d['map']
print(m['nodes']); print(m['edges']); print(m['units'])
for a, b in d['turns']:
    print((a or '').replace('\t', ' ') + '\t' + (b or ''))
