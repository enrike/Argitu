# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Enrique Hurtado
"""Compara v0.1 y v2: python3 tests/comparar.py aire_v01.so carpeta_con_wavs_48k"""
import os, sys, time
from concurrent.futures import ProcessPoolExecutor
HERE = os.path.dirname(os.path.abspath(__file__)); sys.path.insert(0, HERE)
from lv2host import *; from clean_metric import *
OLD, DIR = sys.argv[1], sys.argv[2]; NEW = os.path.join(HERE, '..', 'Argitu.lv2', 'argitu.so'); R = 48000
make = lambda v, kw: (v1(OLD, R, **kw) if v == 1 else v2(NEW, R, **kw))
def music(a):
    n, v, kw = a; x = load(f'{DIR}/{n}.wav')[:, :R*16]; r, e0, e1, d = score(lambda z: make(v, kw).process(z), x, R)
    y = make(v, kw).process(x); s = slice(R, None); return r, e0, e1, np.std(d), residual_db(x[:, s], y[:, s], R)
def noise(a):
    v, kw = a; x = pink(R, 16); t = time.time(); y = make(v, kw).process(x); t = time.time()-t; s = slice(R, None); fc = bands(R, 3)
    d = ltas(y[:, s], R, fc, 3)-ltas(x[:, s], R, fc, 3); return residual_db(x[:, s], y[:, s], R), abs(d).max(), t/16*100
if __name__ == '__main__':
    np.set_printoptions(precision=1, suppress=True, linewidth=170)
    sets = [(v, dict(tame=t, recover=r)) for t, r in ((25, 20), (50, 0), (100, 0)) for v in (1, 2)]
    names = ('song', 'vibe', 'strings'); jobs = [(n, *s) for s in sets for n in names]
    with ProcessPoolExecutor(4) as ex:
        nz = list(ex.map(noise, sets)); mu = list(ex.map(music, jobs))
    for (v, kw), z in zip(sets, nz): print(f'ruido rosa v{v} {str(kw):28} modulacion {z[0]:6.1f} dB   desvio tonal max {z[1]:.2f} dB  cpu {z[2]:.1f} %')
    for (n, v, kw), (r, e0, e1, d, m) in zip(jobs, mu):
        print(f'{n:8} v{v} {str(kw):28} quitado de 9 dB: {r}  error {e0:.2f}->{e1:.2f}  toca limpia {d:.2f} dB  modulacion {m:.1f} dB')
