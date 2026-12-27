#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Enrique Hurtado
"""Genera los .ttl del bundle (puertos y presets) a partir de estas tablas."""
import os
OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'Argitu.lv2')
PCT, DB, HZ = 'unit:pc', 'unit:db', 'unit:hz'
# simbolo, nombre, defecto, min, max, unidad, extra, comentario
PORTS = {
 4: ('recover', 'Lift', 20, 0, 100, PCT, '', 'Lifts areas that sit below their surroundings.'),
 5: ('tame', 'Dampen', 45, 0, 100, PCT, '', 'Reduces resonances and areas that stick out.'),
 6: ('bias', 'Balance', 0, -100, 100, PCT, '', 'Shifts the balance towards Dampen (-) or Lift (+).'),
 7: ('brighten', 'Spectral Tilt', 0, -100, 100, PCT, '', 'Leans the correction towards lows (-) or highs (+).'),
 8: ('boost', 'Bass Contour', 0, -6, 6, DB, '', 'Fixed tonal contour: low boost with a slight mid dip.'),
 9: ('low', 'Lower limit', 20, 20, 20000, HZ, 'pp:logarithmic', 'No correction below this frequency.'),
 10: ('high', 'Upper limit', 20000, 20, 20000, HZ, 'pp:logarithmic', 'No correction above this frequency.'),
 11: ('mix', 'Mix', 100, 0, 100, PCT, '', 'Scales the whole curve, without comb filtering.'),
 12: ('gain', 'Output', 0, -24, 12, DB, '', 'Output level.'),
 13: ('delta', 'Delta', 0, 0, 1, None, 'lv2:toggled', 'Hear only the difference: what is removed and added.'),
 15: ('enabled', 'Enabled', 1, 0, 1, None, 'lv2:toggled', 'Smooth, delay-compensated bypass.'),
 16: ('detail', 'Detail', 50, 0, 100, PCT, '', 'From broad (0) to surgical (100) corrections.'),
 17: ('speed', 'Speed', 50, 0, 100, PCT, '', 'From almost static (0) to very reactive (100).'),
 18: ('link', 'Stereo link', 100, 0, 100, PCT, '', '100: same curve on both channels. 0: independent channels.'),
 19: ('ms', 'Mid/Side', 0, 0, 1, None, 'lv2:toggled', 'Processes mid and side. Audible with Stereo link below 100.'),
 20: ('sub', 'Zone Sub', 0, -100, 100, PCT, '', 'Dampen sensitivity around 60 Hz.'),
 21: ('mud', 'Zone Mud', 0, -100, 100, PCT, '', 'Dampen sensitivity around 250 Hz.'),
 22: ('box', 'Zone Box', 0, -100, 100, PCT, '', 'Dampen sensitivity around 900 Hz.'),
 23: ('harsh', 'Zone Harsh', 0, -100, 100, PCT, '', 'Dampen sensitivity around 3.2 kHz.'),
 24: ('sizzle', 'Zone Sizzle', 0, -100, 100, PCT, '', 'Dampen sensitivity around 8.5 kHz.'),
}
PRESETS = {
 'Transparent Master': dict(tame=30, recover=10, speed=35, detail=40),
 'Master Cleanup': dict(tame=50, recover=25),
 'Deep Clean': dict(tame=85, recover=30, detail=65),
 'Remove Mud': dict(tame=60, recover=20, mud=80, box=20, sub=-40, harsh=-40, sizzle=-40),
 'Dampen Harshness': dict(tame=60, recover=10, speed=65, sub=-60, mud=-30, harsh=80, sizzle=30),
 'Sibilance and Cymbals': dict(tame=60, recover=0, speed=85, sub=-100, mud=-100, box=-60, sizzle=100),
 'Dark Mix': dict(tame=45, recover=50, brighten=40),
 'Harsh Bright Mix': dict(tame=55, recover=25, brighten=-35, harsh=40),
 'Surgical Resonances': dict(tame=80, recover=0, detail=100, speed=30),
 'Mid and Side': dict(tame=50, recover=25, link=30, ms=1),
}
PFX = """@prefix atom: <http://lv2plug.in/ns/ext/atom#> .
@prefix doap: <http://usefulinc.com/ns/doap#> .
@prefix foaf: <http://xmlns.com/foaf/0.1/> .
@prefix lv2:  <http://lv2plug.in/ns/lv2core#> .
@prefix pp:   <http://lv2plug.in/ns/ext/port-props#> .
@prefix pset: <http://lv2plug.in/ns/ext/presets#> .
@prefix rdfs: <http://www.w3.org/2000/01/rdf-schema#> .
@prefix rsz:  <http://lv2plug.in/ns/ext/resize-port#> .
@prefix ui:   <http://lv2plug.in/ns/extensions/ui#> .
@prefix unit: <http://lv2plug.in/ns/extensions/units#> .
@prefix urid: <http://lv2plug.in/ns/ext/urid#> .

"""
URI = 'urn:argitu:spectral-eq:2'
num = lambda v: f'{float(v):.1f}'

