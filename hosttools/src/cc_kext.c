/* libcc_kext for the i386 Panther kernel: 64-bit arithmetic helpers the compiler calls.
 * Written with 32-bit word operations only so none of these can recurse into themselves. */
typedef unsigned int u32;
typedef unsigned long long u64;
typedef long long s64;

static u64 udivmod(u64 n, u64 d, u64 *rem)
{
    u32 nh = (u32)(n >> 32), nl = (u32)n, dh = (u32)(d >> 32), dl = (u32)d;
    u32 qh = 0, ql = 0, rh = 0, rl = 0;
    int i;
    if (dh == 0 && dl == 0) { if (rem) *rem = 0; return 0; }
    for (i = 63; i >= 0; i--) {
        /* r = (r << 1) | bit i of n */
        rh = (rh << 1) | (rl >> 31);
        rl = (rl << 1) | ((i >= 32 ? (nh >> (i - 32)) : (nl >> i)) & 1);
        /* if (r >= d) { r -= d; q |= 1 << i; } */
        if (rh > dh || (rh == dh && rl >= dl)) {
            u32 borrow = rl < dl;
            rl -= dl;
            rh -= dh + borrow;
            if (i >= 32) qh |= 1u << (i - 32); else ql |= 1u << i;
        }
    }
    if (rem) *rem = ((u64)rh << 32) | rl;
    return ((u64)qh << 32) | ql;
}

u64 __udivdi3(u64 n, u64 d) { return udivmod(n, d, 0); }
u64 __umoddi3(u64 n, u64 d) { u64 r; udivmod(n, d, &r); return r; }
s64 __divdi3(s64 n, s64 d)
{
    int neg = (n < 0) != (d < 0);
    u64 q = udivmod(n < 0 ? 0 - (u64)n : (u64)n, d < 0 ? 0 - (u64)d : (u64)d, 0);
    return neg ? -(s64)q : (s64)q;
}
s64 __moddi3(s64 n, s64 d)
{
    u64 r;
    udivmod(n < 0 ? 0 - (u64)n : (u64)n, d < 0 ? 0 - (u64)d : (u64)d, &r);
    return n < 0 ? -(s64)r : (s64)r;
}
u64 __udivmoddi4(u64 n, u64 d, u64 *r) { return udivmod(n, d, r); }

/* clang registers C++ global destructors with __cxa_atexit; gcc 3.3 (-fapple-kext) did not.
 * The kernel never runs global destructors, so registration is a no-op. */
int __cxa_atexit(void (*fn)(void *), void *arg, void *dso) { (void)fn; (void)arg; (void)dso; return 0; }
void *__dso_handle = 0;
