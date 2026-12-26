# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Enrique Hurtado
import numpy as np, scipy.signal as S
def pink(rate, secs, seed=1, rms=.1, corr=.5):
    n = int(rate*secs); r = np.random.default_rng(seed); f = np.fft.rfftfreq(n, 1/rate)
    shape = 1/np.sqrt(np.maximum(f, 20)); shape[f < 18] = 0
    a = [np.fft.irfft(np.fft.rfft(r.normal(size=n))*shape, n) for _ in range(3)]
    x = np.stack([a[0]*corr**.5 + a[1]*(1-corr)**.5, a[0]*corr**.5 + a[2]*(1-corr)**.5])
    return (x*rms/x.std()).astype('f')
def bell(rate, f, q, db):
    A = 10**(db/40); w = 2*np.pi*f/rate; al = np.sin(w)/(2*q); c = np.cos(w)
    b = np.array([1+al*A, -2*c, 1-al*A]); a = np.array([1+al/A, -2*c, 1-al/A]); return b/a[0], a/a[0]
def resonate(x, rate, peaks):
    for f, q, db in peaks: x = S.lfilter(*bell(rate, f, q, db), x)
    return x.astype('f')
def bands(rate, frac=6, lo=40, hi=16000):
    n = int(np.log2(hi/lo)*frac); return lo*2**(np.arange(n+1)/frac)
def ltas(x, rate, fc, frac=6, nfft=16384):
    f, p = S.welch(x, rate, nperseg=nfft, axis=-1); p = p.sum(0)
    return np.array([10*np.log10(np.interp(np.linspace(a*2**(-.5/frac), a*2**(.5/frac), 24), f, p).mean()+1e-20) for a in fc])
def residual_db(x, y, rate, nfft=4096):
    """Energía de y que NO explica ningún filtro fijo sobre x (modulación/artefactos), en dB rel. a y."""
    f, sxy = S.csd(x[0], y[0], rate, nperseg=nfft); _, sxx = S.welch(x[0], rate, nperseg=nfft); _, syy = S.welch(y[0], rate, nperseg=nfft)
    r = syy - abs(sxy)**2/(sxx+1e-30); m = (f > 40) & (f < 16000)
    return 10*np.log10(max(r[m].sum(), 1e-30)/syy[m].sum())
