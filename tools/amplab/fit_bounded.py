"""CMA-ES fit of BRIT's circuit to a capture, with every value held to real parts.
   fit_bounded.py <ref fitfeat.json> <out.json> [iters] [--stages 3|4] [--pop N] [--seed N] [--fix k.gain=7,...] [--init fit.json] [--di excerpt.wav excerpt_through_capture.wav]

Unlike fit.py, nothing here is a free-form tone knob: the topology is the British master-volume amp's
(V1a with a bypassed cathode, a cold-biased V1b, V2a, an optional extra stage, a cathode follower, the
three-knob stack, a long-tailed pair into a push-pull pair with feedback and presence). Free are the
parts within the ranges real amps (and common mods) use - the cathode shelves come from Rk and Ck, the
divider's treble cap from the divider - and the knob positions the capture was taken at (unknown). There
is no 'voice' EQ and no input gain beyond the calibrated level (the reference is measured with its
input_level_dbu applied: nam:<file>@<7.17 - input_level_dbu>)."""
import sys, json, math, subprocess, os, time
import numpy as np, cma
from concurrent.futures import ThreadPoolExecutor

LAB = os.environ.get('LAB', os.path.join(os.path.dirname(__file__), '..', '..', 'build', 'SwarmnessAmpLab_artefacts', 'Release', 'SwarmnessAmpLab'))
refPath, outPath = sys.argv[1], sys.argv[2]
iters = int(sys.argv[3]) if len(sys.argv) > 3 and not sys.argv[3].startswith('--') else 200
arg = lambda k, d: type(d)(sys.argv[sys.argv.index(k) + 1]) if k in sys.argv else d
stages, popsize, seed = arg('--stages', 3), arg('--pop', 32), arg('--seed', 1)
ref = json.load(open(refPath))
# --fix name=value,...: held, not fitted (e.g. k.gain=7: the capture lands at that GAIN); --init fit.json: start from a fit
FIX = dict((kv.split('=')[0], float(kv.split('=')[1])) for kv in sys.argv[sys.argv.index('--fix') + 1].split(',')) if '--fix' in sys.argv else {}
INIT = json.load(open(sys.argv[sys.argv.index('--init') + 1]))['params'] if '--init' in sys.argv else {}

MU, RA, RP = 100.0, 62.5e3, 100e3          # 12AX7: amplification factor, plate resistance; plate resistors
def cath_shelf(Rk, Ck, Rload):
    """Partial cathode bypass of a triode stage -> (gain lost in the lows in dB, the shelf's pole in Hz)."""
    RL = RP * Rload / (RP + Rload)
    A = (RA + RL) / (RA + RL + (MU + 1.0) * Rk)        # unbypassed / bypassed gain
    fz = 1.0 / (2.0 * math.pi * Rk * Ck)
    return 20.0 * math.log10(A), fz / A

# (name, lo, hi, log)
SPEC = [
    ('k.gain', 3.0, 10.0, 0), ('k.bass', 1.0, 9.0, 0), ('k.mid', 1.0, 9.0, 0), ('k.treble', 1.0, 9.0, 0), ('k.presence', 1.0, 9.0, 0), ('k.master', 2.0, 9.0, 0),
    ('s0.Rk', 1500, 3300, 1), ('s0.Ck', 0.47e-6, 2.2e-6, 1), ('s0.Rs', 33e3, 68e3, 1), ('s0.lpHz', 12000, 22000, 1),
    ('s1.Rk', 6800, 15000, 1), ('s1.Rs', 47e3, 470e3, 1), ('s1.C', 10e-9, 47e-9, 1), ('s1.lpHz', 6000, 20000, 1),
    ('s1.div', 0.3, 1.0, 0), ('s1.divShelfHz', 500, 2000, 1),
    ('s2.Rk', 680, 2200, 1), ('s2.Ck', 0.47e-6, 2.2e-6, 1), ('s2.Rs', 100e3, 470e3, 1), ('s2.C', 10e-9, 47e-9, 1), ('s2.lpHz', 5000, 16000, 1),
    ('brightDb', 0, 12, 0), ('brightHz', 1000, 4000, 1),
    ('R1', 150e3, 350e3, 1), ('R3', 15e3, 35e3, 1), ('R4', 22e3, 56e3, 1), ('C1', 250e-12, 700e-12, 1), ('C2', 10e-9, 47e-9, 1), ('C3', 10e-9, 47e-9, 1),
    ('bias', 0.4, 0.7, 0), ('satKnee', 1.4, 2.6, 0), ('nfb', 0.6, 3.5, 1), ('piMax', 1.1, 2.4, 0), ('sag', 0.05, 0.35, 0), ('sagMs', 30, 120, 1),
    ('paAsym', 0.0, 0.15, 0), ('paRef', 8, 60, 1), ('presenceHz', 1500, 4500, 1),
    ('spkHz', 60, 130, 1), ('spkQ', 0.7, 2.5, 1), ('spkDb', 0, 12, 0), ('coilHz', 800, 5000, 1), ('coilDb', 0, 10, 0),
    ('xfHp', 20, 80, 1), ('xfLp', 8000, 20000, 1), ('gridKg', 1e-4, 1e-3, 1),
]
if stages == 4:
    SPEC += [('s3.Rk', 1500, 2700, 1), ('s3.Ck', 0.47e-6, 22e-6, 1), ('s3.Rs', 33e3, 470e3, 1), ('s3.C', 10e-9, 47e-9, 1), ('s3.lpHz', 5000, 16000, 1), ('s2.div', 0.15, 1.0, 1)]

