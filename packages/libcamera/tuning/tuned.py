# SPDX-License-Identifier: LGPL-2.1-or-later
"""Read colour matrices from Xiaomi's com.qti.tuned.*.bin (Qualcomm "parameter file"). tuned.py FILE.bin [-v]"""
import struct, sys
class Tuned:
    def __init__(s, path):
        s.d = d = open(path, "rb").read(); assert d.startswith(b"QTI Chromatix Header")
        # section table: number of sections, then (type, offset, size) each
        o = 0x98
        w = struct.unpack_from("<12I", d, o); s.sec = None
        for k in range(0x80, 0xd0, 4):
            t = struct.unpack_from("<9I", d, k)
            if t[1] + t[2] == t[4] and t[4] + t[5] == t[7] and t[7] + t[8] == len(d): s.sec = t; break
        assert s.sec, "section table not found"
        s.syms, s.base = [], t[4]
        for e in range(t[1] + 4, t[1] + t[2] - 63, 64):
            name = d[e:e + 32].split(b"\0")[0]
            if not name.isascii() or len(name) < 3: continue
            v = struct.unpack_from("<8I", d, e + 32); s.syms.append((v[7], name.decode(), v[5], v[6]))
        s.byid = {i: (n, o, z) for i, n, o, z in s.syms}
    def raw(s, i): n, o, z = s.byid[i]; return s.d[s.base + o:s.base + o + z]
    def cc(s, module="cc13_ipe"):
        """all colour correction trees of the module: list of (led, aec(lux range), [(cct0, cct1, 3x3)])"""
        out = []
        for i, n, o, z in s.syms:
            if n != module: continue
            top = struct.unpack("<16I", s.raw(i)[:64]); tree = []
            for drc in range(top[14]): s._walk(top[15] + 1 + drc, tree)
            out.append((i, tree))
        return out
    def _walk(s, i, tree, ctx=()):
        n, o, z = s.byid.get(i, ("", 0, 0)); r = s.raw(i) if n else b""
        if n.endswith("cct_data"):
            tree.append((ctx, [struct.unpack_from("<11f", r, k) for k in range(0, len(r) - 55, 56)])); return
        kind = n.rsplit("_data", 1)[0]; size = 12 if "led_idx" in kind else 16 if "drc" in kind else 24
        for k in range(0, len(r) - size + 1, size):
            e = r[k:k + size]; cnt, nxt = struct.unpack_from("<2I", e, size - 8)
            trig = struct.unpack("<I", e[:4]) if "led_idx" in kind else tuple(round(x, 1) for x in struct.unpack("<%df" % ((size - 8) // 4), e[:size - 8]))
            if "cct" in s.byid.get(nxt + 1, ("",))[0]: s._walk(nxt + 1, tree, ctx + ((kind.split("_", 2)[2], trig),))
            else:
                for c in range(cnt if "drc" not in kind and "hdr" not in kind else 1): 
                    s._walk(nxt + 1, tree, ctx + ((kind.split("_", 2)[2], trig),)); break
if __name__ == "__main__":
    t = Tuned(sys.argv[1]); print(sys.argv[1].split("/")[-1], len(t.syms), "entries")
    for i, tree in t.cc()[:1 if "-v" not in sys.argv else 99]:
        for ctx, m in tree:
            print(" tree", i, ctx)
            for r in m: print("    %5.0f-%5.0f K  %s   row sums %s" % (r[0], r[1], [round(x, 3) for x in r[2:]], [round(sum(r[2 + 3 * k:5 + 3 * k]), 2) for k in range(3)]))
