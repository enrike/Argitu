# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Enrique Hurtado
"""Transitorios, sibilancias, Recover y respuesta de los controles. python3 tests/medir_detalle.py aire_v01.so carpeta_wavs"""
import os, sys
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from lv2host import *; from clean_metric import *
from concurrent.futures import ProcessPoolExecutor
OLD, DIR = sys.argv[1], sys.argv[2]; NEW = os.path.join(HERE, '..', 'Argitu.lv2', 'argitu.so'); R = 48000
old = lambda x, **k: v1(OLD, R, **k).process(x); new = lambda x, **k: v2(NEW, R, **k).process(x)
e = lambda z: 10*np.log10((z.astype('d')**2).mean()+1e-20)
fmt = lambda *v: ' '.join(f'{q:6.1f}' for q in v)
def transients():
    x = np.zeros((2, R*4), 'f'); n = resonate(pink(R, .12, rms=.25), R, [(2500, 8, 15)])*np.exp(-np.arange(int(R*.12))/(R*.02))
    for k in range(8): x[:, R*k//2+4000:R*k//2+4000+n.shape[1]] = n
    o = []
    for f, k in ((old, dict(tame=100)), (new, dict(tame=100))):
        y = f(x, **k); p = np.mean([e(y[:, i-960:i-24])-e(y[:, i:i+960]) for i in [R*k//2+4000 for k in range(3, 8)]]); o.append(p)
    d = load(DIR+'/drums.wav')[:, :R*12]; cr = lambda z: 20*np.log10(abs(z).max()/z.std())
    return f'pre-eco 20 ms antes del golpe (dB): v1 {o[0]:.0f}  v2 {o[1]:.0f}\nfactor de cresta bateria: seca {cr(d):.1f}  v1 {cr(old(d, tame=60)):.1f}  v2 {cr(new(d, tame=60)):.1f}'
def sibilance():
    bed = pink(R, 8, rms=.1); s = S.sosfilt(S.butter(4, [5500, 9500], 'band', fs=R, output='sos'), np.random.default_rng(3).normal(size=R*8)).astype('f')
    g = np.zeros(R*8, 'f'); w = np.hanning(int(R*.12))
    for k in range(16): g[k*R//2+9000:k*R//2+9000+len(w)] = w
    x = bed+.35*s*g; hp = S.butter(4, [6000, 9000], 'band', fs=R, output='sos'); on = np.tile(g > .5, (2, 1)); on[:, :R] = 0; off = np.tile(g == 0, (2, 1)); off[:, :R] = 0
    m = lambda y: (e(S.sosfilt(hp, y)[on])-e(S.sosfilt(hp, x)[on]), e(S.sosfilt(hp, y)[off])-e(S.sosfilt(hp, x)[off]))
    rows = [('v1 tame 100', old(x, tame=100))]+[(f'v2 {k}', new(x, **k)) for k in (dict(tame=50), dict(tame=50, speed=80), dict(tame=50, speed=80, sizzle=100), dict(tame=100, speed=100, sizzle=100))]
    return 'siseo: cambio en la ese / cambio entre eses (dB)\n'+'\n'.join(f'   {n}: {fmt(*m(y))}' for n, y in rows)
def recover():
    x = load(DIR+'/song.wav')[:, :R*12]; b = resonate(x, R, [(700, 2, -9), (4000, 2, -9)]); s = slice(R, None); fc = np.array([700., 4000.])
    o = ['huecos de -9 dB en 700 y 4000 Hz: lo que devuelve Recover']
    for n, f, k in (('v1 50', old, dict(recover=50)), ('v2 50', new, dict(recover=50)), ('v1 100', old, dict(recover=100)), ('v2 100', new, dict(recover=100))):
        y = f(b, **k); o.append(f'   {n}: {fmt(*(ltas(y[:, s], R, fc)-ltas(b[:, s], R, fc)))}')
    q = x.copy(); q[:, R*6:] = 0; q += pink(R, 12, rms=10**(-72/20))
    for n, f in (('v1', old), ('v2', new)): y = f(q, recover=100); o.append(f'   ruido de fondo a -72 dB tras la musica, {n} Recover 100: {e(y[:, R*9:])-e(q[:, R*9:]):+.1f} dB')
    return '\n'.join(o)
def controls():
    x = load(DIR+'/song.wav')[:, :R*12]; s = slice(R, None); fc = np.array([60, 120, 250, 500, 1000, 2000, 4000, 8000, 12000.]); L = ltas(x[:, s], R, fc, 2)
    o = ['cambio de balance en la cancion (dB)          '+' '.join(f'{int(f):6}' for f in fc)]
    for k in (dict(tame=35, recover=15), dict(tame=100), dict(recover=100), dict(tame=50, recover=50, brighten=100), dict(tame=50, recover=50, brighten=-100), dict(tame=50, recover=50, bias=100), dict(tame=50, recover=50, bias=-100),
              dict(boost=6), dict(tame=60, mud=100), dict(tame=60, mud=-100), dict(tame=100, detail=0), dict(tame=100, detail=100), dict(tame=100, low=1000, high=6000)):
        p = v2(NEW, R, **k); y = p.process(x); o.append(f'   {str(k):42} {fmt(*(ltas(y[:, s], R, fc, 2)-L))}   sonoridad {p["loudness"]:+.1f} LU')
    return '\n'.join(o)
if __name__ == '__main__':
    with ProcessPoolExecutor(4) as ex:
        for r in [ex.submit(f) for f in (transients, sibilance, recover, controls)]: print(r.result())
