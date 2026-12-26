# SPDX-License-Identifier: GPL-3.0-only
"""Unusual host probe sample rates: finite output, neutrality and bounded latency."""
from pathlib import Path
import numpy as np
from lv2host import v2

SO = str(Path(__file__).resolve().parents[1] / 'Argitu.lv2' / 'argitu.so')
for rate in (1234.568, 1234567.8):
    x = np.random.default_rng(42).standard_normal((2, 32768)).astype('f') * .1
    for settings in ({}, {'tame': 80, 'recover': 40}):
        p = v2(SO, rate, **settings)
        y = p.process(x, block=256)
        assert np.isfinite(y).all(), (rate, settings)
        assert np.abs(y).max() < 2, (rate, settings)
        assert 0 < p['latency'] <= 16384, rate
        if not settings:
            assert np.abs(x - y).max() < 1e-6, rate
        p.close()
    print(f'{rate:g} Hz: OK')