FULLSPEC = list(SPEC)
SPEC = [x for x in SPEC if x[0] not in FIX]

def circuit(p):
    """The --set values of a candidate (BRIT, channel 1)."""
    v = dict(gainPotAfter=0, cf=1, voiceDb=0, inDb=0, hard=0, R2=1e6, presenceMax=0.85, depthHz=100, depthMax=0.4, outDb=0)
    for s in range(4):
        v[f's{s}.type'] = 1 if s < stages else 0
    v.update({'s0.B': 300, 's0.Rk': p['s0.Rk'], 's0.fb': 0, 's0.Rload': 1e6, 's0.Rs': p['s0.Rs'], 's0.Rg': 1e6, 's0.C': 0, 's0.lpHz': p['s0.lpHz'], 's0.div': 1, 's0.divShelfDb': 0})
    v['s0.cathDb'], v['s0.cathHz'] = cath_shelf(p['s0.Rk'], p['s0.Ck'], 1e6)
    # V1b, the cold clipper: an unbypassed cathode; its plate into a divider with a treble cap across the upper resistor
    v.update({'s1.B': 300, 's1.Rk': p['s1.Rk'], 's1.fb': 1, 's1.Rload': 470e3, 's1.Rs': p['s1.Rs'], 's1.Rg': 1e6, 's1.C': p['s1.C'], 's1.cathDb': 0,
              's1.lpHz': p['s1.lpHz'], 's1.div': p['s1.div'], 's1.divShelfDb': -20.0 * math.log10(p['s1.div']), 's1.divShelfHz': p['s1.divShelfHz']})
    last2 = stages == 3
    v.update({'s2.B': 300, 's2.Rk': p['s2.Rk'], 's2.fb': 0, 's2.Rload': 1e6 if last2 else 470e3, 's2.Rs': p['s2.Rs'], 's2.Rg': 1e6, 's2.C': p['s2.C'],
              's2.lpHz': p['s2.lpHz'], 's2.div': 1 if last2 else p['s2.div'], 's2.divShelfDb': 0})
    v['s2.cathDb'], v['s2.cathHz'] = cath_shelf(p['s2.Rk'], p['s2.Ck'], v['s2.Rload'])
    if stages == 4:
        v.update({'s3.B': 300, 's3.Rk': p['s3.Rk'], 's3.fb': 0, 's3.Rload': 1e6, 's3.Rs': p['s3.Rs'], 's3.Rg': 1e6, 's3.C': p['s3.C'], 's3.lpHz': p['s3.lpHz'], 's3.div': 1, 's3.divShelfDb': 0})
        v['s3.cathDb'], v['s3.cathHz'] = cath_shelf(p['s3.Rk'], p['s3.Ck'], 1e6)
    for k in ('brightDb', 'brightHz', 'R1', 'R3', 'R4', 'C1', 'C2', 'C3', 'bias', 'satKnee', 'nfb', 'piMax', 'sag', 'sagMs', 'paAsym', 'paRef',
              'presenceHz', 'spkHz', 'spkQ', 'spkDb', 'coilHz', 'coilDb', 'xfHp', 'xfLp', 'gridKg'):
        v[k] = p[k]
    return v

