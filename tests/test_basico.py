# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Enrique Hurtado
"""Comprobaciones funcionales. Uso: python3 tests/test_basico.py   (necesita numpy y scipy)"""
import os, sys, time
from concurrent.futures import ProcessPoolExecutor
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from lv2host import *; from signals import *
SO = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'Argitu.lv2', 'argitu.so')
db = lambda e, ref: 10*np.log10((np.asarray(e, 'd')**2).sum()/(np.asarray(ref, 'd')**2).sum()+1e-30)
MUSIC = [(180, 5, 8), (1000, 8, 12), (3500, 8, 10)]
WORK = dict(tame=80, recover=60)

def check(rate):
    out = []; ok = lambda name, cond, info='': out.append((rate, name, bool(cond), info))
    x = resonate(pink(rate, 3, corr=.6), rate, MUSIC); half = x.shape[1]//2
    p = v2(SO, rate); y = p.process(x); ok('neutro: nulo contra la entrada', db(y-x, x) < -130, f'{db(y-x, x):.0f} dB')
    ok('latencia declarada', p['latency'] == 2048*(1 if rate < 72000 else 2 if rate < 144000 else 4), int(p['latency'])); p.close()
    y = v2(SO, rate, **WORK).process(x); ok('actua', db(y-x, x) > -25, f'{db(y-x, x):.0f} dB')
    d = v2(SO, rate, delta=1, **WORK).process(x); ok('delta = procesada - seca', db(y-d-x, x) < -120, f'{db(y-d-x, x):.0f} dB')
    y0 = v2(SO, rate, mix=0, **WORK).process(x); ok('mix 0 = seca', db(y0-x, x) < -120, f'{db(y0-x, x):.0f} dB')
    y0 = v2(SO, rate, enabled=0, gain=6, delta=1, **WORK).process(x); ok('bypass = seca', db(y0-x, x) < -120, f'{db(y0-x, x):.0f} dB')
    y0 = v2(SO, rate, low=5000, high=500, **WORK).process(x); ok('limites cruzados = seca', db(y0-x, x) < -120)
    a = v2(SO, rate, **WORK).process(x, 64); ok('independiente del buffer', db(a-y, x) < -120, f'{db(a-y, x):.0f} dB')
    a = v2(SO, rate, **WORK).process(x, 1777); ok('buffer irregular', db(a-y, x) < -120)
    z = x.copy(); z[0, 1000] = np.nan; z[1, 1500] = np.inf; z[0, 2000] = 1e30
    a = v2(SO, rate, **WORK).process(z); ok('NaN/inf no contaminan', np.isfinite(a).all() and db((a-y)[:, half:], x[:, half:]) < -30, f'{db((a-y)[:, half:], x[:, half:]):.0f} dB')
    m = np.stack([x[0], x[0]*.5]); a = v2(SO, rate, **WORK).process(m); ok('imagen estereo intacta con Link 100', db(a[0]*.5-a[1], a[1]) < -120)
    a = v2(SO, rate, ms=1, **WORK).process(x); ok('M/S enlazado = L/R enlazado', db(a-y, y) < -110, f'{db(a-y, y):.0f} dB')
    a = v2(SO, rate, ms=1, link=0, **WORK).process(np.stack([x[0], x[0]])); ok('M/S: mono sigue mono', db(a[0]-a[1], a[0]) < -110)
    a = v2(SO, rate, link=0, **WORK).process(np.stack([x[0], x[1]*0])); ok('canales sueltos: silencio sigue en silencio', np.abs(a[1]).max() < 1e-6)
    p = v2(SO, rate, tame=100, recover=100, detail=100, speed=100, bias=-100, sub=100, mud=100, box=100, harsh=100, sizzle=100)
    a = p.process(x*8); ok('ajustes extremos estables', np.isfinite(a).all() and np.abs(a).max() < 12*np.abs(x).max())
    s = v2(SO, rate, **WORK).process(np.concatenate([x[:, :half], np.zeros((2, half), 'f')], 1)); ok('el silencio queda en silencio', np.abs(s[:, -rate//4:]).max() < 1e-7)
    # cambios bruscos de controles sin chasquidos: seno puro, energia fuera de su entorno
    t = np.arange(rate*2)/rate; sine = np.stack([.5*np.sin(2*np.pi*200*t)]*2).astype('f')
    def hook(p, i):
        k = i//(rate//5); p['enabled'] = k % 2; p['gain'] = -6*(k % 3); p['mix'] = 100*(k % 2); p['ms'] = (k//2) % 2
    a = v2(SO, rate, boost=6, tame=100).process(sine, 256, hook); f = np.fft.rfftfreq(a.shape[1], 1/rate); S_ = abs(np.fft.rfft(a[0]*np.hanning(a.shape[1])))**2
    ok('automatizar sin chasquidos', 10*np.log10(S_[f > 3000].sum()/S_.sum()) < -70, f'{10*np.log10(S_[f > 3000].sum()/S_.sum()):.0f} dB sobre 3 kHz')
    return out

if __name__ == '__main__':
    rates = [44100, 48000, 96000, 192000]; fails = 0
    with ProcessPoolExecutor(4) as ex:
        for res in ex.map(check, rates):
            for r, n, c, i in res:
                fails += not c; print(f'{r:7} {"ok   " if c else "FALLO"} {n}  {i}')
    print('TODO CORRECTO' if not fails else f'{fails} FALLOS'); sys.exit(bool(fails))
