#!/usr/bin/python3 -I
# SPDX-License-Identifier: GPL-2.0-only
# Decodes a Xiaomi/Qualcomm sensormodule settings file into JSON: identity, power order, modes and register tables.
# Usage: modinfo.py FILE.bin [OUT.json]
import importlib.util, json, os, struct, sys
sp = importlib.util.spec_from_file_location('modbin', os.path.join(os.path.dirname(os.path.abspath(__file__)), 'modbin.py'))
mb = importlib.util.module_from_spec(sp); sp.loader.exec_module(mb)
m = mb.Mod(sys.argv[1])
def by_id(i): return i - 1                      # ids in the data are 1-based symbol indexes
def u32(b, o=0): return struct.unpack_from('<I', b, o)[0]
def regs(idx):
    b = m.blob(idx); out = []
    for k in range(0, len(b), 40):
        sc, sid, addr, dc, did, at, dt, op, uc, uid = struct.unpack_from('<10I', b, k)
        data = list(m.u32s(by_id(did))) if dc else []
        delay = (m.u32s(by_id(uid)) or (0,))[0] if uc else 0
        slave = (m.u32s(by_id(sid)) or (0,))[0] if sc else None
        out.append({'addr': addr, 'data': data, 'atype': at, 'dtype': dt, 'op': op, 'delay_us': delay, **({'slave': slave} if slave is not None else {})})
    return out
top = m.blob(0)
info = {'name': m.blob(by_id(u32(top, 16))).split(b'\0')[0].decode(), 'slave_addr_8bit': u32(top, 20), 'reg_addr_type': u32(top, 24), 'reg_data_type': u32(top, 28),
        'id_reg': u32(top, 32), 'id': u32(top, 36), 'id_mask': u32(top, 40), 'i2c_freq_mode': u32(top, 44)}
PW = {0: 'MCLK', 1: 'VDIG', 2: 'VANA', 3: 'VIO', 4: 'VAF', 5: 'V_CUSTOM1', 6: 'V_CUSTOM2', 8: 'RESET', 9: 'STANDBY'}
def power(cnt, pid):
    v = m.u32s(by_id(pid)); return [(PW.get(v[3*i], v[3*i]), v[3*i+1], v[3*i+2]) for i in range(cnt)]
info['power_up'] = power(u32(top, 48), u32(top, 52)); info['power_down'] = power(u32(top, 56), u32(top, 60))
names = ['x_output', 'y_output', 'frame_length_lines', 'line_length_pck', 'coarse_int_time']
info['reg_addr'] = {n: u32(top, 64 + 4*i) for i, n in enumerate(names)}
info['top_words'] = list(struct.unpack_from('<%dI' % (len(top)//4), top))
# walk the symbol table in order: resolutions, then the other register tables
res = []; tables = []; cur = None
for i, (n, p, o, z) in enumerate(m.syms):
    if n == 'resolutionData':
        b = m.blob(i)
        for k in range(0, len(b), 112):
            w = struct.unpack_from('<28I', b, k)
            cur = {'cfa': w[0], 'stream_id': w[2], 'line_length_pck': w[3], 'frame_length_lines': w[4], 'min_hblank': w[5], 'min_vblank': w[6], 'pclk': w[7],
                   'hbin': w[8], 'vbin': w[9], 'fps': struct.unpack_from('<d', b, k + 40)[0], 'lanes': w[12], 'downscale': struct.unpack_from('<f', b, k + 52)[0],
                   'settle_ns': w[14], 'is_3phase': w[15], 'reg_count': w[18], 'reg_id': w[19], 'words': list(w)}
            st = m.u32s(by_id(w[2])); cur['streams'] = [dict(zip(('vc', 'dt', 'x', 'y', 'w', 'h', 'bpp', 'type'), st[8*j:8*j+8])) for j in range(w[1])]
            cur['regs'] = regs(by_id(w[19])) if w[18] else []
            res.append(cur)
resids = {by_id(r['reg_id']) for r in res}
for i, (n, p, o, z) in enumerate(m.syms):
    if n == 'regSetting' and z and i not in resids:
        prev = next((m.syms[j][0] for j in range(i - 1, -1, -1) if m.syms[j][0] not in ('regSetting', 'slaveAddr', 'registerData', 'delayUs')), '')
        tables.append({'index': i, 'after': prev, 'regs': regs(i)})
info['resolutions'] = res; info['tables'] = tables
if len(sys.argv) > 2: json.dump(info, open(sys.argv[2], 'w'), indent=1)
print('%s: i2c 0x%02x (8-bit 0x%02x), id reg 0x%04x = 0x%x, addr/data type %d/%d, i2c mode %d' % (info['name'], info['slave_addr_8bit'] >> 1, info['slave_addr_8bit'], info['id_reg'], info['id'], info['reg_addr_type'], info['reg_data_type'], info['i2c_freq_mode']))
print(' power up:', info['power_up']); print(' power down:', info['power_down'])
print(' regs: ' + ', '.join('%s 0x%04x' % kv for kv in info['reg_addr'].items()))
for i, r in enumerate(res):
    s = r['streams'][0] if r['streams'] else {}
    print(' mode %d: %sx%s %s-bit dt 0x%x, %d lanes, %.1f fps, llp %d fll %d, pclk %d, settle %d ns, bin %dx%d, cfa %d, %d regs, streams %d' % (i, s.get('w'), s.get('h'), s.get('bpp'), s.get('dt', 0), r['lanes'], r['fps'], r['line_length_pck'], r['frame_length_lines'], r['pclk'], r['settle_ns'], r['hbin'], r['vbin'], r['cfa'], len(r['regs']), len(r['streams'])))
print(' other tables: ' + ', '.join('#%d after %s: %d regs' % (t['index'], t['after'], len(t['regs'])) for t in tables))
