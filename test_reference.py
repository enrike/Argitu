# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Enrique Hurtado
"""Compare two LV2 binary versions without relying on the host's plugin cache."""
import ctypes as c
import pathlib
import sys
import numpy as np

P, U, F = c.c_void_p, c.c_uint32, c.c_float
Create = c.CFUNCTYPE(P, P, c.c_double, c.c_char_p, P)
Connect = c.CFUNCTYPE(None, P, U, P)
Run = c.CFUNCTYPE(None, P, U)
Void = c.CFUNCTYPE(None, P)
class Descriptor(c.Structure):
    _fields_ = [('uri', c.c_char_p), ('create', Create), ('connect', Connect),
                ('activate', Void), ('run', Run), ('deactivate', P), ('cleanup', Void)]
def render(path, rate, stereo, params, step):
    dll = c.CDLL(str(pathlib.Path(path).resolve()))
    dll.lv2_descriptor.argtypes = [U]
    dll.lv2_descriptor.restype = c.POINTER(Descriptor)
    d = dll.lv2_descriptor(0)
    h = d.contents.create(d, rate, None, None)
    assert h
    try:
        values = list(map(F, params + [0]))
        for i,v in enumerate(values):
            d.contents.connect(h, i+4, c.byref(v))
        d.contents.activate(h)
        data = np.vstack([stereo, np.zeros_like(stereo)]).astype(np.float32)
        for pos in range(0, data.shape[1], step):
            for i,channel in enumerate(data):
                d.contents.connect(h, i, channel.ctypes.data + pos*4)
            d.contents.run(h, min(step,data.shape[1]-pos))
        assert values[-1].value == 2048
        return data[2:].copy()
    finally:
        d.contents.cleanup(h)
if __name__ == '__main__':
    a,b = sys.argv[1:3]
    rng = np.random.default_rng(2026)
    signal = rng.uniform(-0.2,0.2,(2,65536))
    for sample_rate in (44100,48000,96000):
        for params in ([20,25,0,0,0,20,20000,100,0,0],
                       [90,95,-30,65,12,120,15000,67,-6,0],
                       [65,90,35,-60,-5,20,19000,90,1,1]):
            x=render(a,sample_rate,signal,params,317)
            y=render(b,sample_rate,signal,params,191)
            err=np.max(np.abs(x-y))
            print(sample_rate, params[:5], 'max sample difference:', float(err))
            assert err < 2e-6
