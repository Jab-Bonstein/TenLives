#!/usr/bin/env python3
"""The fonts of the Mac this runs on, for TenLives' web pages: web sites count on the fonts every Mac has today, and Mac OS X 10.0 has few of them.
   mac_fonts.py OUTDIR [--from DIR ...]     (default: /System/Library/Fonts and its Supplemental folder)
Every face becomes a small plain font file with only what WebBridge and its Internet Explorer add-on read; OUTDIR/index lists them:
   name|lowest weight|highest weight|italic|file      name: lower case; the family, and each face under its own full and PostScript name
Nothing of this is part of TenLives itself: the user's Mac makes it, for the user's own drive."""
import array, mmap, os, struct, sys
KEEP = {b'cmap', b'head', b'hhea', b'hmtx', b'maxp', b'OS/2', b'glyf', b'loca', b'CFF ', b'GPOS', b'GSUB', b'kern', b'kerx', b'fvar', b'avar', b'gvar', b'HVAR', b'trak', b'name', b'STAT'}
SKIP = ('lastresort', 'stheiti', 'heiti ', 'decotype', 'neoi-', 'gothic neoi', 'adaptive', '.sf camera', 'keyboard', 'apple color emoji', 'braille', 'aquakana', '.aqua kana', 'adt numeric', 'gb18030', 'nisc', 'mm]', 'times lt mm', 'helvetica lt mm')
u16 = lambda d, o: struct.unpack_from('>H', d, o)[0]
u32 = lambda d, o: struct.unpack_from('>I', d, o)[0]


def tables(d, o):
    return {d[o + 12 + 16 * i:o + 16 + 16 * i]: (u32(d, o + 20 + 16 * i), u32(d, o + 24 + 16 * i)) for i in range(u16(d, o + 4))}


def names(d, t):
    o, _ = t[b'name']; r = {}; so = o + u16(d, o + 4)
    for i in range(u16(d, o + 2)):
        pl, en, la, ni, ln, of = struct.unpack_from('>6H', d, o + 6 + 12 * i); b = d[so + of:so + of + ln]
        if pl == 3 and la == 0x409: r[ni] = b.decode('utf-16-be', 'replace')
        elif pl == 1 and en == 0 and la == 0: r.setdefault(ni, b.decode('mac_roman'))
        elif pl == 0: r.setdefault(ni, b.decode('utf-16-be', 'replace'))
    return r


def words(b):			# the sum of big-endian words, as every table of a font file has it
    q = array.array('I', bytes(b)); q.byteswap(); return sum(q)


def pack(path, d, o, t):
    """in pieces of 256 KB: some of these files have 100 MB and more"""
    tags = sorted(k for k in t if k in KEEP); n = len(tags) + 1; p = 12 + 16 * n; b = 1; STEP = 1 << 18
    while b * 2 <= n: b *= 2
    post = struct.pack('>IIhhIIIII', 0x30000, 0, 0, 0, 0, 0, 0, 0, 0); dirs = []
    with open(path, 'wb') as f:
        f.write(bytes(p))
        for k in sorted(tags + [b'post']):
            v, a, ln = (post, 0, len(post)) if k == b'post' and k not in tags else (d, *t[k]); s = 0; ln = max(0, min(ln, len(v) - a))
            for q in range(a, a + ln, STEP):
                c = v[q:min(q + STEP, a + ln)]; c += b'\0' * (-len(c) % 4); s += words(c); f.write(c)
            dirs.append(k + struct.pack('>3I', s & 0xffffffff, p, ln)); p += ln + -ln % 4
        f.seek(0); f.write(d[o:o + 4] + struct.pack('>4H', n, b * 16, b.bit_length() - 1, (n - b) * 16) + b''.join(dirs))
    return p


