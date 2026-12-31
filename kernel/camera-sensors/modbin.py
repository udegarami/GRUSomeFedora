#!/usr/bin/python3 -I
# SPDX-License-Identifier: GPL-2.0-only
# Reads Xiaomi/Qualcomm "sensormodule" settings files (QTI Chromatix Header, ParameterParser V1.1.0)
import struct, sys
class Mod:
    def __init__(s, path):
        s.d = open(path, 'rb').read()
        toff, n = struct.unpack_from('<II', s.d, 152)
        secs = [struct.unpack_from('<III', s.d, toff + 12*i) for i in range(n)]
        s.symoff, s.symsize = secs[0][1], secs[0][2]
        s.base = secs[1][1]
        s.syms = []
        for i in range(s.symsize // 64):
            e = s.d[s.symoff + 64*i: s.symoff + 64*i + 64]
            name = e[4:52].split(b'\0')[0].decode('latin1')
            parent, off, size = struct.unpack_from('<III', e, 52)
            s.syms.append((name, parent, off, size))
    def blob(s, i):
        n, p, o, z = s.syms[i]
        return s.d[s.base + o: s.base + o + z]
    def u32s(s, i):
        b = s.blob(i)
        return struct.unpack_from('<%dI' % (len(b)//4), b)
if __name__ == '__main__':
    m = Mod(sys.argv[1])
    what = sys.argv[2] if len(sys.argv) > 2 else 'top'
    if what == 'top':
        for i, (n, p, o, z) in enumerate(m.syms):
            if z and n not in ('registerData', 'delayUs', 'slaveAddr'):
                print(i, n, o, z)
    elif what == 'hex':
        i = int(sys.argv[3]); b = m.blob(i)
        for k in range(0, len(b), 32): print('%4d' % k, b[k:k+32].hex(' ', 4))
    elif what == 'u32':
        i = int(sys.argv[3]); print(m.u32s(i))
