"""Write libcamera tuning files for the four cameras from Xiaomi's com.qti.tuned.*.bin (vendor partition, /vendor/lib64/camera): mktuning.py OUTDIR [FOLDER WITH THE .bin FILES]"""
import struct, sys, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from tuned import Tuned
import numpy as np
SRC = (sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../stock/camera")) + "/com.qti.tuned.grus_%s_%s.bin"
# colour temperature of Xiaomi's ten reference points (shade, D75, D65, D50, 3 x fluorescent/LED around 4000 K, A, H, candle light)
CT = (10000, 7500, 6500, 5000, 4300, 4000, 3800, 2850, 2300, 1900)
CAMS = {"imx586": ("sunny", 1.0), "ov8856": ("ofilm", 1.0), "s5k3l6": ("ofilm", 1.0), "s5k3t1": ("sunny", 1.0)}
# corrections measured with a white wall in daylight: factor for R/G and B/G, remark for the file
WHITE = {"imx586": (1 / 1.055, "; 5.5 % less green than the maker's values: measured with this phone"),
         "ov8856": (1.015, "; 1.5 % less pink than the maker's values: measured with this phone")}
# lens positions: far end, near end, where to go when nothing gets sharp, images in the coarse scan
FOCUS = {"imx586": (200, 1023, 320, 19), "ov8856": (200, 1023, 360, 19)}
PHASE = {"imx586": (0.0220, 0.0, 0.2)}          # slope, offset, lowest quality of the focus detection pixels: build/cam/pdcal.sh, pdtrust.py
def fit(a, scale=1.0):
    """gain mesh (13 x 17) -> factors of r2, r2^2, r2^3"""
    ys, xs = np.mgrid[0:13, 0:17]; r2 = (((xs / 16 - .5) * 4) ** 2 + ((ys / 12 - .5) * 3) ** 2) / 6.25
    g = a / a.min(); w = 1 / g.ravel(); A = np.stack([r2.ravel(), r2.ravel() ** 2, r2.ravel() ** 3], 1)
    s, *_ = np.linalg.lstsq(A * w[:, None], (g.ravel() - 1) * w, rcond=None); return s * scale
def meshes(t):
    out = []
    for i, n, o, z in t.syms:
        if n != "mod_lsc34_cct_data": continue
        r = t.raw(i)
        for k in range(0, len(r) - 3543, 3544):
            v = struct.unpack_from("<886f", r, k); out.append((v[0], v[1], np.array(v[2:]).reshape(4, 13, 17)))
    return out
for sensor, (vendor, _) in CAMS.items():
    t = Tuned(SRC % (vendor, sensor)); name = {n: i for i, n, o, z in t.syms}
    pts = struct.unpack("<36f", t.raw(name["refPtV1"]))[6:26]; pts = list(zip(CT, pts[0::2], pts[1::2]))
    # the middle three points are different lamps with nearly the same colour temperature: use their average
    mid = pts[4:7]; pts = pts[:4] + [(4000, sum(p[1] for p in mid) / 3, sum(p[2] for p in mid) / 3)] + pts[7:]
    if sensor == "s5k3t1": pts = pts[1:]                    # the first point of the front camera is not a real light source (R/G 0.116)
    tree = t.cc()[0][1]
    # indoor and dim tree (the second one covers all colour temperatures)
    mats = [m for ctx, m in tree if len(m) >= 5 and m[0][0] < 2 and not any(k == "led_idx" and v == (1,) for k, v in ctx)][0]
    day = tree[0][1][-1]                                    # daylight: from the tree for bright scenes
    ccm = [(2300 if m[0] < 2 else (m[0] + m[1]) / 2 if m[1] < 9000 else 6000, m[2:]) for m in mats[:-1]] + [(6500, day[2:])]
    ms = [m for m in meshes(t) if m[2].max() > 1.01]
    big = [m for m in ms if m[2][1].max() == max(x[2][1].max() for x in ms)][0]; small = min(ms, key=lambda m: m[2][1].max())
    bright = [fit(big[2][0]), fit((big[2][1] + big[2][2]) / 2), fit(big[2][3])]
    dark = [fit(small[2][0]), fit((small[2][1] + small[2][2]) / 2), fit(small[2][3])]
    L = ["# SPDX-License-Identifier: CC0-1.0", "# %s in the Xiaomi Mi 9 SE (grus)" % sensor, "%YAML 1.1", "---", "version: 1", "algorithms:",
         "  - BlackLevel:", "      blackLevel: 4096", "  - Lsc:"]
    for nm, sh in (("bright", bright), ("dark", dark)):
        L.append("      %s:" % nm); L += ["        %s: [ %s ]" % (c, ", ".join("%.4f" % v for v in s)) for c, s in zip("rgb", sh)]
    k, why = WHITE.get(sensor, (1, ""))
    L += ["  - Awb:", "      # colour temperature, R/G, B/G" + why, "      whitePoints:"] + ["        - [ %d, %.4f, %.4f ]" % (p[0], round(p[1], 4) * k, round(p[2], 4) * k) for p in sorted(pts)]
    L += ["  - Ccm:", "      ccms:"]
    for ct, m in sorted(ccm, key=lambda c: c[0]):
        m = np.array(m).reshape(3, 3); m = m / m.sum(1)[:, None]      # grey stays grey
        L += ["        - ct: %d" % ct, "          ccm: [ " + (",\n                 ").join(", ".join("%7.4f" % v for v in row) for row in m) + " ]"]
    L += ["  - Adjust:", "      contrast: 1.1", "      saturationHighGain: 0.6", "  - Agc:", "      target: 0.17", "      maxExposureTime: 60", "      maxDigitalGain: 4"]
    if sensor in FOCUS: L += ["  - Af:"] + ["      %s: %d" % f for f in zip(("infinity", "macro", "fallback", "steps"), FOCUS[sensor])]
    if sensor in PHASE: L += ["      # measured with this phone: movement of the two sides of the focus detection pixels per step of the lens", "      phase:"] + ["        %s: %s" % f for f in zip(("slope", "offset", "quality"), ("%.4f" % PHASE[sensor][0], PHASE[sensor][1], PHASE[sensor][2]))]
    L.append("...")
    open(os.path.join(sys.argv[1], sensor + ".yaml"), "w").write("\n".join(L) + "\n"); print(sensor, "written")
