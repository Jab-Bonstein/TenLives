/* web fonts (WOFF, WOFF2, plain TrueType / OpenType) -> a font file with only the tables wt_font.c reads. Needs wt_brotli.c and
 * int wt_unz(const uint8_t *in, size_t n, uint8_t *out, size_t on): zlib data into exactly on bytes, 0 fine. */
#define WR16(p) ((unsigned)(p)[0] << 8 | (p)[1])
#define WR32(p) ((uint32_t)(p)[0] << 24 | (uint32_t)(p)[1] << 16 | (uint32_t)(p)[2] << 8 | (p)[3])
static void ww16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void ww32(uint8_t *p, uint32_t v) { ww16(p, v >> 16); ww16(p + 2, v & 0xffff); }
typedef struct { char tag[5]; const uint8_t *d; uint32_t n; uint8_t *own; int xf; } wtab;
#ifdef CHEETAH
static const char wt_need[] = "cmap head hhea hmtx maxp OS/2 glyf loca CFF  GPOS GSUB kern fvar avar gvar HVAR ";
#else	/* a present-day browser (the tests) will not have a font without its name */
static const char wt_need[] = "cmap head hhea hmtx maxp OS/2 glyf loca CFF  GPOS GSUB kern fvar avar gvar HVAR name post STAT ";
#endif
static uint32_t wt_sum(const uint8_t *d, size_t n) { uint32_t s = 0; for (size_t i = 0; i < n; i += 4) { uint32_t v = 0; for (size_t k = 0; k < 4; k++) v = v << 8 | (i + k < n ? d[i + k] : 0); s += v; } return s; }
static uint8_t *wt_pack(wtab *t, int n, uint32_t flavor, size_t *on) {
    for (int i = 1; i < n; i++) { wtab x = t[i]; int j = i; for (; j > 0 && memcmp(t[j - 1].tag, x.tag, 4) > 0; j--) t[j] = t[j - 1]; t[j] = x; }
    int k = 0; size_t z = 12; for (int i = 0; i < n; i++) if (t[i].d && strstr(wt_need, t[i].tag)) { k++; z += 16 + ((t[i].n + 3) & ~3u); } if (k < 5) return 0; uint8_t *o = calloc(1, z + 4); if (!o) return 0; ww32(o, flavor); ww16(o + 4, (unsigned)k); { int b = 1, l = 0; while (b * 2 <= k) { b *= 2; l++; } ww16(o + 6, (unsigned)b * 16); ww16(o + 8, (unsigned)l); ww16(o + 10, (unsigned)(k - b) * 16); } size_t p = 12 + 16 * (size_t)k; int j = 0;
    for (int i = 0; i < n; i++) if (t[i].d && strstr(wt_need, t[i].tag)) { uint8_t *e = o + 12 + 16 * j++; memcpy(e, t[i].tag, 4); ww32(e + 4, wt_sum(t[i].d, t[i].n)); ww32(e + 8, (uint32_t)p); ww32(e + 12, t[i].n); memcpy(o + p, t[i].d, t[i].n); p += (t[i].n + 3) & ~3u; } *on = p; return o;
}
typedef struct { const uint8_t *p, *e; int bad; } wrd;
static unsigned r8(wrd *r) { if (r->p >= r->e) { r->bad = 1; return 0; } return *r->p++; }
static unsigned r16(wrd *r) { unsigned a = r8(r); return a << 8 | r8(r); }
static unsigned r255(wrd *r) { unsigned c = r8(r); return c == 253 ? r16(r) : c == 255 ? r8(r) + 253 : c == 254 ? r8(r) + 506 : c; }
static uint32_t r128(wrd *r) { uint32_t v = 0; for (int i = 0; i < 5; i++) { unsigned c = r8(r); v = v << 7 | (c & 127); if (!(c & 128)) return v; } r->bad = 1; return 0; }
static int glyf_back(const uint8_t *d, uint32_t n, wtab *glyf, wtab *loca, int16_t **xmin, int *ngl) {	/* the packed outlines -> glyf and loca */
    if (n < 36) return -1; unsigned opt = WR16(d + 2); int ng = (int)WR16(d + 4); (void)opt; uint32_t sz[7]; size_t at = 36; wrd s[7]; for (int i = 0; i < 7; i++) { sz[i] = WR32(d + 8 + 4 * i); if (sz[i] > n - at) return -1; s[i].p = d + at; s[i].e = d + at + sz[i]; s[i].bad = 0; at += sz[i]; }
    wrd *nc = &s[0], *np = &s[1], *fl = &s[2], *gl = &s[3], *co = &s[4], *bb = &s[5], *in = &s[6]; const uint8_t *bm = bb->p; size_t bl = 4 * (((size_t)ng + 31) >> 5); if (bl > sz[5]) return -1; bb->p += bl; size_t cap = (size_t)n * 3 + 4096, o = 0; uint8_t *g = malloc(cap), *l = malloc(4 * ((size_t)ng + 1)); int16_t *xm = calloc((size_t)ng + 1, 2); if (!g || !l || !xm) goto bad;
#define ROOM(k) do { if (o + (k) > cap) { cap = (o + (k)) * 2; uint8_t *q_ = realloc(g, cap); if (!q_) goto bad; g = q_; } } while (0)
    for (int i = 0; i < ng; i++) { ww32(l + 4 * i, (uint32_t)o); int c = (int)(int16_t)r16(nc), hb = bm[i >> 3] >> (7 - (i & 7)) & 1; if (nc->bad) goto bad; if (!c) continue; size_t h = o; ROOM(10); o += 10; ww16(g + h, (unsigned)c & 0xffff);
        if (c > 0) { ROOM(2 * (size_t)c + 2); int tot = 0; for (int k = 0; k < c; k++) { tot += (int)r255(np); ww16(g + o, (unsigned)(tot - 1)); o += 2; } if (np->bad || tot > 60000) goto bad; ww16(g + o, 0); o += 2; (void)in;	/* no instructions: nothing here runs them */
            ROOM((size_t)tot * 5); uint8_t *fo = g + o, *xo = fo + tot, *yo; int16_t *dy = malloc((size_t)tot * 2 + 2); if (!dy) goto bad; int x = 0, y = 0, x0 = 32767, y0 = 32767, x1 = -32768, y1 = -32768; const uint8_t *q = gl->p, *qe = gl->e;
            for (int k = 0; k < tot; k++) { unsigned f = r8(fl); int on = !(f >> 7), dx, dyv; f &= 127; int nb = f < 84 ? 1 : f < 120 ? 2 : f < 124 ? 3 : 4; if (q + nb > qe || fl->bad) { free(dy); goto bad; }
#define SG(f, v) ((f) & 1 ? (int)(v) : -(int)(v))
                if (f < 10) { dx = 0; dyv = SG(f, ((f & 14) << 7) + q[0]); } else if (f < 20) { dx = SG(f, (((f - 10) & 14) << 7) + q[0]); dyv = 0; } else if (f < 84) { unsigned b0 = f - 20, b1 = q[0]; dx = SG(f, 1 + (b0 & 0x30) + (b1 >> 4)); dyv = SG(f >> 1, 1 + ((b0 & 0x0c) << 2) + (b1 & 15)); }
                else if (f < 120) { unsigned b0 = f - 84; dx = SG(f, 1 + ((b0 / 12) << 8) + q[0]); dyv = SG(f >> 1, 1 + (((b0 % 12) >> 2) << 8) + q[1]); } else if (f < 124) { dx = SG(f, (q[0] << 4) + (q[1] >> 4)); dyv = SG(f >> 1, ((q[1] & 15) << 8) + q[2]); } else { dx = SG(f, (q[0] << 8) + q[1]); dyv = SG(f >> 1, (q[2] << 8) + q[3]); } q += nb;
                x += dx; y += dyv; if (x < x0) x0 = x; if (x > x1) x1 = x; if (y < y0) y0 = y; if (y > y1) y1 = y; *fo++ = (uint8_t)(on | (dx ? 0 : 16) | (dyv ? 0 : 32)); if (dx) { ww16(xo, (unsigned)dx & 0xffff); xo += 2; } dy[k] = (int16_t)dyv; }
            gl->p = q; r255(gl); yo = xo; for (int k = 0; k < tot; k++) if (dy[k]) { ww16(yo, (unsigned)dy[k] & 0xffff); yo += 2; } free(dy); o = (size_t)(yo - g); if (hb) { for (int k = 0; k < 4; k++) ww16(g + h + 2 + 2 * k, r16(bb)); } else { ww16(g + h + 2, (unsigned)x0 & 0xffff); ww16(g + h + 4, (unsigned)y0 & 0xffff); ww16(g + h + 6, (unsigned)x1 & 0xffff); ww16(g + h + 8, (unsigned)y1 & 0xffff); } }
        else { unsigned f; int ins = 0; for (int k = 0; k < 4; k++) ww16(g + h + 2 + 2 * k, r16(bb)); do { f = r16(co); unsigned gi = r16(co); int nb = (f & 1 ? 4 : 2) + (f & 8 ? 2 : f & 0x40 ? 4 : f & 0x80 ? 8 : 0); if (f & 0x100) ins = 1; ROOM((size_t)nb + 4); ww16(g + o, f & ~0x100u); ww16(g + o + 2, gi); o += 4; while (nb--) g[o++] = (uint8_t)r8(co); if (co->bad) goto bad; } while (f & 0x20); if (ins) r255(gl); }
        if (bb->bad || gl->bad) goto bad; xm[i] = (int16_t)WR16(g + h + 2); ROOM(4); while (o & 3) g[o++] = 0; }
    ww32(l + 4 * ng, (uint32_t)o); glyf->d = glyf->own = g; glyf->n = (uint32_t)o; loca->d = loca->own = l; loca->n = 4 * ((uint32_t)ng + 1); *xmin = xm; *ngl = ng; return 0;
bad: free(g); free(l); free(xm); return -1;
}
static const char wt_tags[] = "cmapheadhheahmtxmaxpnameOS/2postcvt fpgmglyflocaprepCFF VORGEBDTEBLCgasphdmxkernLTSHPCLTVDMXvheavmtxBASEGDEFGPOSGSUBEBSCJSTFMATHCBDTCBLCCOLRCPALSVG sbixacntavarbdatblocbslncvarfdscfeatfmtxfvargvarhstyjustlcarmortmorxopbdproptrakZapfSilfGlatGlocFeatSill";
uint8_t *wt_unwoff(const uint8_t *d, size_t n, size_t *on) {	/* a plain font file, malloc'ed; 0: not a font we can read */
    if (n < 28) return 0; wtab t[64]; memset(t, 0, sizeof t); int nt = 0; uint8_t *r = 0, *u = 0; uint32_t sig = WR32(d); int16_t *xm = 0;
    if (sig == 0x774f4632) { nt = (int)WR16(d + 12); uint32_t cz = WR32(d + 20), fv = WR32(d + 4); if (nt > 64 || fv == 0x74746366) return 0; wrd s = {d + 48, d + n, 0}; size_t tot = 0; uint32_t sz[64]; int gx = -1, lx = -1, hx = -1, hd = -1;
        for (int i = 0; i < nt; i++) { unsigned f = r8(&s); if ((f & 63) == 63) { for (int k = 0; k < 4; k++) t[i].tag[k] = (char)r8(&s); } else memcpy(t[i].tag, wt_tags + 4 * (f & 63), 4); uint32_t ol = r128(&s); int v = f >> 6, gl = !memcmp(t[i].tag, "glyf", 4) || !memcmp(t[i].tag, "loca", 4), xf = gl ? v != 3 : v != 0; t[i].n = ol; t[i].xf = xf; sz[i] = xf ? r128(&s) : ol; if (sz[i] > 40000000) return 0; tot += sz[i]; if (!memcmp(t[i].tag, "glyf", 4)) gx = i; if (!memcmp(t[i].tag, "loca", 4)) lx = i; if (!memcmp(t[i].tag, "hmtx", 4)) hx = i; if (!memcmp(t[i].tag, "head", 4)) hd = i; }
        if (s.bad || tot > 60000000 || cz > (size_t)(s.e - s.p) || !(u = malloc(tot + 16))) return 0; size_t got = 0; if (wt_brotli(s.p, cz, u, tot, &got) || got != tot) goto out; size_t at = 0; for (int i = 0; i < nt; i++) { t[i].d = u + at; if (!t[i].xf) t[i].n = sz[i]; at += sz[i]; }
        int ng = 0; if (gx >= 0 && lx >= 0 && t[gx].xf) { if (hd < 0 || t[hd].n < 54 || glyf_back(t[gx].d, sz[gx], &t[gx], &t[lx], &xm, &ng)) goto out; u[t[hd].d - u + 50] = 0; u[t[hd].d - u + 51] = 1; }
        if (hx >= 0 && t[hx].xf) { int hh = -1, nm = 0; for (int i = 0; i < nt; i++) if (!memcmp(t[i].tag, "hhea", 4)) hh = i; if (hh < 0 || t[hh].n < 36 || !xm) goto out; nm = (int)WR16(t[hh].d + 34); wrd h = {t[hx].d, t[hx].d + sz[hx], 0}; unsigned f = r8(&h); uint8_t *o = malloc(4 * (size_t)nm + 2 * (size_t)(ng > nm ? ng - nm : 0) + 4); if (!o) goto out; for (int i = 0; i < nm; i++) ww16(o + 4 * i, r16(&h)); for (int i = 0; i < nm; i++) ww16(o + 4 * i + 2, f & 1 ? (unsigned)(uint16_t)(i < ng ? xm[i] : 0) : r16(&h)); for (int i = nm; i < ng; i++) ww16(o + 4 * nm + 2 * (i - nm), f & 2 ? (unsigned)(uint16_t)xm[i] : r16(&h)); t[hx].own = o; t[hx].d = o; t[hx].n = (uint32_t)(4 * nm + 2 * (ng > nm ? ng - nm : 0)); }
        r = wt_pack(t, nt, fv, on); }
    else if (sig == 0x774f4646) { nt = (int)WR16(d + 12); if (nt > 64 || 44 + 20 * (size_t)nt > n) return 0; for (int i = 0; i < nt; i++) { const uint8_t *e = d + 44 + 20 * i; memcpy(t[i].tag, e, 4); uint32_t o = WR32(e + 4), c = WR32(e + 8), l = WR32(e + 12); if (o > n || c > n - o || l > 40000000 || !strstr(wt_need, t[i].tag)) continue; t[i].n = l; if (c >= l) { t[i].d = d + o; continue; } if (!(t[i].own = malloc(l + 8)) || wt_unz(d + o, c, t[i].own, l)) goto out; t[i].d = t[i].own; } r = wt_pack(t, nt, WR32(d + 4), on); }
    else if (sig == 0x00010000 || sig == 0x4f54544f || sig == 0x74727565) { nt = (int)WR16(d + 4); if (nt > 64 || 12 + 16 * (size_t)nt > n) return 0; for (int i = 0; i < nt; i++) { const uint8_t *e = d + 12 + 16 * i; memcpy(t[i].tag, e, 4); uint32_t o = WR32(e + 8), l = WR32(e + 12); if (o > n) continue; if (l > n - o) l = (uint32_t)(n - o); t[i].d = d + o; t[i].n = l; } r = wt_pack(t, nt, sig, on); }
out: for (int i = 0; i < nt; i++) free(t[i].own); free(u); free(xm); return r;
}