def target(p): return 'amp:1:%.3f:%.3f:%.3f:%.3f:%.3f:5:%.3f' % tuple(p['k.' + k] for k in ('gain', 'bass', 'mid', 'treble', 'presence', 'master'))
def setstr(v): return '1:' + ','.join(f'{k}={x:.6g}' for k, x in v.items())
def to_unit(x, lo, hi, lg): return (math.log(x / lo) / math.log(hi / lo)) if lg else (x - lo) / (hi - lo)
def from_unit(u, lo, hi, lg):
    u = min(1.0, max(0.0, u)); return lo * (hi / lo) ** u if lg else lo + (hi - lo) * u
def params(u):
    p = dict(FIX); p.update({n: from_unit(x, lo, hi, lg) for x, (n, lo, hi, lg) in zip(u, SPEC)}); return p

# --di <excerpt.wav> <the same excerpt through the capture.wav>: also match a real DI's playing - its 1/3-octave
# spectrum (level-matched) and crest factor - on top of the synthetic measurements
DI = (sys.argv[sys.argv.index('--di') + 1], sys.argv[sys.argv.index('--di') + 2]) if '--di' in sys.argv else None
def di_profile(path):
    import soundfile as sf
    from scipy.signal import welch
    x, sr = sf.read(path, dtype='float64')
    if x.ndim > 1: x = x[:, 0]
    f, pxx = welch(x, sr, nperseg=8192)
    bands = [80 * 2 ** (i / 3) for i in range(22)]   # 80 Hz .. ~10 kHz
    lt = np.array([10 * np.log10(np.mean(pxx[(f >= b / 2 ** (1 / 6)) & (f < b * 2 ** (1 / 6))]) + 1e-20) for b in bands])
    blk = x[: len(x) // 2400 * 2400].reshape(-1, 2400)          # 50 ms blocks
    rms = np.sqrt(np.mean(blk ** 2, axis=1) + 1e-20)
    crest = 20 * np.log10(np.max(np.abs(x)) / np.sqrt(np.mean(x ** 2)))
    loud = rms[rms > np.max(rms) * 0.05]
    return lt - lt.mean(), crest, 20 * np.log10(np.percentile(loud, 95) / np.percentile(loud, 10))
DIREF = di_profile(DI[1]) if DI else None

def evaluate(u):
    p = params(u)
    try:
        out = subprocess.run([LAB, '--set', setstr(circuit(p)), 'fitfeat', target(p)], capture_output=True, text=True, timeout=120)
        f = json.loads(out.stdout)
        if DI:
            import tempfile
            with tempfile.NamedTemporaryFile(suffix='.wav') as tmp:
                subprocess.run([LAB, '--set', setstr(circuit(p)), 'render', target(p), DI[0], tmp.name], capture_output=True, timeout=120)
                f['_di'] = di_profile(tmp.name)
        return f
    except Exception:
        return None

def clipdb(a, floor=-50.0): return np.maximum(np.array(a, dtype=float), floor)
def mr(a): a = np.array(a, dtype=float); return a - a.mean()
def loss(f, detail=False):
    """fit.py's 'full' loss: harmonics, THD, fizz and compression vs level, small-signal tone, IMD, recovery, crest."""
    if f is None: return 1e6
    t = {}
    for k0 in ('75', '19'):
        g = np.array(f['g' + k0]) - f['g' + k0][0]; gr = np.array(ref['g' + k0]) - ref['g' + k0][0]
        t['g' + k0] = np.mean((g - gr) ** 2)
        t['thd' + k0] = 0.7 * np.mean((clipdb(f['thd' + k0]) - clipdb(ref['thd' + k0])) ** 2)
        t['h2' + k0] = 0.4 * np.mean((clipdb(f['h2_' + k0]) - clipdb(ref['h2_' + k0])) ** 2)
        t['h3' + k0] = 0.4 * np.mean((clipdb(f['h3_' + k0]) - clipdb(ref['h3_' + k0])) ** 2)
        bal = clipdb(f['h2_' + k0], -45) - clipdb(f['h3_' + k0], -45); balr = clipdb(ref['h2_' + k0], -45) - clipdb(ref['h3_' + k0], -45)
        t['bal' + k0] = 0.7 * np.mean((bal - balr) ** 2)
        t['h5' + k0] = 0.25 * np.mean((clipdb(f['h5_' + k0]) - clipdb(ref['h5_' + k0])) ** 2)
        mask = (np.array(f['thd' + k0]) > -45) & (np.array(ref['thd' + k0]) > -45)
        t['hf' + k0] = 0.4 * np.sum(((clipdb(f['hf' + k0]) - clipdb(ref['hf' + k0])) * mask) ** 2) / max(1, mask.sum())
    t['m60'] = np.mean((mr(f['m60']) - mr(ref['m60'])) ** 2)
    t['crest'] = 2.0 * (f['riff_crest'] - ref['riff_crest']) ** 2
    for lv in ('40', '24'):
        tl = mr(np.array(f['m' + lv]) - np.array(f['m60'])); trl = mr(np.array(ref['m' + lv]) - np.array(ref['m60']))
        t['tilt' + lv] = 0.6 * np.mean((tl - trl) ** 2)
        t['imd' + lv] = (max(-40, f['imd' + lv]) - max(-40, ref['imd' + lv])) ** 2
    t['imd60'] = (max(-40, f['imd60']) - max(-40, ref['imd60'])) ** 2
    rc = np.array(f['recover']); rr = np.array(ref['recover'])
    t['recover'] = 0.5 * np.mean(((rc - rc[-1]) - (rr - rr[-1])) ** 2)
    if DI:
        if '_di' not in f: return 1e6
        lt, crest, rng = f['_di']
        t['di_ltas'] = 8.0 * np.mean((lt - DIREF[0]) ** 2)
        t['di_crest'] = 3.0 * (crest - DIREF[1]) ** 2
        t['di_range'] = 1.0 * (rng - DIREF[2]) ** 2
    return t if detail else float(sum(t.values()))

if __name__ == '__main__':
    x0 = [0.5] * len(SPEC)
    # a sensible start: the stock parts and the knobs at a typical crunch setting
    start = {'k.gain': 7, 'k.bass': 5, 'k.mid': 6, 'k.treble': 6, 'k.presence': 5, 'k.master': 5, 's0.Rk': 2700, 's0.Ck': 0.68e-6, 's0.Rs': 68e3,
             's1.Rk': 10e3, 's1.Rs': 220e3, 's1.C': 22e-9, 's1.div': 0.5, 's2.Rk': 820, 's2.Ck': 0.68e-6, 's2.Rs': 235e3, 's2.C': 22e-9,
             'R1': 250e3, 'R3': 25e3, 'R4': 33e3, 'C1': 470e-12, 'C2': 22e-9, 'C3': 22e-9, 'nfb': 1.6, 'paRef': 27.8}
    start.update(INIT)
    for i, (n, lo, hi, lg) in enumerate(SPEC):
        if n in start: x0[i] = min(0.999, max(0.001, to_unit(start[n], lo, hi, lg)))
    f0 = evaluate(x0); best = (loss(f0), x0)
    print('stages', stages, 'params', len(SPEC), 'start loss %.2f' % best[0], flush=True)
    es = cma.CMAEvolutionStrategy(x0, 0.25, {'popsize': popsize, 'bounds': [0, 1], 'seed': seed, 'verbose': -9})
    pool = ThreadPoolExecutor(8); t0 = time.time()
    for it in range(iters):
        X = es.ask()
        L = [loss(f) for f in pool.map(evaluate, X)]
        es.tell(X, L)
        i = int(np.argmin(L))
        if L[i] < best[0]: best = (L[i], list(X[i]))
        if it % 10 == 0 or it == iters - 1:
            print('it %3d best %.2f (%.0f s)' % (it, best[0], time.time() - t0), flush=True)
    p = params(best[1]); f = evaluate(best[1])
    json.dump({'loss': best[0], 'terms': {k: round(float(v), 2) for k, v in loss(f, True).items()}, 'params': p, 'circuit': circuit(p), 'target': target(p)},
              open(outPath, 'w'), indent=1)
    print('done', outPath, 'loss %.2f' % best[0], target(p))
