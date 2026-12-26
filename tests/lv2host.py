# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Enrique Hurtado
"""Host LV2 mínimo (ctypes) para medir el plugin sin DAW."""
import ctypes as c, numpy as np
P, F, U = c.c_void_p, c.c_float, c.c_uint32

class Desc(c.Structure):
    _fields_ = [('uri', c.c_char_p), ('inst', P), ('connect', P), ('activate', P),
                ('run', P), ('deactivate', P), ('cleanup', P), ('ext', P)]

class Feature(c.Structure):
    _fields_ = [('uri', c.c_char_p), ('data', P)]

class Plugin:
    """ports: dict símbolo -> (índice, valor por defecto). Los 4 primeros índices son audio."""
    def __init__(self, so, rate, ports, latency_port, notify_port=None):
        lib = c.CDLL(so); lib.lv2_descriptor.restype = c.POINTER(Desc); lib.lv2_descriptor.argtypes = [U]
        self.d = lib.lv2_descriptor(0).contents
        none = (c.POINTER(Feature) * 1)()
        self.h = c.CFUNCTYPE(P, P, c.c_double, c.c_char_p, P)(self.d.inst)(
            c.addressof(self.d), rate, b'', c.cast(none, P))
        assert self.h
        self._connect = c.CFUNCTYPE(None, P, U, P)(self.d.connect)
        self._run = c.CFUNCTYPE(None, P, U)(self.d.run)
        self.ctl, self.lat = {}, latency_port
        for s, (i, v) in ports.items():
            self.ctl[s] = F(v); self._connect(self.h, i, c.addressof(self.ctl[s]))
        if notify_port is not None: self._connect(self.h, notify_port, None)
        c.CFUNCTYPE(None, P)(self.d.activate)(self.h)

    def __getitem__(self, s): return self.ctl[s].value
    def __setitem__(self, s, v): self.ctl[s].value = v

    def raw(self, x, block=256, hook=None):
        """x: (2, n) float32 -> salida cruda, con latencia."""
        x = np.ascontiguousarray(x, dtype='f'); y = np.zeros_like(x); n = x.shape[1]
        for i in range(0, n, block):
            if hook: hook(self, i)
            for ch in range(2):
                self._connect(self.h, ch, x[ch].ctypes.data + 4*i)
                self._connect(self.h, 2+ch, y[ch].ctypes.data + 4*i)
            self._run(self.h, min(block, n-i))
        return y

    def process(self, x, block=256, hook=None):
        """Salida alineada con la entrada (latencia compensada)."""
        self.raw(np.zeros((2, 0)), 1); self._run(self.h, 0)
        L = int(self[self.lat])
        y = self.raw(np.pad(x, ((0, 0), (0, L))), block, hook)
        return y[:, L:]

    def close(self):
        if self.h: c.CFUNCTYPE(None, P)(self.d.cleanup)(self.h); self.h = None

V1_PORTS = dict(recover=(4, 0), tame=(5, 0), bias=(6, 0), brighten=(7, 0), boost=(8, 0), low=(9, 20),
                high=(10, 20000), mix=(11, 100), gain=(12, 0), delta=(13, 0), latency=(14, 0))
def v1(so, rate, **kw):
    p = Plugin(so, rate, V1_PORTS, 'latency')
    for k, v in kw.items(): p[k] = v
    return p

V2_PORTS = dict(recover=(4, 0), tame=(5, 0), bias=(6, 0), brighten=(7, 0), boost=(8, 0), low=(9, 20), high=(10, 20000),
                mix=(11, 100), gain=(12, 0), delta=(13, 0), latency=(14, 0), enabled=(15, 1), detail=(16, 50), speed=(17, 50),
                link=(18, 100), ms=(19, 0), sub=(20, 0), mud=(21, 0), box=(22, 0), harsh=(23, 0), sizzle=(24, 0), loudness=(25, 0))
def v2(so, rate, **kw):
    p = Plugin(so, rate, V2_PORTS, 'latency', notify_port=26)
    for k, v in kw.items(): p[k] = v
    return p
