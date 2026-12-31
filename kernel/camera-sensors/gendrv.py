#!/usr/bin/python3 -I
# SPDX-License-Identifier: GPL-2.0-only
# Generates a kernel driver for a camera sensor from the JSON that modinfo.py made out of Xiaomi's settings file.
# Usage: gendrv.py SENSOR JSON OUT.c
import json, math, os, sys
SENSORS = {
    'imx586': dict(desc='Sony IMX586', compat='sony,imx586', modes=[1, 2], gain='sony'),
    's5k3t1': dict(desc='Samsung S5K3T1', compat='samsung,s5k3t1', modes=[0, 1], gain='samsung'),
    's5k3l6': dict(desc='Samsung S5K3L6', compat='samsung,s5k3l6', modes=[0], gain='samsung'),
}
BAYER = {0: 'SBGGR10', 1: 'SGBRG10', 2: 'SGRBG10', 3: 'SRGGB10'}
name, jpath, out = sys.argv[1:4]
cfg = SENSORS[name]; d = json.load(open(jpath)); N = name; U = name.upper()
def table(sym, regs):
    lines = ['static const struct %s_reg %s[] = {' % (N, sym)]
    for r in regs:
        assert r['op'] == 0 and len(r['data']) == 1 and r['atype'] == 2 and r['dtype'] in (1, 2), r
        assert 'slave' not in r, r
        w = 8 if r['dtype'] == 1 else 16
        assert r['data'][0] < (1 << w), r
        delay = math.ceil(r['delay_us'] / 1000)
        lines.append('\t{ CCI_REG%d(0x%04x), 0x%0*x%s },' % (w, r['addr'], w // 4, r['data'][0], (', %d' % delay) if delay else ''))
    lines.append('};\n')
    return '\n'.join(lines)
tabs = {t['after']: [] for t in d['tables']}
for t in d['tables']: tabs[t['after']].append(t['regs'])
gain_tabs = tabs['regToRealGain']                       # stream on, stream off, group hold on, group hold off
init = tabs['initSettings'][0]
T = [table(N + '_init_regs', init), table(N + '_start_regs', gain_tabs[0]), table(N + '_stop_regs', gain_tabs[1])]
natw = max(r['streams'][0]['w'] for r in d['resolutions']); nath = max(r['streams'][0]['h'] for r in d['resolutions'])
freqs = []; modes = []; cfa = None
for i in cfg['modes']:
    r = d['resolutions'][i]; s = r['streams'][0]
    assert r['lanes'] == 4 and s['bpp'] == 10 and s['dt'] == 0x2b and not r['is_3phase']
    cfa = r['cfa'] if cfa is None else cfa; assert cfa == r['cfa']
    lf = r['pclk'] * 10 // 8
    if lf not in freqs: freqs.append(lf)
    sym = '%s_%dx%d_regs' % (N, s['w'], s['h']); T.append(table(sym, r['regs']))
    cw = min(natw, s['w'] * r['hbin']); ch = min(nath, s['h'] * r['vbin'])
    regs = {x['addr']: x['data'][0] for x in r['regs']}
    modes.append('\t{\n\t\t/* %.1f frames per second, %d Mbit/s per lane */\n\t\t.width = %d,\n\t\t.height = %d,\n\t\t.hts = %d,\n\t\t.vts = %d,\n\t\t.pixel_rate = %dULL,\n\t\t.link_freq_index = %d,\n'
                 '\t\t.crop = { .left = %d, .top = %d, .width = %d, .height = %d },\n\t\t.regs = %s,\n\t\t.num_regs = ARRAY_SIZE(%s),\n\t},\n'
                 % (r['fps'], lf * 2 // 1000000, s['w'], s['h'], r['line_length_pck'], r['frame_length_lines'], round(r['fps'] * r['line_length_pck'] * r['frame_length_lines']),
                    freqs.index(lf), (natw - cw) // 2, (nath - ch) // 2, cw, ch, sym, sym))
PW = {'VIO': 0, 'VANA': 1, 'VDIG': 2}
pu = ''; mclk = None
for typ, val, delay in d['power_up']:
    if typ in PW: pu += '\t{ %s_PWR_SUPPLY, %d, %d },\t/* %s */\n' % (U, PW[typ], delay, ('dovdd', 'avdd', 'dvdd')[PW[typ]])
    elif typ == 'RESET': pu += '\t{ %s_PWR_RESET, %d, %d },\n' % (U, 0 if val else 1, delay)
    elif typ == 'MCLK': pu += '\t{ %s_PWR_CLOCK, 0, %d },\n' % (U, delay); mclk = val
    else: raise SystemExit('power step %s not handled' % typ)
gain = {'sony': ('Analogue gain = 1024 / (1024 - code), up to 16x', 0, 960), 'samsung': ('Analogue gain = code / 32, up to 16x', 32, 512)}[cfg['gain']]
rep = {'DESC': cfg['desc'], 'COMPAT': cfg['compat'], 'MCLK': str(mclk), 'IDREG': '0x%04x' % d['id_reg'], 'ID': '0x%04x' % d['id'],
       'EXPMIN': '8', 'EXPMARGIN': str(d['top_words'][46]), 'GAINDOC': gain[0], 'GAINMIN': str(gain[1]), 'GAINMAX': str(gain[2]), 'VTSMAX': '0xffff',
       'NATW': str(natw), 'NATH': str(nath), 'POWERUP': pu, 'LINKFREQS': ''.join('\t%dULL,\n' % f for f in freqs), 'TABLES': '\n'.join(T), 'MODES': ''.join(modes),
       'BAYER': BAYER[cfa], 'U': U, 'N': N}
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'sensor.c.in')).read()
for k, v in rep.items(): src = src.replace('@%s@' % k, v)
assert '@' not in src.replace('@', '', 0) or all(tok not in src for tok in ('@N@', '@U@')), 'placeholder left'
import re
left = re.findall(r'@[A-Z]+@', src); assert not left, left
open(out, 'w').write(src)
print('%s: id 0x%x at 0x%04x, MCLK %d, %s, modes %s, link freqs %s MHz, init %d regs' % (name, d['id'], d['id_reg'], mclk, BAYER[cfa], [(d['resolutions'][i]['streams'][0]['w'], d['resolutions'][i]['streams'][0]['h']) for i in cfg['modes']], [f / 1e6 for f in freqs], len(init)))
