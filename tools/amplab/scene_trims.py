"""Levels the factory presets' scenes: scene_trims.py <di.wav> [apply]

Renders every named scene of every factory preset on a real DI (SwarmnessTests --process ... scene=k), measures the
integrated loudness (lufs.py) and sets PresetManager::sceneLevelTrims() so that LEAD / SOLO / SHRED scenes sit 2 LU
over the others (whichever of them is scene A) (FROZEN / DRONE scenes hold a tail, they are left alone). Run it after
trims_lufs.py, rebuild, run again until nothing moves."""
import sys, os, re, json, subprocess, numpy as np, soundfile as sf
from concurrent.futures import ThreadPoolExecutor
sys.path.insert(0, os.path.dirname(__file__)); from lufs import lufs
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..')); T=os.environ.get('SWARMNESS_TESTS', ROOT+'/build/SwarmnessTests_artefacts/Release/SwarmnessTests')
SRC = ROOT + '/Source/Preset/PresetManager.cpp'
di = sys.argv[1]; apply = len(sys.argv) > 2
out = os.path.join(os.environ.get('TMPDIR', '/tmp'), 'swarmness-scene-render'); os.makedirs(out, exist_ok=True)
scenes = json.loads(subprocess.run([T, '--list-scenes'], capture_output=True, text=True).stdout)
lead = lambda name: 2.0 if re.search(r'LEAD|SOLO|SHRED', name) else 0.0
def target(name, nameA):
    # a lead scene sits 2 LU over a rhythm one, whichever of them is scene A; held tails are left alone
    if re.search(r'FROZEN|DRONE', name): return None
    return lead(name) - lead(nameA)
def run(job):
    p, k = job; f = os.path.join(out, f'{p}_{k}.wav'.replace(' ', '_').replace('/', '_'))
    subprocess.run([T, '--process', di, f, 'preset=' + p, f'scene={k}'], capture_output=True)
    x, _ = sf.read(f); return p, k, lufs(x)
jobs = [(p, k) for p, names in scenes.items() for k in range(4) if names[k]]
with ThreadPoolExecutor(8) as ex: res = list(ex.map(run, jobs))
L = {}
for p, k, l in res: L.setdefault(p, {})[k] = l
src = open(SRC).read()
head, rest = src.split('static const std::map<juce::String, float> trims {\n    };', 1) if 'trims {\n    };' in src else (None, None)
m = re.search(r'(// measured on a real DI by integrated loudness: LEAD / SOLO.*?static const std::map<juce::String, float> trims \{)(.*?)(\n    \};)', src, re.S)
cur = dict((k, float(v)) for k, v in re.findall(r'\{ "([^"]+)", (-?[0-9.]+)f \}', m.group(2)))
new = dict(cur); worst = 0.0
for p, names in scenes.items():
    for k in range(1, 4):
        if not names[k] or k not in L[p]: continue
        t = target(names[k], names[0])
        if t is None: continue
        d = (L[p][k] - L[p][0]) - t
        key = f'{p}/{"ABCD"[k]}'
        worst = max(worst, abs(d))
        if abs(d) > 0.7:
            new[key] = round((cur.get(key, 0.0) - d) * 2) / 2
            print(f'  {key:28s} {names[k]:14s} {L[p][k] - L[p][0]:+5.1f} LU vs A (target {t:+.0f}) -> trim {new[key]:+5.1f}')
print(f'scenes: {len(jobs)}, worst off target {worst:.1f} LU')
if apply:
    body = ''.join(f'\n        {{ "{k}", {v:.1f}f }},' for k, v in sorted(new.items()) if abs(v) > 0.01)
    open(SRC, 'w').write(src[:m.start(2)] + body + src[m.end(2):])
    print('applied')
