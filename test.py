# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Enrique Hurtado
# This program is distributed under the GNU General Public License version 3.
# See LICENSE for license terms and warranty disclaimer.

import ctypes as c, numpy as np, pathlib
P,F,U=c.c_void_p,c.c_float,c.c_uint32
lib=c.CDLL('liblilv-0.so.0')
def call(n,r,*args):
 fn=getattr(lib,'lilv_'+n);fn.restype=r;fn.argtypes=[type(x) for x in args]
 out=fn(*args)
 return P(out) if r==P else out
w=call('world_new',P)
uri=lambda s:call('new_uri',P,w,c.c_char_p(s.encode()))
call('world_load_bundle',None,w,uri(pathlib.Path('Argitu.lv2').resolve().as_uri()+'/'))
pl=call('plugins_get_by_uri',P,call('world_get_all_plugins',P,w),uri('urn:argitu:spectral-eq:1'))
assert pl and call('plugin_verify',c.c_bool,pl) and call('plugin_get_num_ports',U,pl)==15
class Instance(c.Structure):_fields_=[('desc',c.POINTER(P)),('handle',P)]
def process(rate,x,params):
 ptr=call('plugin_instantiate',P,pl,c.c_double(rate),P())
 assert ptr
 inst=c.cast(ptr,c.POINTER(Instance)).contents
 def method(i,*types):return c.CFUNCTYPE(None,P,*types)(inst.desc[i])
 connect=method(2,U,P);run=method(4,U)
 vals=list(map(F,params+[0]))
 for i,v in enumerate(vals):connect(inst.handle,i+4,c.byref(v))
 method(3)(inst.handle)
 data=np.array([x,x*.5,x*0,x*0],dtype='f')
 for i in range(0,len(x),317):
  for j,row in enumerate(data):connect(inst.handle,j,row.ctypes.data+4*i)
  run(inst.handle,min(317,len(x)-i))
 assert vals[-1].value==2048 and np.isfinite(data).all()
 assert np.max(abs(data[2]*.5-data[3]))<1e-6
 call('instance_free',None,ptr)
 return data[2,2048:]
for rate in (44100,48000,96000):
 x=np.random.default_rng(42).normal(0,.01,65536)
 t=np.arange(len(x))*2*np.pi/2048
 x+=.24*np.sin(120*t)+.002*np.sin(130*t)
 off=[0,0,0,0,0,20,20000,100,0,0]
 err=max(abs(process(rate,x,off)-x[:-2048]))
 assert err<1e-6
 on=[100,100]+off[2:]
 y=process(rate,x,on)
 delta=process(rate,x,on[:-1]+[1])
 assert max(abs(y-delta-x[:-2048]))<1e-6
 spec=lambda z:abs(np.fft.rfft(z[-32768:]))[[120*16,130*16]]
 db=20*np.log10(spec(y)/spec(x[:-2048]))
 print(rate,err,db)
 assert db[0]<0 and db[1]>0
