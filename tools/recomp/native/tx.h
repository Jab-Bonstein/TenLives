/* tx: the whole translation in one program (Dec 25). Apple's PowerPC file in, finished i386 program out; before, translate.py (Python), clang and
 * ld386.py (Python) did it in turn. image.c reads files, prog.c finds the functions, gen.c writes the code, link.c puts programs together, tx.c runs it all. */
#ifndef TX_H
#define TX_H
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "gen.h"
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int32_t s32;
#define PG 4096u
#define PGUP(x) (((x) + PG - 1) & ~(PG - 1))
void die(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
void *xmalloc(size_t n); void *xcalloc(size_t n, size_t s); void *xrealloc(void *p, size_t n); char *xstrdup(const char *s);
static inline u32 be32(const void *p) { u32 v; memcpy(&v, p, 4); return __builtin_bswap32(v); }
static inline u16 be16(const void *p) { u16 v; memcpy(&v, p, 2); return __builtin_bswap16(v); }
static inline void wbe32(void *p, u32 v) { v = __builtin_bswap32(v); memcpy(p, &v, 4); }
int cmp_u32(const void *a, const void *b);
u32 sort_uniq(u32 *v, u32 n);					/* sorted, each once; the new count */
#define PUSH(v, n, cap, x) do { if ((n) == (cap)) { (cap) = (cap) ? (cap) * 2 : 64; (v) = xrealloc((v), (cap) * sizeof *(v)); } (v)[(n)++] = (x); } while (0)

/* ---- names: every symbol name has one number in the whole run ---- */
u32 name_id(const char *s, size_t len);
const char *name_str(u32 id);
u32 name_count(void);
void names_rank(void);						/* from here on name_rank[]: their alphabetical order */
extern u32 *name_rank, *name_byrank;

/* ---- files ---- */
enum { N_ABS = 2, N_SECT = 0xE, N_INDR = 0xA };
typedef struct { char seg[17], name[17]; u32 addr, size, off, flags, r1, r2; u8 type, code; } Sec;
typedef struct { char name[17]; u32 vm, vs, off, fs; int prot; u32 s0, ns; } Seg;
typedef struct { u32 name, value; u8 type, sect; u16 desc; } Sym;
typedef struct Img {
    char *path, *load, *install; const char *base_name; const u8 *d; size_t n;
    u32 filetype, flags, entry, init, base; u8 has_entry, has_init, pef;
    Seg *seg; u32 nseg; Sec *sec; u32 nsec; Sym *sym; u32 nsym;
    u32 *exp; u32 nexp;						/* the symbols others can see (index into sym), each name once */
    char **dylib; u32 ndylib; const u8 *ind; u32 nind; const u8 *ext; u32 next; const u8 *loc; u32 nloc; u32 symoff, stroff, strsize;
    u32 *rng; u32 nrng;						/* its code: lo, hi, lo, hi ...; symbol stubs belong to it even when not marked as code (translate.py image_code_ranges) */
    u32 *root; u32 nroot;					/* PEF: entry points */
    struct Lib *lib;						/* translated once for all programs */
} Img;
Img *img_open(const char *sysroot, const char *name);		/* NULL: there is no such file; each file is read once */
Img *img_slid(Img *m, u32 delta);
Img *img_pef(const char *path, const char *load, const u8 *raw, size_t n, u32 base, u32 *top);	/* NULL: not a usable container */
extern u32 npef; extern Img **pefs; extern char **pefname; void pef_collect(const char *sysroot, const char *list); u32 pef_bridges(const char *sysroot, char ***out);
const char *lib_path(const char *sysroot, const char *name, char *buf, size_t n);

/* ---- one program (or one library as if it were one) ---- */
typedef struct { u32 vm, size, have; const u8 *p; u8 *own; Img *im; u32 seg, img; } Span;	/* a segment's memory; bytes from `have` on are zero */
typedef struct { Img *im; u32 *dep; u32 ndep; u8 own, shared, same; u32 *stub, *val; u32 nstub, nval; Span *sp; } PImg;	/* own: its code is translated here; same: also its memory is the shared one */
typedef struct { u32 at, e, first, n; } Tab;
typedef struct { u8 fl[16384]; } Flags;				/* one byte for each instruction word of 64 KB */
enum { F_FUNC = 1, F_STRONG = 2, F_STUB = 4, F_SETJ = 8, F_LONGJ = 16, F_NEARJ = 32, F_PATCH = 64 };
typedef struct Work Work;
typedef struct Prog {
    const char *sysroot, *name; PImg *im; u32 nim, imcap; struct { const char *name; u32 at; } *by; u32 nby, bycap; u32 next_bundle;
    Span *span; u32 nspan; u32 last;
    u32 *code; u32 ncode; u32 *own; u32 nown;			/* lo, hi pairs, sorted */
    Flags *fl[65536];
    u32 *missing; u32 nmissing, misscap;
    u32 *stub; u32 nstub;					/* of the code translated here: address, target; sorted */
    u32 *patch; u32 npatch;					/* .cpatch: address, where it may go on (0: nowhere else) */
    u32 *extra; u32 nextra, extracap;				/* entry points found on earlier runs (.roots) */
    u32 *func; u32 nfunc, funccap; u16 *fround;
    u32 *ext; u32 next, extcap;					/* code of others that was reached */
    u32 *sj, nsj, *lj, nlj;
    Work *w;
    /* the plan */
    Fn *fn; u32 nfn, fncap; u32 *pool; Tab *tab; u32 ntab, tabcap; u32 *tabv; u32 ntabv, tabvcap; struct tx_table *ftab; u32 nftab; u64 insns;
    u32 unresolved; u8 *uses;				/* uses: for a program, which libraries it runs the shared translation of */
} Prog;
typedef struct Lib { Img *im; char slug[256]; Prog *p; Out out; u32 base, vs; u32 *extra; u32 nextra, extracap; u32 *vfunc, nvfunc, fnat, exat, nex; struct { u32 off, n; } *piece; } Lib;	/* vfunc: PowerPC address, offset in out.code; sorted. link.c: fnat, exat: where its tables are; piece: its memory in libs.img */
extern Lib *libs; extern u32 nlibs;
Lib *lib_at(u32 a);						/* whose code is this */
void libs_index(void);

Prog *prog_new(const char *sysroot, const char *name);
u32 prog_load(Prog *P, const char *name, int exe);		/* index into im, ~0u: missing */
void prog_add(Prog *P, Img *m);
int pef_add(Prog *P, const char *name, u32 *base);		/* a container of a Mach-O program; base: where the next one goes */
void prog_bind(Prog *P, const u32 *missing, u32 nmissing, int first);	/* memory, imports, stubs; first: only of image 0 */
void prog_own(Prog *P, int all);				/* which images are translated here: those that are not shared (all: image 0 only, for a library) */
void prog_discover(Prog *P);
void prog_plan(Prog *P);
void prog_free(Prog *P);
void prog_dump(Prog *P, const char *path);			/* what plan.py writes */
u32 prog_r32(Prog *P, u32 a, int *ok);
World prog_world(Prog *P);
int prog_ehfrags(Prog *P, u32 a, u32 *off);
extern _Thread_local const Fn *prog_fn;			/* the function being written (for prog_ehfrags) */
/* link.c */
void rt_load(const char *dir);
void libs_layout(void); void libs_open(const char *path); void lib_place(u32 k); void libs_close(const char *path);
void prog_write(Prog *P, Out *o, const char *patches, const char *path, int cfm, int map);
extern char libs_id[41], libs_guest_id[41];
u32 *read_hex(const char *path, u32 *n);			/* numbers of a .roots file */
#endif
