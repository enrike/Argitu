# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Enrique Hurtado
"""Inyecta resonancias conocidas en música y mide cuánto se quitan y cuánto se toca lo demás."""
import numpy as np, soundfile as sf
from signals import *
PEAKS = [(280, 6, 9), (1250, 8, 9), (3600, 8, 9)]
def load(path): return sf.read(path, dtype='f')[0].T*.5
def score(proc, x, rate, peaks=PEAKS):
    """proc(x)->y alineada. Devuelve dB retirados en cada resonancia, y daño medio sobre la música limpia."""
    s = slice(rate, None); fc = bands(rate, 6, 50, 14000)
    bad = resonate(x, rate, peaks)
    Lx, Lb = ltas(x[:, s], rate, fc), ltas(bad[:, s], rate, fc)
    Lyb, Lyx = ltas(proc(bad)[:, s], rate, fc), ltas(proc(x)[:, s], rate, fc)
    near = np.min([abs(np.log2(fc/f)) for f, _, _ in peaks], axis=0)
    diff = Lyb-Lb; diff -= np.median(diff[near > .5])           # iguala nivel lejos de los picos
    removed = [-diff[np.argmin(abs(np.log2(fc/f)))] for f, _, _ in peaks]
    err0 = np.sqrt(np.mean((Lb-Lx)**2)); e = Lyb-Lx; e -= np.median(e[near > .5]); err1 = np.sqrt(np.mean(e**2))
    return np.array(removed), err0, err1, Lyx-Lx