def ports():
    for i, (s, n) in enumerate((('in_L', 'In L'), ('in_R', 'In R'), ('out_L', 'Out L'), ('out_R', 'Out R'))):
        yield i, f'a lv2:AudioPort , {"lv2:InputPort" if i < 2 else "lv2:OutputPort"} ;\n    lv2:index {i} ;\n    lv2:symbol "{s}" ;\n    lv2:name "{n}"'
    for i, (s, n, d, lo, hi, u, x, c) in PORTS.items():
        t = [f'a lv2:ControlPort , lv2:InputPort', f'lv2:index {i}', f'lv2:symbol "{s}"', f'lv2:name "{n}"',
             f'lv2:default {num(d)}', f'lv2:minimum {num(lo)}', f'lv2:maximum {num(hi)}', f'rdfs:comment "{c}"']
        if u: t.append(f'unit:unit {u}')
        if x: t.append(f'lv2:portProperty {x}')
        if s == 'enabled': t.append('lv2:designation lv2:enabled')
        yield i, ' ;\n    '.join(t)
    yield 14, ('a lv2:ControlPort , lv2:OutputPort ;\n    lv2:index 14 ;\n    lv2:symbol "latency" ;\n    lv2:name "Latency" ;\n    lv2:minimum 0.0 ;\n    lv2:maximum 65536.0 ;\n'
               '    lv2:designation lv2:latency ;\n    lv2:portProperty lv2:reportsLatency , lv2:integer , pp:notOnGUI ;\n    unit:unit unit:frame')
    yield 25, ('a lv2:ControlPort , lv2:OutputPort ;\n    lv2:index 25 ;\n    lv2:symbol "loudness" ;\n    lv2:name "Loudness change" ;\n    lv2:minimum -24.0 ;\n    lv2:maximum 24.0 ;\n'
               '    rdfs:comment "Loudness change (LU) before Output. Set Output to the opposite value to compare at equal volume." ;\n    unit:unit unit:db')
    yield 26, ('a atom:AtomPort , lv2:OutputPort ;\n    lv2:index 26 ;\n    lv2:symbol "notify" ;\n    lv2:name "UI notify" ;\n    atom:bufferType atom:Sequence ;\n    atom:supports atom:Vector ;\n'
               '    rsz:minimumSize 16384 ;\n    lv2:portProperty lv2:connectionOptional')
    yield 27, ('a atom:AtomPort , lv2:InputPort ;\n    lv2:index 27 ;\n    lv2:symbol "ui_request" ;\n    lv2:name "UI activity" ;\n    atom:bufferType atom:Sequence ;\n    atom:supports atom:Int ;\n'
               '    lv2:portProperty lv2:connectionOptional')

plugin = PFX + f"""<{URI}>
  a lv2:Plugin , lv2:EQPlugin , doap:Project ;
  doap:name "Argitu — Adaptive Spectral EQ" ;
  doap:maintainer [ foaf:name "Enrique Hurtado" ] ;
  lv2:minorVersion 2 ;
  lv2:microVersion 4 ;
  rdfs:comment "Adaptive spectral EQ that cleans resonances, mud, harshness and sibilance in mixing and mastering." ;
  lv2:optionalFeature lv2:hardRTCapable , urid:map ;
  ui:ui <{URI}#ui> ;
  lv2:port {' , '.join('[' + chr(10) + '    ' + t + chr(10) + '  ]' for _, t in sorted(ports()))} .

<{URI}#ui>
  a ui:X11UI ;
  lv2:requiredFeature ui:idleInterface , ui:parent , urid:map ;
  lv2:optionalFeature ui:resize , ui:touch ;
  lv2:extensionData ui:idleInterface ;
  ui:portNotification [ ui:plugin <{URI}> ; lv2:symbol "notify" ; ui:protocol atom:eventTransfer ; ui:notifyType atom:Vector ] .
"""
manifest = PFX + f"""<{URI}>
  a lv2:Plugin ;
  lv2:binary <argitu.so> ;
  rdfs:seeAlso <argitu.ttl> .

<{URI}#ui>
  a ui:X11UI ;
  lv2:binary <argitu_ui.so> ;
  rdfs:seeAlso <argitu.ttl> .
"""
presets = PFX
for k, (name, vals) in enumerate(PRESETS.items(), 1):
    uri = f'<{URI}#preset{k}>'
    manifest += f'\n{uri}\n  a pset:Preset ;\n  lv2:appliesTo <{URI}> ;\n  rdfs:label "{name}" ;\n  rdfs:seeAlso <presets.ttl> .\n'
    body = ' , '.join(f'[ lv2:symbol "{s}" ; pset:value {num(vals.get(s, d))} ]' for _, (s, _n, d, *_r) in sorted(PORTS.items()) if s not in ('delta', 'enabled', 'gain'))
    assert set(vals) <= {p[0] for p in PORTS.values()}
    presets += f'{uri}\n  a pset:Preset ;\n  lv2:appliesTo <{URI}> ;\n  rdfs:label "{name}" ;\n  lv2:port {body} .\n\n'
for f, t in (('manifest.ttl', manifest), ('argitu.ttl', plugin), ('presets.ttl', presets)):
    open(os.path.join(OUT, f), 'w', encoding='utf-8').write(t)
print('ttl: ok')
