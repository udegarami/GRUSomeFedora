#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Make LANG.words for the keyboard from: LANG.base/.more (Android word lists, sorted by use), LANG.subs (word counts of film subtitles),
TAT.tsv.bz2 (Tatoeba sentences: everyday language, word pairs).  mkwords.py WLDIR TATDIR LANG TAT OUTDIR
Format: '#words 1 LANG N M', N lines 'word<TAB>-100*ln(p)' with the most used first, '#pairs', M lines 'INDEX OF THE WORD BEFORE<TAB>index:-100*ln(p|before) ...'"""
import bz2, collections, math, os, re, sys, unicodedata
wl, tat, lang, tc, out = sys.argv[1:6]; N = 150000
def combined(path, limit):
    r = []
    if os.path.exists(path):
        for l in open(path, encoding='utf8', errors='replace'):
            if l.startswith(' word='):
                p = l.strip().split(','); w = p[0][5:]; r.append((w, 'offensive' in l or 'f=0' in p[1:2]))
                if len(r) >= limit: break
    return r
ok = re.compile(r"^[^\W\d_]([^\W\d_]|['’\-·](?=[^\W\d_]))*'?$")
MARKS = re.compile('[\u0640\u064b-\u0652\u0670]')     # Arabic vowel signs are not written in everyday text
norm = lambda s: MARKS.sub('', unicodedata.normalize('NFC', s.replace('’', "'")))
base = [(norm(w), o) for w, o in combined(f'{wl}/{lang}.base', 400000)]; more = [(norm(w), o) for w, o in combined(f'{wl}/{lang}.more', 400000)]
bad = {w for w, o in base if o}
p = collections.defaultdict(float); src = 0
def zipf(lst, weight):
    seen = set(); i = 0
    for w, _ in lst:
        if w in seen or not ok.match(w): continue
        seen.add(w); i += 1; p[w] += weight * 0.09 / (i + 3)
have = {w for w, _ in base} | {w for w, _ in more}; low = collections.defaultdict(list)
for lst in (base, more):
    for w, _ in lst:
        if w not in low[w.lower()]: low[w.lower()].append(w)
# sentences: counts with the case as written, the first word of a sentence only if it is written like that elsewhere
NAMES = {'tom', 'tomo', 'toma', 'tomek', 'mary', 'maria', 'marie', 'mária', 'том', 'тома', 'мэри', 'мері', 'том', 'мария', 'τομ', 'boston', 'tomás', 'tomas', 'tomi', 'mari', 'توم', 'ماري', 'سامي', 'زيري', 'ليلى', 'لليلى', 'ياني', 'فاضل', 'ريمة', 'سكورة', 'مينا'}
uni, bi = collections.Counter(), collections.Counter(); ns = 0; tok = re.compile(r"[^\W\d_]+(?:['’\-·][^\W\d_]+)*'?|[.!?,;:؟،؛]")
f = f'{tat}/{tc}.tsv.bz2'
if os.path.exists(f):
    for l in bz2.open(f, 'rt', encoding='utf8'):
        s = l.rstrip('\n').split('\t')[-1]; ns += 1; prev = '<s>'
        if ns > 900000: break
        for t in tok.findall(norm(s)):
            if t in '.!?؟': prev = '<s>'; continue
            if t in ',;:،؛': prev = None; continue
            if prev == '<s>' and t[0].isupper():
                c = low.get(t.lower()); t = (t.lower() if c and t.lower() in c and (lang != 'de' or c.index(t.lower()) < 2) else c[0] if c else t.lower()) if t != 'I' else t
            if t.lower() in NAMES: prev = None; continue      # the usual names in these sentences
            uni[t] += 1; uni['<s>'] += prev == '<s>'
            if prev: bi[(prev, t)] += 1
            prev = t
    uni['<s>'] = uni['<s>'] or 1
tot = sum(v for k, v in uni.items() if k != '<s>') or 1
subs = {}
if os.path.exists(f'{wl}/{lang}.subs'):
    for l in open(f'{wl}/{lang}.subs', encoding='utf8'):
        w, c = l.rsplit(' ', 1); subs[norm(w)] = int(c)
st = sum(subs.values()) or 1
W = {'subs': .4 if subs else 0, 'tat': .3 if ns > 20000 else .1 if ns > 2000 else 0}; r = 1 - W['subs'] - W['tat']
zipf(base, r * (.6 if more else 1)); zipf(more, r * (.4 if base else 1))
# spoken counts are lower case: share them between the ways of writing the word
for w, c in subs.items():
    if not ok.match(w) or (len(w) == 1 and w not in have): continue
    forms = low.get(w)
    if not forms:
        if uni.get(w, 0) > 5: forms = [w]
        else: continue
    t = sum(uni[x] + .01 for x in forms) if ns else 0; b = sum(p[x] for x in forms) or 1
    for x in forms: p[x] += W['subs'] * c / st * ((uni[x] + .01) / t if t > 3 else p[x] / b)
for w, c in uni.items():
    if ok.match(w) and (w in have or c > 8): p[w] += W['tat'] * c / tot
if lang.startswith('en'):   # the lists cut "don't" into two pieces
    for a in ("t", "s", "ll", "re", "ve", "d", "m"): p.pop(a, None)
for w in bad & set(p): p[w] *= .02
for w in list(p):           # forms that differ only in case and hardly ever occur
    c = low.get(w.lower(), ()); m = max((p[x] for x in c if x in p), default=0)
    if p[w] < .04 * m: del p[w]
if lang != 'de':            # capital letters from the start of sentences and headings
    for w in list(p):
        l = w.lower()
        if w != l and l in p and w in p and p[l] > .25 * p[w] and w != 'I': p[l] += p.pop(w)
top = sorted(p, key=p.get, reverse=True)[:N]; idx = {w: i for i, w in enumerate(top)}; s = sum(p[w] for w in top)
pairs = collections.defaultdict(list)
for (a, b), c in bi.items():
    if c >= 3 and b in idx and (a in idx or a == '<s>') and c / uni[a] > 1.5 * p[b] / s: pairs[a].append((c / uni[a], idx[b]))
if ns < 20000:              # few sentences: the Android lists name the three most common words that follow
    cur = None; R = {1: .02, 2: .012, 3: .008}
    for n in ('more', 'base'):
        if os.path.exists(f'{wl}/{lang}.{n}') and not any(k != '<s>' for k in pairs):
            for l in open(f'{wl}/{lang}.{n}', encoding='utf8', errors='replace'):
                if l.startswith(' word='): cur = norm(l.split(',')[0][6:])
                elif l.startswith('  bigram=') and cur in idx:
                    b, q = l[9:].strip().split(',f='); b = norm(b)
                    if b in idx and q in '123': pairs[cur].append((R[int(q)], idx[b]))
lp = lambda x: min(9999, round(-100 * math.log(x)))
os.makedirs(out, exist_ok=True); L = []; np = 0
for a in sorted(pairs, key=lambda a: -1 if a == '<s>' else idx[a]):
    q = sorted(pairs[a], reverse=True)[:400]; np += len(q); L.append(('%d' % (-1 if a == '<s>' else idx[a])) + '\t' + ' '.join('%d:%d' % (b, lp(x)) for x, b in q))
with open(f'{out}/{lang}.words', 'w', encoding='utf8') as o:
    o.write(f'#words 1 {lang} {len(top)} {len(L)}\n'); o.writelines(f'{w}\t{lp(p[w] / s)}\n' for w in top); o.write('#pairs\n'); o.writelines(x + '\n' for x in L)
print(lang, 'words', len(top), 'pairs', np, 'sentences', ns, 'KB', os.path.getsize(f'{out}/{lang}.words') // 1024, top[:12])
