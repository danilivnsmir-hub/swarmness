"""ITU-R BS.1770 integrated loudness (K-weighting + gating), 48 kHz, stereo."""
import numpy as np
from scipy.signal import lfilter
def kweight(x, sr=48000):
    # stage 1: high shelf (+4 dB above ~1.5 kHz); stage 2: high-pass ~38 Hz (BS.1770 coefficients at 48 kHz)
    b1=[1.53512485958697,-2.69169618940638,1.19839281085285]; a1=[1.0,-1.69065929318241,0.73248077421585]
    b2=[1.0,-2.0,1.0]; a2=[1.0,-1.99004745483398,0.99007225036621]
    return lfilter(b2,a2,lfilter(b1,a1,x,axis=0),axis=0)
def lufs(x, sr=48000):
    if x.ndim==1: x=x[:,None]
    y=kweight(x,sr); blk=int(0.4*sr); hop=int(0.1*sr)
    ms=[np.sum(np.mean(y[i:i+blk]**2,axis=0)) for i in range(0,len(y)-blk,hop)]
    ms=np.array(ms); l=-0.691+10*np.log10(ms+1e-20)
    g=ms[l>-70]; rel=-0.691+10*np.log10(np.mean(g))-10
    g2=ms[(l>-70)&(l>rel)]
    return -0.691+10*np.log10(np.mean(g2))
