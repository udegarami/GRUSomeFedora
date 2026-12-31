#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Make ar_MA.words, the Arabic of Morocco: the Arabic list and Darija half and half.
mkary.py ARYWIKI.xml.bz2 SEED.jsonl TATOEBA.tsv.bz2 EVERYDAY.txt AR.words OUT.words [check]
ARYWIKI: dumps.wikimedia.org/arywiki (CC BY-SA 4.0), SEED: OLDI Seed, ary_Arab (CC BY-SA 4.0), TATOEBA: ary sentences (CC BY 2.0),
EVERYDAY: words people use when they talk, which an encyclopedia lacks (own list, most used first; '#first': how messages begin).  check: leave a tenth of the texts and Tatoeba out"""
import bz2, collections, html, json, math, re, sys, unicodedata
wiki, seedf, tatf, everyday, arf, out = sys.argv[1:7]; check = 'check' in sys.argv[7:]; N = 150000
MARKS = re.compile('[\u0640\u064b-\u0652\u0670\u200c-\u200f]')
norm = lambda s: MARKS.sub('', unicodedata.normalize('NFC', s))
L = '\u0621-\u063a\u0641-\u064a\u067e\u0686\u06a4\u06a5\u06a8\u06ad\u06af\u0763'
tok = re.compile(f'[{L}]+|[.!?؟,;:،؛]'); ok = re.compile(f'^[{L}]+$')
def pages(path):
    buf = None; ns = '0'
    for l in bz2.open(path, 'rt', encoding='utf8'):
        if '<ns>' in l: ns = re.search(r'<ns>(\d+)', l).group(1)
        i = l.find('<text')
        if i >= 0: buf = []; l = l[l.find('>', i) + 1:]
        if buf is not None:
            j = l.find('</text>'); buf.append(l if j < 0 else l[:j])
            if j >= 0:
                if ns == '0': yield html.unescape(''.join(buf))
                buf = None
def clean(t):
    for _ in range(4): t = re.sub(r'\{\{[^{}]*\}\}', ' ', t)
    t = re.sub(r'\{\|.*?\|\}', ' ', t, flags=re.S); t = re.sub(r'<ref[^>]*/>|<ref.*?</ref>|<!--.*?-->|<[^>]+>', ' ', t, flags=re.S)
    t = re.sub(r'\[\[(?:تصنيف|فيشي|ملف|[Ff]ile|[Cc]ategory|[Ii]mage)[^\]]*\]\]', ' ', t); t = re.sub(r'\[\[[^\]|]*\|([^\]]*)\]\]', r'\1', t); t = re.sub(r'\[\[|\]\]|\'\'+', '', t)
    return re.sub(r'https?://\S+|^[*#|!=].*$', ' ', t, flags=re.M)
def words(s): return tok.findall(norm(s))
texts, held = [], []
for i, t in enumerate(pages(wiki)):
    if not t.lstrip().lower().startswith(('#redirect', '#تحويل')): (held if check and i % 10 == 0 else texts).extend(('w', words(s)) for s in re.split(r'(?<=[.!?؟])|\n', clean(t)))
for i, l in enumerate(open(seedf, encoding='utf8')): (held if check and i % 10 == 0 else texts).append(('s', words(json.loads(l)['text'])))
tat = [words(l.rstrip('\n').split('\t')[-1]) for l in bz2.open(tatf, 'rt', encoding='utf8')]
if not check: texts += [('s', w) for w in tat]
# Thousands of articles about villages are the same text with other names. A word counts once for every pair of words around it,
# where all rare words (names) are the same.
freq = collections.Counter(x for _, w in texts for x in w); common = {x for x, _ in freq.most_common(1500)}; r = lambda x: x if x in common or x[0] == '<' else '<r>'
ctx = collections.defaultdict(set); bi = collections.defaultdict(set); uni = collections.Counter()
for kind, w in texts:
    if sum(ok.match(x) is not None for x in w) < 3: continue
    w = ['<s>'] + w + ['</s>']
    for a, b, c in zip(w, w[1:], w[2:]):
        if not ok.match(b): continue
        h = hash((r(a), r(c))); ctx[b].add(h); uni[b] += 1
        a = '<s>' if a in '.!?؟' else a
        if a == '<s>' or ok.match(a): bi[(a, b)].add(hash((a, c)) if a == '<s>' else r(c))
cnt = {w: len(s) for w, s in ctx.items()}; tot = sum(cnt.values())
own = [l.strip() for l in open(everyday, encoding='utf8') if l.strip() and l[0] != '#']; first = next(l[6:].split() for l in open(everyday, encoding='utf8') if l.startswith('#first ')); own = list(dict.fromkeys(x for l in own for x in l.split()))
bad = [w for w in own if not ok.match(w)]; assert not bad, bad
ar, npairs = {}, collections.defaultdict(list); names = []; part = 0
for l in open(arf, encoding='utf8'):
    if l[0] == '#': part = 1 if l.startswith('#words') else 2; continue
    a, b = l.rstrip('\n').split('\t')
    if part == 1: names.append(a); ar[a] = math.exp(-int(b) / 100)
    else: npairs['<s>' if a == '-1' else names[int(a)]] = [(names[int(x.split(':')[0])], math.exp(-int(x.split(':')[1]) / 100)) for x in b.split()]
p = collections.defaultdict(float)
for w, x in ar.items(): p[w] += .5 * x
for w, c in cnt.items():
    if len(w) > 1 or w in ('ف', 'و', 'ب', 'ل', 'د', 'ا'):
        if c >= 3 or w in ar: p[w] += .4 * c / tot
h = sum(1 / (i + 20) for i in range(len(own)))
for i, w in enumerate(own): p[w] += .1 / (i + 20) / h
top = sorted(p, key=p.get, reverse=True)[:N]; idx = {w: i for i, w in enumerate(top)}; s = sum(p[w] for w in top)
pairs = collections.defaultdict(dict)
for a, l in npairs.items():
    if a == '<s>' or a in idx:
        k = 1 if a == '<s>' else .5 * ar[a] / p[a]          # how much of the use of this word is standard Arabic
        for b, x in l:
            if b in idx: pairs[a][b] = (.3 if a == '<s>' else k) * x
starts = sum(len(v) for (a, b), v in bi.items() if a == '<s>'); follow = collections.Counter()
for (a, b), v in bi.items(): follow[a] += len(v)
for (a, b), v in bi.items():
    if len(v) >= 3 and b in idx and (a in idx or a == '<s>'):
        k = .3 if a == '<s>' else 1 - .5 * ar.get(a, 0) / p[a]; pairs[a][b] = pairs[a].get(b, 0) + k * len(v) / follow[a]
hf = sum(1 / (i + 3) for i in range(len(first)))
for i, b in enumerate(first): pairs['<s>'][b] = pairs['<s>'].get(b, 0) + .4 / (i + 3) / hf
lp = lambda x: max(1, min(9999, round(-100 * math.log(x)))); O = []; n = 0
for a in sorted(pairs, key=lambda a: -1 if a == '<s>' else idx[a]):
    q = sorted(((x, idx[b]) for b, x in pairs[a].items() if x > 1.5 * p[b] / s), reverse=True)[:400]
    if q: n += len(q); O.append(('%d' % (-1 if a == '<s>' else idx[a])) + '\t' + ' '.join('%d:%d' % (b, lp(x)) for x, b in q))
with open(out, 'w', encoding='utf8') as o:
    o.write(f'#words 1 ar_MA {len(top)} {len(O)}\n'); o.writelines(f'{w}\t{lp(p[w] / s)}\n' for w in top); o.write('#pairs\n'); o.writelines(x + '\n' for x in O)
print('words', len(top), 'pairs', n, 'after', len(O), 'words; new against the Arabic list', sum(w not in ar for w in top), '; own words nobody else has', [w for w in own if w not in cnt and w not in ar])
print(' '.join(top[:150]))
if check:
    q = {w: p[w] / s for w in top}; std = sum(ar.values())
    def test(name, ws):
        ws = [w for l in ws for w in l if ok.match(w)]
        for n, d in (('Arabic list', {w: x / std for w, x in ar.items()}), ('ar_MA', q)):
            r = {w: i for i, w in enumerate(sorted(d, key=d.get, reverse=True))}
            print(f'  {name:26} {n:12} known {100 * sum(w in d for w in ws) / len(ws):5.1f} %   among the 2000 most used {100 * sum(r.get(w, 9e9) < 2000 for w in ws) / len(ws):5.1f} %   bits per word {-sum(math.log2(d.get(w, 1e-7)) for w in ws) / len(ws):5.2f}')
    test('everyday (Tatoeba)', tat); test('texts left out: seed', [w for k, w in held if k == 's']); test('texts left out: Wikipedia', [w for k, w in held if k == 'w'])
    import random
    a = [words(l.rstrip('\n').split('\t')[-1]) for l in bz2.open(re.sub(r'ary(?=[^/]*$)', 'ara', tatf), 'rt', encoding='utf8')]; random.seed(1); test('standard Arabic (Tatoeba)', random.sample(a, 4000))
