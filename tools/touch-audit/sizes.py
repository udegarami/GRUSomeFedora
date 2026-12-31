#!/usr/bin/python3 -I
# SPDX-License-Identifier: GPL-3.0-or-later
"""sizes.py RUNFOLDER [--mm 0.1765] : touch targets of the bench run (targets-*.tsv from spytargets.c), smallest first.
Limits from the research: 7 mm is the least a finger hits reliably, 9.2 mm is where errors stop falling
(Parhi, Karlson, Bederson 2006; Hoober 2013)."""
import sys, glob, os, collections
mm = float(sys.argv[sys.argv.index('--mm') + 1]) if '--mm' in sys.argv else 0.1765
seen = collections.OrderedDict()
for f in sorted(glob.glob(os.path.join(sys.argv[1], 'targets-*.tsv'))):
    page = os.path.basename(f)[8:-4]
    for line in open(f, encoding='utf-8', errors='replace'):
        p = line.rstrip('\n').split('\t')
        if len(p) < 11: continue
        top, typ, w, h, x, y, sw, sh, ok, text, cls = p; w, h = int(w), int(h)
        k = (top, typ, w, h, text, cls)
        seen.setdefault(k, []).append(page)
rows = sorted(seen.items(), key=lambda kv: min(kv[0][2], kv[0][3]))
bad = fair = 0
for (top, typ, w, h, text, cls), pages in rows:
    s = min(w, h) * mm
    mark = 'TOO SMALL' if s < 7.0 else 'small' if s < 9.15 else 'ok'
    bad += s < 7.0; fair += 7.0 <= s < 9.15
    if mark != 'ok' or '--all' in sys.argv:
        print(f"{mark:9} {w:4}x{h:<4} {s:4.1f} mm  {top[5:] if top.startswith('Phosh') else top:18.18} {typ:22.22} {text[:26]:26} {cls[:44]:44} {','.join(sorted(set(pages)))[:40]}")
print(f"\n{len(rows)} different targets: {bad} under 7 mm, {fair} between 7 and 9.2 mm, {len(rows) - bad - fair} at 9.2 mm (52 px) or more")
