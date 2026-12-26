/* The Mac's real identity from the firmware's SMBIOS tables, for About This Mac / System Profiler / hw.model.
 * 128 bytes at physical 0x20f00 (reserved low page, between the Wi-Fi text and the Wi-Fi firmware pointer at 0x20f80): shared with osfmk/i386/AT386/model_dep.c */
struct cheetah_mac {
    char     magic[4];			/* "SMBI" */
    char     product[48];		/* "MacBookPro8,1" */
    char     serial[28];
    uint16_t bus_mhz, mem_mhz;		/* external clock, memory speed */
    uint16_t l2_kb, l3_kb;
    uint8_t  mem_type, mem_slots;	/* SMBIOS type 17: 0x12 DDR, 0x13 DDR2, 0x18 DDR3, 0x1a DDR4; modules present */
    uint16_t cpu_mhz;
    char     rom[32];			/* "MBP81.88Z.0047.B27.1201241646" */
};
/* string number n of a structure (1 = first), copied and cut to max - 1 characters; never reads past end */
static void smb_str(const uint8_t *s, const uint8_t *end, int n, volatile char *out, int max)
{
    const uint8_t *p = s + s[1]; int i = 0;
    out[0] = 0;
    if (n < 1) return;
    while (--n) { while (p < end && *p) p++; if (++p >= end || !*p) return; }
    while (p < end && *p == ' ') p++;
    for (; p < end && p[0] >= 0x20 && p[0] < 0x7f && i < max - 1; p++) out[i++] = (char)*p;
    while (i && out[i - 1] == ' ') i--;
    out[i] = 0;
}
static uint16_t smb_u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static void smb_parse(const uint8_t *t, uint32_t len, volatile struct cheetah_mac *m)
{
    const uint8_t *end = t + len;
    uint16_t l2h = 0xffff, l3h = 0xffff;
    for (int pass = 0; pass < 2; pass++)
        for (const uint8_t *s = t; s + 4 <= end && s[1] >= 4 && s + s[1] <= end; ) {
            uint8_t l = s[1];
            if (!pass) {
                if (s[0] == 0 && l > 5) smb_str(s, end, s[5], m->rom, sizeof m->rom);
                if (s[0] == 1 && l > 7) { smb_str(s, end, s[5], m->product, sizeof m->product); smb_str(s, end, s[7], m->serial, sizeof m->serial); }
                if (s[0] == 4 && l >= 0x18 && !m->cpu_mhz) {
                    m->bus_mhz = smb_u16(s + 0x12); m->cpu_mhz = smb_u16(s + 0x16);
                    if (l >= 0x20) { l2h = smb_u16(s + 0x1c); l3h = smb_u16(s + 0x1e); }
                }
                if (s[0] == 17 && l >= 0x15 && smb_u16(s + 0x0c) && smb_u16(s + 0x0c) != 0xffff) {
                    m->mem_slots++; m->mem_type = s[0x12]; if (l >= 0x17) m->mem_mhz = smb_u16(s + 0x15);
                }
            } else if (s[0] == 7 && l >= 0x0b) {
                uint16_t h = smb_u16(s + 2), z = smb_u16(s + 9), kb = z & 0x8000 ? (uint16_t)((z & 0x7fff) * 64) : z;
                if (h == l2h) m->l2_kb = kb;
                if (h == l3h) m->l3_kb = kb;
            }
            if (s[0] == 127) break;
            const uint8_t *q = s + l;
            while (q + 1 < end && (q[0] || q[1])) q++;
            s = q + 2;
        }
}
