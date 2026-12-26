/* obj.c: generated code as an i386 Mach-O object, the kind tools/ld386.py links (one section, one symbol for every function). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gen.h"
#include "obj.h"

typedef struct { char *p; uint32_t n, cap; } Buf;
static void put(Buf *b, const void *d, uint32_t n) { if (b->n + n > b->cap) { b->cap = (b->n + n) * 2; b->p = realloc(b->p, b->cap); if (!b->p) { perror("obj"); exit(1); } } memcpy(b->p + b->n, d, n); b->n += n; }
static int by_addr(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }

int obj_keep_calls;	/* duel.c wants to see every call, also those inside the object */

int write_object(const char *path, Out *o) {
    /* the functions of this object by address, to resolve calls between them right here */
    typedef struct { uint32_t addr, off; } S; S *own = (S *)o->sym; qsort(own, o->nsym, sizeof *own, by_addr);
    uint32_t *ext = NULL, next = 0, cap = 0; Rel *rel = o->rel;
    uint32_t keep = 0;
    for (uint32_t k = 0; k < o->nrel; k++) {
        Rel r = rel[k]; uint32_t kind = r.sym & 3; int32_t v; memcpy(&v, o->code + r.off, 4);
        if (kind == SK_LOCAL) {
            uint32_t at = o->local[r.sym >> 2];
            if (r.kind == R_CALL) { v += (int32_t)(at - (r.off + 4)); memcpy(o->code + r.off, &v, 4); continue; }
            v += (int32_t)at; memcpy(o->code + r.off, &v, 4); rel[keep++] = r; continue;	/* an address in this section */
        }
        if (kind == SK_FN && !obj_keep_calls) { S *s = bsearch(&r.sym, own, o->nsym, sizeof *own, by_addr); if (s) { v += (int32_t)(s->off - (r.off + 4)); memcpy(o->code + r.off, &v, 4); continue; } }
        if (r.kind == R_CALL) { v = -(int32_t)(r.off + 4); memcpy(o->code + r.off, &v, 4); }	/* what i386 objects have there */
        if (next == cap) { cap = cap ? cap * 2 : 1024; ext = realloc(ext, cap * 4); if (!ext) { perror("obj"); return 1; } }
        ext[next++] = r.sym; rel[keep++] = r;
    }
    o->nrel = keep; if (next) qsort(ext, next, 4, by_addr); uint32_t u = 0; for (uint32_t k = 0; k < next; k++) if (!u || ext[u - 1] != ext[k]) ext[u++] = ext[k]; next = u;
    Buf sy = { 0 }, st = { 0 }; char name[64]; put(&st, "", 1);
    struct nl { uint32_t strx; uint8_t type, sect; int16_t desc; uint32_t value; } e;
    for (uint32_t k = 0; k < o->nsym; k++) { e = (struct nl){ st.n, 0x0F, 1, 0, own[k].off }; int n = snprintf(name, sizeof name, "_F_%08x", own[k].addr); put(&st, name, (uint32_t)n + 1); put(&sy, &e, 12); }
    for (uint32_t k = 0; k < next; k++) {
        uint32_t s = ext[k]; int n;
        if ((s & 3) == SK_RT) n = snprintf(name, sizeof name, "%s", rt_names[s >> 2]); else n = snprintf(name, sizeof name, "_%c_%08x", (s & 3) == SK_PATCH ? 'P' : 'F', s & ~3u);
        e = (struct nl){ st.n, 0x01, 0, 0, 0 }; put(&st, name, (uint32_t)n + 1); put(&sy, &e, 12);
    }
    while (st.n & 3) put(&st, "", 1);
    uint32_t text = 28 + 56 + 68 + 24, size = (o->len + 15) & ~15u, reloc = text + size, symoff = reloc + 8 * o->nrel, stroff = symoff + sy.n;
    uint32_t h[] = { 0xFEEDFACE, 7, 3, 1, 2, 56 + 68 + 24, 0,  1, 56 + 68, 0, 0, 0, 0, 0, size, text, size, 7, 7, 1, 0 };
    char sect[68] = "__text"; memcpy(sect + 16, "__TEXT", 6); uint32_t f[] = { 0, size, text, 4, reloc, o->nrel, 0x80000400u, 0, 0 }; memcpy(sect + 32, f, 36);
    uint32_t lc[] = { 2, 24, symoff, o->nsym + next, stroff, st.n };
    FILE *fp = fopen(path, "wb"); if (!fp) { perror(path); return 1; }
    fwrite(h, 1, sizeof h, fp); fwrite(sect, 1, 68, fp); fwrite(lc, 1, sizeof lc, fp); fwrite(o->code, 1, o->len, fp); for (uint32_t k = o->len; k < size; k++) fputc(0x90, fp);
    for (uint32_t k = 0; k < o->nrel; k++) {
        uint32_t w[2] = { rel[k].off, 0 };
        if ((rel[k].sym & 3) == SK_LOCAL) w[1] = 1 | 2u << 25;			/* section 1, 4 bytes, absolute */
        else { uint32_t *s = bsearch(&rel[k].sym, ext, next, 4, by_addr); w[1] = (o->nsym + (uint32_t)(s - ext)) | 2u << 25 | 1u << 27; if (rel[k].kind == R_CALL) w[1] |= 1u << 24; }
        fwrite(w, 1, 8, fp);
    }
    fwrite(sy.p, 1, sy.n, fp); fwrite(st.p, 1, st.n, fp); int bad = ferror(fp) | fclose(fp); free(ext); free(sy.p); free(st.p); return bad;
}
