# SPDX-License-Identifier: MIT
"""Fixed version of the open variable font Doto: round dots, heaviest weight, own name (as its licence asks for changed versions)"""
import glob
from fontTools.ttLib import TTFont
from fontTools.varLib import instancer
f = instancer.instantiateVariableFont(TTFont(glob.glob('Doto*.ttf')[0]), {'wght': 900, 'ROND': 100})
for n in f['name'].names:
    t = {1: 'Grus Dots', 2: 'Regular', 3: 'GrusDots-1', 4: 'Grus Dots', 6: 'GrusDots-Regular', 16: None, 17: None, 21: None, 22: None, 25: None}.get(n.nameID, 0)
    if t: f['name'].setName(t, n.nameID, n.platformID, n.platEncID, n.langID)
f['name'].names = [n for n in f['name'].names if n.nameID not in (16, 17, 21, 22, 25)]
f['OS/2'].usWeightClass = 400; f['OS/2'].fsSelection = (f['OS/2'].fsSelection & ~0x21) | 0x40; f['head'].macStyle = 0
if 'STAT' in f: del f['STAT']
# the colon is as wide as a digit and shaped like a plus sign in the original: two single dots look better in a clock, on
# the same grid of dots (100 units) as the digits
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.recordingPen import DecomposingRecordingPen
G = f.getGlyphSet(); c = f.getBestCmap()[ord(':')]; rec = DecomposingRecordingPen(G); G[c].draw(rec); dot = []
for op in rec.value:
    dot.append(op)
    if op[0] in ('closePath', 'endPath'): break
xs = [p[0] for o in dot for p in o[1] if p]; ys = [p[1] for o in dot for p in o[1] if p]; cx, cy = (min(xs) + max(xs)) / 2, (min(ys) + max(ys)) / 2; pen = TTGlyphPen(None)
for y in (450, 150):
    t = TransformPen(pen, (1, 0, 0, 1, 50 - cx, y - cy))
    for name, args in dot: getattr(t, name)(*args)
f['glyf'][c] = pen.glyph(); f['hmtx'][c] = (200, 5); f['post'].isFixedPitch = 0
f.save('GrusDots-Regular.ttf'); print('dots drawn', len(dot))
