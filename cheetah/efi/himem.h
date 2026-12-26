/* Which RAM between 512 MB and 4 GB do programs get? (Dec 23)
 * Until now: the free stretch right after the shadow framebuffer. Macs with a Sandy Bridge processor (2011) keep 2 MB at 512 MB and a few pages at
 * 1 GB for themselves, so that stretch ended at 1 GB: an 8 GB MacBook Pro gave programs 512 + 192 MB and left more than 1 GB unused.
 * Now: the longest free stretch goes to programs, the second longest to the disk cache. */
typedef struct { uint64_t s, e; } hm_range;
static int hm_free(const EFI_MEMORY_DESCRIPTOR *d) { return (d->Type >= 1 && d->Type <= 4) || d->Type == 7; }	/* plainly free after ExitBootServices */
/* the free stretch that starts at x, up to lim */
static uint64_t hm_grow(const uint8_t *map, UINTN msize, UINTN dsize, uint64_t x, uint64_t lim) {
    uint64_t e = x;
    for (int grew = 1; grew && e < lim; ) {
        grew = 0;
        for (UINTN o = 0; o < msize; o += dsize) {
            const EFI_MEMORY_DESCRIPTOR *d = (const EFI_MEMORY_DESCRIPTOR *)(map + o); uint64_t s0 = d->PhysicalStart, e0 = s0 + d->NumberOfPages * 4096;
            if (hm_free(d) && s0 <= e && e0 > e) { e = e0; grew = 1; }
        }
    }
    return e < lim ? e : lim;
}
/* the longest stretch in [lo, hi) that has nothing of the shadow framebuffer [sh, sh + 32 MB) and nothing of `not` */
static hm_range hm_longest(const uint8_t *map, UINTN msize, UINTN dsize, uint64_t lo, uint64_t hi, uint64_t sh, hm_range not) {
    hm_range best = { 0, 0 }, cut[2] = { { sh, sh ? sh + 0x2000000 : 0 }, not };
    for (UINTN o = 0; o < msize + 3 * dsize; o += dsize) {		/* a stretch starts at a descriptor, at lo, or behind one of the two */
        uint64_t x; const EFI_MEMORY_DESCRIPTOR *d = (const EFI_MEMORY_DESCRIPTOR *)(map + o);
        if (o < msize) { if (!hm_free(d)) continue; x = d->PhysicalStart; } else { UINTN k = (o - msize) / dsize; x = k < 2 ? cut[k].e : lo; }
        if (x < lo) x = lo;
        uint64_t lim = hi; int in = 0;
        for (int k = 0; k < 2; k++) if (cut[k].e > cut[k].s) { if (x >= cut[k].s && x < cut[k].e) in = 1; else if (cut[k].s > x && cut[k].s < lim) lim = cut[k].s; }
        if (in || x >= lim) continue;
        uint64_t e = hm_grow(map, msize, dsize, x, lim); x = (x + 0xfffff) & ~0xfffffull; e &= ~0xfffffull;
        if (e > x && e - x > best.e - best.s) { best.s = x; best.e = e; }
    }
    return best;
}
/* programs get prog, the disk cache gets cache (it may be empty); big = RAM above 4 GB, which is disk and swap cache in any case; fw = bytes for Wi-Fi firmware */
static void hm_pick(const uint8_t *map, UINTN msize, UINTN dsize, uint64_t sh, uint64_t big, uint64_t fw, hm_range *prog, hm_range *cache) {
    hm_range none = { 0, 0 }, a = hm_longest(map, msize, dsize, 0x20000000, 0xF0000000ull, sh, none), b = hm_longest(map, msize, dsize, 0x20000000, 0xF0000000ull, sh, a);
    const uint64_t MB = 1u << 20, most = 2560 * MB; uint64_t n = a.e - a.s; *prog = *cache = none;
    if (n < 256 * MB) { *cache = a; return; }				/* too little to share (a Mac with 512 MB or 768 MB) */
    uint64_t want = 256 * MB; if (b.e - b.s >= 64 * MB + fw) want = 0; else if (big >= 512 * MB) want = 64 * MB + fw;	/* what the cache still needs from a */
    want = (want + MB - 1) & ~(MB - 1);
    uint64_t p = n - want; if (n - p < want || p > n) p = n / 2; if (p > most) p = most; p &= ~0xfffffull;
    if (want == 256 * MB && n < 512 * MB) p = n / 2 & ~0xfffffull;
    prog->s = a.s; prog->e = a.s + p;
    if (n - p > b.e - b.s) { cache->s = a.s + p; cache->e = a.e; } else *cache = b;
}
/* himem=1: the choice of before Dec 23 */
static void hm_before(const uint8_t *map, UINTN msize, UINTN dsize, uint64_t sh, int on, hm_range *prog, hm_range *cache) {
    uint64_t s = sh ? sh + 0x2000000 : 0x20000000, e = hm_grow(map, msize, dsize, s, 0xF0000000ull), total = e - s, hm = 0;
    if (on && total >= (256u << 20)) {
        hm = total >= (2816ull << 20) ? (2560ull << 20) : (total - (256u << 20)) & ~0xfffffull;
        if (total - hm < (256u << 20)) hm = total / 2 & ~0xfffffull;
    }
    prog->s = s; prog->e = s + hm; cache->s = s + hm; cache->e = e;
}
