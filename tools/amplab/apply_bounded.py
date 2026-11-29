"""Prints a fit_bounded.py result as the C++ of BRIT's reference in Source/DSP/AmpCircuit.h.
   apply_bounded.py fit.json"""
import sys, json, re
d = json.load(open(sys.argv[1]))
c = d['circuit']
def f(v):
    s = '%.4g' % v
    if 'e' not in s and '.' not in s: s += '.0'
    return s + 'f'
lines = []
for s in range(4):
    if c.get(f's{s}.type', 0) == 0:
        lines.append(f'a.st[{s}].type = 0;')
        continue
    keys = ['B', 'Rk', 'fb', 'Rload', 'Rs', 'Rg', 'C', 'cathDb', 'cathHz', 'lpHz', 'div', 'divShelfDb', 'divShelfHz']
    parts = [f'a.st[{s}].type = 1;'] + [f'a.st[{s}].{k} = {f(c[f"s{s}.{k}"])};' for k in keys if f's{s}.{k}' in c]
    lines.append(' '.join(parts))
glob = [k for k in c if not re.match(r's\d\.', k)]
row = []
for k in glob:
    v = c[k]
    row.append(f'a.{k} = {int(v)};' if k == 'gainPotAfter' else f'a.{k} = {f(v)};')
    if len(row) == 6:
        lines.append(' '.join(row)); row = []
if row: lines.append(' '.join(row))
print('\n'.join(lines))
print('// the capture matches at', d['target'], ' loss %.1f' % d['loss'])
