"""Reverb tail features, to compare CRYPT with real reverb IRs (measurement only).

revfeat.py ref <dir|wav>...                 features of reference IRs
revfeat.py ours <type> <decay> [k=v ...]    render CRYPT on an impulse and measure it

Features (all on the left channel unless noted):
  rt      RT60 from the energy decay curve (T20 x 3), s
  ring    correlation of the spectral fine structure (dB re a 1/3-oct smooth, 200 Hz-6 kHz) between two tail
          windows - fixed resonances that keep ringing ("a pot") correlate, a diffuse tail does not
  peak    99th percentile of that fine structure in the first window, dB (narrow peaks stick out)
  mix     time (ms) until the echo density (Abel-Huang NED) first reaches 0.9 - grainy / flutter = late
  early   fine-structure std (dB) of the first 60 ms - comb filtering of the early reflections ("boxy")
  flut    autocorrelation peak of the 2 ms tail envelope at 5-60 ms lags - flutter echo
  lr      left / right correlation of the tail
"""
import sys, os, glob, subprocess, numpy as np, soundfile as sf
from scipy.signal import welch
from scipy.special import erfc

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
T = ROOT + '/build/SwarmnessTests_artefacts/Release/SwarmnessTests'

def edc_rt(x, sr):
    e = np.cumsum((x ** 2)[::-1])[::-1]; e = 10 * np.log10(e / e[0] + 1e-30)
    i5 = np.argmax(e < -5); i25 = np.argmax(e < -25)
    if i25 <= i5: return float('nan')
    return 3.0 * (i25 - i5) / sr

def fine(seg, sr):
    f, p = welch(seg, sr, nperseg=4096, noverlap=3072)
    pdb = 10 * np.log10(p + 1e-30)
    sm = np.array([pdb[(f > fc / 1.122) & (f < fc * 1.122)].mean() if fc > 0 else 0 for fc in f])
    band = (f > 200) & (f < 6000)
    return (pdb - sm)[band]

def features(y, sr):
    x = y[:, 0] if y.ndim > 1 else y
    on = int(np.argmax(np.abs(x) > 0.05 * np.abs(x).max()))
    x = x[on:]; yy = y[on:]
    rt = edc_rt(x, sr)
    r = rt if rt == rt and rt > 0.15 else 1.0
    w = lambda a, b: x[int(a * sr): int(b * sr)]
    a0, a1 = 0.08 * r, 0.08 * r + max(0.12, 0.2 * r)
    b0 = 0.38 * r; b1 = b0 + max(0.12, 0.2 * r)
    fa, fb = fine(w(a0, a1), sr), fine(w(b0, b1), sr)
    ring = float(np.corrcoef(fa, fb)[0, 1])
    peak = float(np.percentile(fa, 99))
    # echo density
    n = int(0.02 * sr); mix = float('nan')
    for i in range(0, int(0.3 * sr), int(0.001 * sr)):
        s = x[i: i + n]
        if len(s) < n: break
        ned = np.mean(np.abs(s) > s.std()) / erfc(1 / np.sqrt(2))
        if ned >= 0.9: mix = i / sr * 1000; break
    early = float(fine(np.pad(x[: int(0.06 * sr)], (0, 4096)), sr).std())
    env = np.sqrt(np.convolve(w(a0, b1) ** 2, np.ones(int(0.002 * sr)) / int(0.002 * sr), 'valid'))[:: int(0.001 * sr)]
    env = np.log(env + 1e-9); env = env - np.convolve(env, np.ones(31) / 31, 'same')
    ac = np.correlate(env, env, 'full')[len(env) - 1:]; ac /= ac[0] + 1e-30
    flut = float(ac[5:60].max())
    lr = float(np.corrcoef(yy[int(a0 * sr): int(b1 * sr), 0], yy[int(a0 * sr): int(b1 * sr), 1])[0, 1]) if yy.ndim > 1 and yy.shape[1] > 1 else float('nan')
    return dict(rt=rt, ring=ring, peak=peak, mix=mix, early=early, flut=flut, lr=lr)

def show(name, f):
    print(f"{name:34s} rt {f['rt']:5.2f}  ring {f['ring']:5.2f}  peak {f['peak']:5.1f}  mix {f['mix']:5.0f}  early {f['early']:4.1f}  flut {f['flut']:4.2f}  lr {f['lr']:5.2f}", flush=True)

def ours(typ, decay, extra, tmp):
    sr = 48000
    imp = np.zeros((int(sr * max(2.0, decay * 1.8 + 0.5)), 2)); imp[4800] = 0.5
    fin = os.path.join(tmp, 'imp.wav'); sf.write(fin, imp, sr, subtype='FLOAT')
    fout = os.path.join(tmp, f'crypt_{typ}_{decay}.wav')
    args = [T, '--process', fin, fout, 'revOn=1', 'revMix=100', f'revType={typ}', f'revDecay={decay}', 'revTone=50',
            'revLowCut=20', 'revPreDelay=0'] + extra
    subprocess.run(args, capture_output=True)
    y, _ = sf.read(fout); return y, sr

if __name__ == '__main__':
    if sys.argv[1] == 'ref':
        files = []
        for a in sys.argv[2:]:
            files += sorted(glob.glob(os.path.join(a, '*.wav'))) if os.path.isdir(a) else [a]
        F = []
        for fn in files:
            try:
                y, sr = sf.read(fn); f = features(y, sr); F.append(f); show(os.path.basename(fn)[:34], f)
            except Exception as e:
                print(fn, e)
        for k in ['rt', 'ring', 'peak', 'mix', 'early', 'flut', 'lr']:
            v = np.array([f[k] for f in F]); v = v[v == v]
            print(f'  {k:6s} median {np.median(v):6.2f}  p10 {np.percentile(v, 10):6.2f}  p90 {np.percentile(v, 90):6.2f}')
    else:
        tmp = os.environ.get('TMPDIR', '/tmp')
        y, sr = ours(sys.argv[2], float(sys.argv[3]), sys.argv[4:], tmp)
        show(f'CRYPT type {sys.argv[2]} decay {sys.argv[3]} ' + ' '.join(sys.argv[4:]), features(y, sr))