def main():
    a = sys.argv[1:]; out = a[0]; src = a[2:] if len(a) > 2 and a[1] == '--from' else ['/System/Library/Fonts', '/System/Library/Fonts/Supplemental']
    os.makedirs(out, exist_ok=True); idx = []; seen = set(); total = nf = 0
    size = {(f, n): os.path.getsize(os.path.join(f, n)) for f in src for n in os.listdir(f) if n.lower().endswith(('.ttf', '.ttc', '.otf'))}; whole = max(1, sum(size.values())); done = 0
    for folder in src:
        for fn in sorted(os.listdir(folder)):
            print('@%d %d' % (done, whole), flush=True); done += size.get((folder, fn), 0)
            if not fn.lower().endswith(('.ttf', '.ttc', '.otf')): continue
            g = open(os.path.join(folder, fn), 'rb'); d = mmap.mmap(g.fileno(), 0, access=mmap.ACCESS_READ); g.close(); offs = [u32(d, 12 + 4 * i) for i in range(u32(d, 8))] if d[:4] == b'ttcf' else [0]; same = {}
            for o in offs:
                try:
                    t = tables(d, o); nm = names(d, t)
                    if not (b'glyf' in t or b'CFF ' in t) or b'cmap' not in t or b'hmtx' not in t: continue
                    fam = nm.get(16, nm.get(1, '')); full = nm.get(4, fam); ps = nm.get(6, '')
                    if any(s in (fam + ' ' + full + ' ' + ps).lower() for s in SKIP): continue
                    osw, wdt, sel = (u16(d, t[b'OS/2'][0] + 4), u16(d, t[b'OS/2'][0] + 6), u16(d, t[b'OS/2'][0] + 62)) if b'OS/2' in t else (400, 5, 0)
                    mst = u16(d, t[b'head'][0] + 44); sub = (nm.get(17, nm.get(2, '')) + ' ' + full).lower()
                    it = int(bool(sel & 1 or sel & 512 or mst & 2 or 'italic' in sub or 'oblique' in sub)); w = osw if osw >= 100 else 700 if mst & 1 else 400
                    for k, v in (('ultralight', 100), ('ultra light', 100), ('hairline', 100), ('extralight', 200), ('thin', 100 if 'neue' in full.lower() or 'thin' in sub else w), ('demi bold', 600), ('demibold', 600), ('semibold', 600), ('extrabold', 800), ('heavy', 800), ('black', 900)):
                        if k in sub and 'marker' not in full.lower(): w = v; break
                    if mst & 1 and w < 600: w = 700
                    lo = hi = min(w, 1000)
                    if b'fvar' in t:
                        f = t[b'fvar'][0]; ax = f + u16(d, f + 4)
                        for i in range(u16(d, f + 8)):
                            if d[ax + 20 * i:ax + 20 * i + 4] == b'wght': lo, hi = u32(d, ax + 20 * i + 4) >> 16, u32(d, ax + 20 * i + 12) >> 16
                    if hi < 50 or lo == hi and b'fvar' in t and b'gvar' in t: lo = hi = min(max(w, 100), 1000)
                    key = (t.get(b'glyf', t.get(b'CFF ')), t[b'cmap'] if len(d) < 3000000 else 0)
                    if key in same and same[key][1] == (lo, it): f = same[key][0]		# the same letters under another name
                    else:
                        f = ''.join(c for c in (ps or full) if c.isalnum() or c in '-_') + '.ttf'
                        if f.lower() in seen: continue
                        total += pack(os.path.join(out, f), d, o, t); seen.add(f.lower()); same[key] = (f, (lo, it)); nf += 1
                    narrow = wdt < 5 or 'condensed' in full.lower() or 'narrow' in full.lower()
                    fl = fam.lower()
                    if narrow and 'condensed' not in fl and 'narrow' not in fl: fl += ' condensed'
                    for n in {fl: 0, full.lower(): 1, ps.lower(): 1}.items():
                        if n[0] and '|' not in n[0]: idx.append((n[0], lo, hi, it, f))
                except (KeyError, struct.error, IndexError) as e: print('skipped', fn, o, repr(e), file=sys.stderr)
    with open(os.path.join(out, 'index'), 'w', encoding='utf8') as g: g.write(''.join('%s|%d|%d|%d|%s\n' % x for x in sorted(set(idx))))
    print('%d faces, %d names, %.0f MB' % (nf, len(set(x[0] for x in idx)), total / 1e6))


main()
