/* gzip / zlib / raw deflate -> buf_t. 0 ok, -1 damaged (what came out so far is kept) */
typedef struct { const uint8_t *p, *e; uint32_t b; int n; } ibits;
static int ib(ibits *s, int k) { while (s->n < k) { if (s->p >= s->e) return -1; s->b |= (uint32_t)*s->p++ << s->n; s->n += 8; } int v = (int)(s->b & ((1u << k) - 1)); s->b >>= k; s->n -= k; return v; }
typedef struct { uint16_t cnt[16], sym[288], fast[512]; } ihuff;	/* fast: 9 bits -> sym << 4 | length */
static void ihmake(ihuff *h, const uint8_t *len, int n) {
    uint16_t of[16]; memset(h->cnt, 0, sizeof h->cnt); memset(h->fast, 0, sizeof h->fast); for (int i = 0; i < n; i++) h->cnt[len[i]]++; h->cnt[0] = 0;
    of[1] = 0; for (int i = 1; i < 15; i++) of[i + 1] = (uint16_t)(of[i] + h->cnt[i]); for (int i = 0; i < n; i++) if (len[i]) h->sym[of[len[i]]++] = (uint16_t)i;
    int code = 0, k = 0; for (int l = 1; l <= 9; l++) { for (int i = 0; i < h->cnt[l]; i++, code++, k++) { int r = 0; for (int j = 0; j < l; j++) r |= (code >> j & 1) << (l - 1 - j); for (int f = r; f < 512; f += 1 << l) h->fast[f] = (uint16_t)(h->sym[k] << 4 | l); } code <<= 1; }
}
static int ihdec(ibits *s, const ihuff *h) {
    while (s->n < 15 && s->p < s->e) { s->b |= (uint32_t)*s->p++ << s->n; s->n += 8; }
    int f = h->fast[s->b & 511]; if (f && (f & 15) <= s->n) { s->b >>= f & 15; s->n -= f & 15; return f >> 4; }
    int code = 0, first = 0, idx = 0; for (int l = 1; l <= 15; l++) { if (s->n < 1) return -1; code |= (int)(s->b & 1); s->b >>= 1; s->n--; int c = h->cnt[l]; if (code - c < first) return h->sym[idx + code - first]; idx += c; first = (first + c) << 1; code <<= 1; } return -1;
}
static int inflate_buf(const char *in, size_t n, buf_t *o, size_t max) {
    static const uint16_t lb[] = {3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258}, db[] = {1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577};
    static const uint8_t le[] = {0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0}, de[] = {0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13}, ord[] = {16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15};
    ibits s = { (const uint8_t *)in, (const uint8_t *)in + n, 0, 0 };
    if (n > 18 && s.p[0] == 0x1f && s.p[1] == 0x8b) { int f = s.p[3]; s.p += 10; if (f & 4) s.p += 2 + s.p[0] + s.p[1] * 256; if (f & 8) { while (s.p < s.e && *s.p) s.p++; s.p++; } if (f & 16) { while (s.p < s.e && *s.p) s.p++; s.p++; } if (f & 2) s.p += 2; if (s.p >= s.e) return -1; }
    else if (n > 2 && (s.p[0] & 15) == 8 && (s.p[0] * 256 + s.p[1]) % 31 == 0) s.p += 2;
    ihuff *L = malloc(sizeof *L), *D = malloc(sizeof *D); int last, bad = 0;
    do {
        last = ib(&s, 1); int t = ib(&s, 2); if (last < 0 || t < 0) { bad = 1; break; }
        if (t == 0) { s.p -= s.n / 8; s.n = 0; s.b = 0; if (s.e - s.p < 4) { bad = 1; break; } size_t l = s.p[0] | s.p[1] << 8; s.p += 4; if (l > (size_t)(s.e - s.p)) { l = (size_t)(s.e - s.p); bad = 1; } if (buf_add(o, s.p, l)) bad = 1; s.p += l; continue; }
        uint8_t ln[320]; if (t == 1) { int i = 0; for (; i < 144; i++) ln[i] = 8; for (; i < 256; i++) ln[i] = 9; for (; i < 280; i++) ln[i] = 7; for (; i < 288; i++) ln[i] = 8; ihmake(L, ln, 288); for (i = 0; i < 30; i++) ln[i] = 5; ihmake(D, ln, 30); }
        else if (t == 2) { int hl = ib(&s, 5) + 257, hd = ib(&s, 5) + 1, hc = ib(&s, 4) + 4; if (hl < 257 || hd < 1 || hc < 4 || hl > 286) { bad = 1; break; } memset(ln, 0, sizeof ln); for (int i = 0; i < hc; i++) ln[ord[i]] = (uint8_t)ib(&s, 3); ihmake(L, ln, 19); memset(ln, 0, sizeof ln);
            for (int i = 0; i < hl + hd; ) { int y = ihdec(&s, L); if (y < 0) { bad = 1; break; } if (y < 16) { ln[i++] = (uint8_t)y; continue; } int v = 0, r; if (y == 16) { if (!i) { bad = 1; break; } v = ln[i - 1]; r = 3 + ib(&s, 2); } else if (y == 17) r = 3 + ib(&s, 3); else r = 11 + ib(&s, 7); if (i + r > hl + hd) { bad = 1; break; } while (r--) ln[i++] = (uint8_t)v; }
            if (bad) break; ihmake(L, ln, hl); ihmake(D, ln + hl, hd); }
        else { bad = 1; break; }
        for (;;) { int y = ihdec(&s, L); if (y < 0) { bad = 1; break; } if (y == 256) break; if (o->n + 260 > o->cap && buf_grow(o, 65536)) { bad = 1; break; } if (y < 256) { o->p[o->n++] = (char)y; continue; }
            y -= 257; if (y > 28) { bad = 1; break; } int l = lb[y] + ib(&s, le[y]), z = ihdec(&s, D); if (z < 0 || z > 29) { bad = 1; break; } size_t d = db[z] + (size_t)ib(&s, de[z]); if (d > o->n) { bad = 1; break; } char *q = o->p + o->n; for (int i = 0; i < l; i++) q[i] = q[i - (long)d]; o->n += (size_t)l; }
        if (o->n > max) { bad = 1; break; }
    } while (!last && !bad);
    free(L); free(D); if (o->p) o->p[o->n] = 0; return bad ? -1 : 0;
}
