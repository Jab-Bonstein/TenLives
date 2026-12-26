/* TenLives translator: PowerPC functions -> i386 machine code, without a compiler (Dec 25).
 *
 * Until now translate.py wrote C and clang compiled it: 1.3 s and 160 MB for every 9,000 instructions, over 90% of the time a translation took.
 * This writes the same thing directly. "The same" is meant literally: every function has the interface of the C one (void F_<address>(void), the
 * CPU state at the base of the stack), the same calls into the runtime, and tools/recomp/native/duel.c runs both side by side on the same input.
 */
#ifndef TX_GEN_H
#define TX_GEN_H
#include <stdint.h>
#include <stddef.h>

/* cpu_t (runtime/rt.h) */
enum { O_R = 0, O_F = 128, O_CR = 384, O_LR = 388, O_CTR = 392, O_XER = 396, O_FPSCR = 400, O_VRSAVE = 404, O_RET = 408, O_SELF = 420, O_STACK_TOP = 440, O_STACK_SIZE = 448 };
#define STACK_ALIGN 0x80000u

typedef struct { uint32_t *v; uint32_t n, cap; } U32s;
void u32_add(U32s *a, uint32_t v);

/* one function, or several whose bodies overlap (translate.py plan_regions): every instruction once, any number of entries */
typedef struct {
    uint32_t *pc; uint32_t n;			/* sorted */
    uint32_t *entry; uint32_t ne;		/* sorted; entry[0] names it */
    struct tx_table { uint32_t at, first, n; } *tab; uint32_t ntab;	/* bctr with a known jump table: targets in tabv, sorted, each once */
    uint32_t *tabv;
} Fn;

/* what the generator has to know about the rest of the program */
typedef struct {
    uint32_t (*word)(void *ctx, uint32_t pc);
    int (*known)(void *ctx, uint32_t a);	/* there is a translated function F_<a> */
    int (*strong)(void *ctx, uint32_t a);
    uint32_t (*stub)(void *ctx, uint32_t a);	/* where a symbol stub goes; a itself if it is none */
    int (*jmpkind)(void *ctx, uint32_t a);	/* 1 setjmp, 2 longjmp */
    int (*near_jmp)(void *ctx, uint32_t a);	/* a is part of setjmp / longjmp themselves */
    int (*patch)(void *ctx, uint32_t a, uint32_t *to);	/* a .cpatch statement belongs in front of this instruction: function int P_<a>(void); 2: it may ask to go on at *to instead (by returning 1); 3: ... to end the function */
    int (*ehfrags)(void *ctx, uint32_t a, uint32_t *off);	/* Metrowerks exceptions (mwcatch.py): 1 / 2: which helper to call at the start of F_<a>, with r2 + *off */
    void *ctx;
    int exact;					/* 1: also what no program can see by the rules of the calling convention (for duel.c) */
} World;

enum { R_CALL = 1, R_ABS = 2 };
typedef struct { uint32_t off; uint32_t sym; uint8_t kind; } Rel;	/* sym: see tx_sym: a function's address, or a runtime name */
enum { RT_CALL, RT_BADRET, RT_BADJUMP, RT_ILLEGAL, RT_ALTIVEC, RT_TRAP, RT_SC, RT_FCTIW, RT_JMPSLOT, RT_SETJMP, RT_DOLONGJMP, RT_SPBAD, RT_LWARX, RT_STWCX, RT_MFTB,
       RT_SETFPSCR, RT_DCBZ, RT_LSWI, RT_STSWI, RT_SAME, RT_EHFRAGS, RT_EHFRAGLIST, RT_INTERP, RT_NAMES };
enum { L_K, L_FMA, L_BADRET, L_SP, LOCALS };			/* what stands once in front of the code of every object */
enum { K_SIGN = 0, K_ABS = 16, K_NAN = 32, K_ONE = 48, K_SPLIT = 64, K_BYTES = 80 };
extern const char *const rt_names[RT_NAMES];
enum { SK_FN = 0, SK_RT = 1, SK_PATCH = 2, SK_LOCAL = 3 };	/* low two bits of Rel.sym: F_<address>, rt_names[sym >> 2], P_<address>, Out.local[sym >> 2] */

typedef struct {
    uint8_t *code; uint32_t len, cap;
    Rel *rel; uint32_t nrel, relcap;
    struct { uint32_t addr, off; } *sym; uint32_t nsym, symcap;		/* F_<addr> at off */
    uint32_t local[LOCALS];
    uint64_t insns; U32s crsites;	/* places that look at a condition register field a function call may have changed */
} Out;

void gen_prelude(Out *o);
void gen_fn(const World *W, const Fn *f, Out *o);
void gen_free_scratch(void);
#endif
