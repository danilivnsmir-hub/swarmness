"""Re-level every factory preset on a real DI by integrated loudness: trims_lufs.py <di.wav> <target LUFS> [apply]."""
import sys, os, re, glob, json, subprocess, numpy as np, soundfile as sf
from concurrent.futures import ThreadPoolExecutor
sys.path.insert(0, os.path.dirname(__file__)); from lufs import lufs
ROOT=os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..')); T=os.environ.get('SWARMNESS_TESTS', ROOT+'/build/SwarmnessTests_artefacts/Release/SwarmnessTests')
di, target = sys.argv[1], float(sys.argv[2]); apply = len(sys.argv) > 3
src=open(ROOT+'/Source/Preset/PresetManager.cpp').read()
names=json.loads(subprocess.run([T,'--list-presets'],capture_output=True,text=True).stdout)
out=os.path.join(os.environ.get('TMPDIR','/tmp'),'swarmness-lufs-render'); os.makedirs(out, exist_ok=True)
def run(n):
    f=os.path.join(out, n+'.wav'); subprocess.run([T,'--process',di,f,'preset='+n],capture_output=True); 
    x,_=sf.read(f,dtype='float64'); return n, lufs(x), 20*np.log10(np.abs(x).max()+1e-12)
with ThreadPoolExecutor(8) as ex: res=list(ex.map(run, names))
head,rest=src.split('static const std::map<juce::String, float> trims {',1); body,tail=rest.split('};',1)
cur=dict((k,float(v)) for k,v in re.findall(r'\{ "([^"]+)", (-?[0-9.]+)f \}', body))
new=dict(cur); off=[]
_x=sf.read(di,dtype='float64')[0]; dil=lufs(np.stack([_x,_x],1) if _x.ndim==1 else _x)   # the plug-in plays a mono DI on both channels
for n,l,pk in res:
    if n=='Init':
        new.pop(n,None); continue                     # transparent, always
    d=(dil if n.endswith('(FX)') else target)-l       # effects-only presets: unity against the input (they feed a real amp)
    if abs(d)>0.7: new[n]=round((cur.get(n,0.0)+d)*2)/2
    if abs(d)>0.7: off.append((n,l,pk,new[n]))
L=np.array([r[1] for r in res]); print('LUFS: median %.1f p10 %.1f p90 %.1f, off by >0.7: %d'%(np.median(L),np.percentile(L,10),np.percentile(L,90),len(off)))
for n,l,pk,t in sorted(off,key=lambda r:r[1])[:8]: print(f'  {n:28s} {l:6.1f} LUFS peak {pk:5.1f} -> trim {t:5.1f}')
big=[(n,t) for n,t in new.items() if t>12 or t<-24]
if big: print('OUT OF VOLUME RANGE:', big)
if apply:
    lines=''.join(f'        {{ "{k}", {v:.1f}f }},\n' for k,v in sorted(new.items()) if abs(v)>0.01)
    open(ROOT+'/Source/Preset/PresetManager.cpp','w').write(head+'static const std::map<juce::String, float> trims {\n'+lines+'    };'+tail)
    print('applied')
