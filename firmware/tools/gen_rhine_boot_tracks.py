#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""FW-18 reproducible boot data generator: reads ui_preview/rhine_os_v4_tracks.py
(exact PCHIP keys extracted read-only from LBEILC/RhineLabUI boot TS sources) and
emits firmware/include/rhine_boot_tracks.h as read-only PROGMEM C++ tables."""
import sys
sys.dont_write_bytecode = True
from pathlib import Path

HERE = Path(__file__).resolve().parent
FW = HERE.parent
PROJ = FW.parent
sys.path.insert(0, str(PROJ / 'ui_preview'))
from rhine_os_v4_tracks import TRACKS
OUT = FW / 'include' / 'rhine_boot_tracks.h'

def fnum(v):
    s = f'{float(v):.5f}'.rstrip('0').rstrip('.')
    if s in ('', '-0'): s = '0'
    if '.' not in s: s += '.0'
    return s + 'f'

def emit_key(name, rows):
    out = [f'static const RhineBootKey {name}[{len(rows)}] PROGMEM = {{']
    line = '    '
    for f, v in rows:
        item = f'{{{int(round(f))}, {fnum(v)}}}, '
        if len(line) + len(item) > 116:
            out.append(line.rstrip()); line = '    '
        line += item
    if line.strip(): out.append(line.rstrip())
    out.append('};')
    return out

def emit_farr(name, vals):
    out = [f'static const float {name}[{len(vals)}] PROGMEM = {{']
    line = '    '
    for v in vals:
        item = fnum(v) + ', '
        if len(line) + len(item) > 116:
            out.append(line.rstrip()); line = '    '
        line += item
    if line.strip(): out.append(line.rstrip())
    out.append('};')
    return out

def emit_u16(name, vals):
    return [f'static const uint16_t {name}[{len(vals)}] PROGMEM = {{' +
            ', '.join(str(int(v)) for v in vals) + '};']

def emit_u8(name, vals):
    return [f'static const uint8_t {name}[{len(vals)}] PROGMEM = {{' +
            ', '.join(str(int(v)) for v in vals) + '};']

L = []
L.append('// ============================================================================')
L.append('// FW-18 RhineLabUI original boot data (auto-generated, read-only PROGMEM)')
L.append('// Generator: firmware/tools/gen_rhine_boot_tracks.py')
L.append('// Exact PCHIP key tables extracted from LBEILC/RhineLabUI reference:')
L.append('//   boot-tracks.ts / boot-logo-tracks.ts / boot-orbit-tracks.ts / boot-motion.ts')
L.append('// Original 1920x1080 @25 fps frame axis: f=170..673 (20.12s); handheld runs 1.8x (~11.18s).')
L.append('// ============================================================================')
L.append('#pragma once')
L.append('#include <stdint.h>')
L.append('#ifndef PROGMEM')
L.append('#define PROGMEM')
L.append('#endif')
L.append('struct RhineBootKey { int16_t f; float v; };')
L.append('struct RhineBootRow { int16_t f; float v[9]; };')
L.append('struct RhineBootOrbit { int16_t f; float x; float y; };')
L.append('')
L.extend(emit_farr('RBT_BRAND_X', TRACKS['brandX']))
L.append('')
L.extend(emit_key('RBT_HIGHLIGHT', TRACKS['highlightKeys']))
L.append(f'static constexpr int RBT_HIGHLIGHT_N = {len(TRACKS["highlightKeys"])};')
L.append('')
SCAN_NAMES = {
    'radius': 'RBT_SCAN_RADIUS', 'whiteRadius': 'RBT_SCAN_WHITE_R', 'outerStart': 'RBT_SCAN_OUTER_START',
    'outerSweep': 'RBT_SCAN_OUTER_SWEEP', 'whiteStart': 'RBT_SCAN_WHITE_START', 'whiteSweep': 'RBT_SCAN_WHITE_SWEEP',
    'innerRadius': 'RBT_SCAN_INNER_R', 'innerStart': 'RBT_SCAN_INNER_START', 'innerSweep': 'RBT_SCAN_INNER_SWEEP',
    'orbit': 'RBT_SCAN_ORBIT', 'orbitRadius': 'RBT_SCAN_ORBIT_R', 'dotRadius': 'RBT_SCAN_DOT_R',
    'blackCap': 'RBT_SCAN_BLACK_CAP', 'whiteCap': 'RBT_SCAN_WHITE_CAP',
}
for k, nm in SCAN_NAMES.items():
    L.extend(emit_key(nm, TRACKS['scan'][k]))
    L.append(f'static constexpr int {nm}_N = {len(TRACKS["scan"][k])};')
    L.append('')
L.extend(emit_key('RBT_LOGO_START', [(r[0], r[1]) for r in TRACKS['logoDraw']]))
L.extend(emit_key('RBT_LOGO_END', [(r[0], r[2]) for r in TRACKS['logoDraw']]))
L.append(f'static constexpr int RBT_LOGO_DRAW_N = {len(TRACKS["logoDraw"])};')
L.append('')
for nm, key in [('RBT_MOVING_CUT', 'movingCut'), ('RBT_LEFT_EDGE', 'leftEdge'), ('RBT_STROKE_WIDTH', 'strokeWidth'),
                ('RBT_SYMBOL_SCALE', 'symbolScale'), ('RBT_PLUS_X', 'plusX'), ('RBT_MINUS_X', 'minusX'),
                ('RBT_MINUS_WIDTH', 'minusWidth'), ('RBT_PLUS_ANGLE', 'plusAngle')]:
    L.extend(emit_key(nm, TRACKS[key]))
    L.append(f'static constexpr int {nm}_N = {len(TRACKS[key])};')
    L.append('')
# orbit sides rows
rows = TRACKS['orbitSides']
L.append(f'static const RhineBootRow RBT_ORBIT_SIDES[{len(rows)}] PROGMEM = {{')
for r in rows:
    L.append('    {' + str(int(round(r[0]))) + ', {' + ', '.join(fnum(x) for x in r[1:10]) + '}},')
L.append('};')
L.append(f'static constexpr int RBT_ORBIT_SIDES_N = {len(rows)};')
# orbit keys
ok = TRACKS['orbitKeys']
L.append(f'static const RhineBootOrbit RBT_ORBIT_KEYS[{len(ok)}] PROGMEM = {{')
L.append('    ' + ', '.join('{' + str(int(round(r[0]))) + ', ' + fnum(r[1]) + ', ' + fnum(r[2]) + '}' for r in ok))
L.append('};')
L.append(f'static constexpr int RBT_ORBIT_KEYS_N = {len(ok)};')
L.extend(emit_key('RBT_DOT_GROWTH', TRACKS['dotGrowth']))
L.append(f'static constexpr int RBT_DOT_GROWTH_N = {len(TRACKS["dotGrowth"])};')
L.extend(emit_u8('RBT_ACCESS_COUNTS', TRACKS['accessCounts']))
L.append(f'static constexpr int RBT_ACCESS_COUNTS_N = {len(TRACKS["accessCounts"])};')
L.extend(emit_u16('RBT_IDENTITY_FRAMES', TRACKS['identityFrames']))
L.append(f'static constexpr int RBT_IDENTITY_N = {len(TRACKS["identityFrames"])};')
L.extend(emit_u16('RBT_REQUEST_FRAMES', TRACKS['requestFrames']))
L.append(f'static constexpr int RBT_REQUEST_N = {len(TRACKS["requestFrames"])};')
L.extend(emit_key('RBT_SCAN_TRACKING', TRACKS['scanTracking']))
L.append(f'static constexpr int RBT_SCAN_TRACKING_N = {len(TRACKS["scanTracking"])};')
L.extend(emit_key('RBT_PERMISSION_OUT', TRACKS['permissionOut']))
L.append(f'static constexpr int RBT_PERMISSION_OUT_N = {len(TRACKS["permissionOut"])};')
L.extend(emit_farr('RBT_WELCOME_INTRO', TRACKS['welcomeIntro']))
L.append('')
OUT.write_text('\n'.join(L) + '\n', encoding='ascii', newline='\n')
print('WROTE', OUT, OUT.stat().st_size, 'bytes')
