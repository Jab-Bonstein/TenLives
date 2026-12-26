/* what prog.c needs to know about single instructions; the table is decode.inc's */
#ifndef PPCINFO_H
#define PPCINFO_H
#include <stdint.h>
enum { K_OP, K_B, K_BC, K_BCLR, K_BCCTR, K_SC, K_BAD, K_TRAP, K_INTERP };
int ppc_kind(uint32_t w);
static inline uint32_t ppc_target(uint32_t pc, uint32_t w) { int32_t d = w >> 26 == 18 ? (int32_t)(w << 6) >> 6 & ~3 : (int16_t)(w & 0xFFFC); return (w & 2 ? 0 : pc) + (uint32_t)d; }
static inline int is_trap_always(uint32_t w) { return (w >> 26 == 3 || (w >> 26 == 31 && (w >> 1 & 0x3FF) == 4)) && (w >> 21 & 31) == 31; }
#endif
