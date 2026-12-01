/* 00.72: 2x row expansion of 32-bit guest framebuffer rows straight into the
 * GPU target (CDRAM), and a boot measurement of what such copies cost.
 *
 * import_target_rows expanded each row into a cached scratch row, then copied
 * it twice into the target. Here four source pixels are loaded, duplicated
 * with vzip and stored to both destination rows: the same pixel values, no
 * scratch row, wide stores. Compiled with NEON like the movie decoder; the
 * rest of the renderer and the game code keep their float ABI.
 *
 * sho_expand72_selftest compares it with the scalar expansion on random rows
 * and odd widths; any difference leaves the fast path off (sho_expand72_ok). */
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <arm_neon.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

int sho_expand72_ok;

void sho_expand2_rows72(uint32_t *d0, uint32_t *d1, const uint32_t *src, unsigned width) {
    unsigned x = 0;
    for (; x + 4 <= width; x += 4) {
        const uint32x4_t v = vld1q_u32(src + x);
        const uint32x4x2_t z = vzipq_u32(v, v);
        vst1q_u32(d0 + 2 * x, z.val[0]); vst1q_u32(d0 + 2 * x + 4, z.val[1]);
        vst1q_u32(d1 + 2 * x, z.val[0]); vst1q_u32(d1 + 2 * x + 4, z.val[1]);
    }
    for (; x < width; x++) d0[2 * x] = d0[2 * x + 1] = d1[2 * x] = d1[2 * x + 1] = src[x];
}

static void scalar_expand(uint32_t *d, const uint32_t *src, unsigned width) {
    for (unsigned x = 0; x < width; x++) d[2 * x] = d[2 * x + 1] = src[x];
}

static uint64_t now(void) { return sceKernelGetProcessTimeWide(); }

void sho_expand72_selftest(void) {
    static uint32_t src[515], a0[1040], a1[1040], ref[1040];
    uint32_t seed = 0x72e0;
    unsigned errors = 0, cases = 0;
    for (unsigned trial = 0; trial < 64; trial++) {
        const unsigned width = trial < 8 ? trial : 480 + (trial % 35);
        for (unsigned i = 0; i < 515; i++) { seed = seed * 1664525u + 1013904223u; src[i] = seed; }
        memset(a0, 0xA5, sizeof a0); memset(a1, 0x5A, sizeof a1); memset(ref, 0xA5, sizeof ref);
        const unsigned off = trial & 3;                    /* unaligned-by-element sources */
        sho_expand2_rows72(a0, a1, src + off, width); scalar_expand(ref, src + off, width);
        cases++;
        if (memcmp(a0, ref, sizeof a0)) errors++;
        for (unsigned i = 0; i < 2 * width; i++) if (a1[i] != ref[i]) { errors++; break; }
        if (a0[2 * width] != 0xA5A5A5A5u || a1[2 * width] != 0x5A5A5A5Au) errors++;   /* no overrun */
    }
    sho_expand72_ok = errors == 0;
    fprintf(stderr, "EXPAND72 SELFTEST cases=%u errors=%u enabled=%d\n", cases, errors, sho_expand72_ok);

    /* 00.91: the BENCH72 CDRAM measurement is retired (result recorded in
       COORDINATION: write 245 MB/s, read ~100 MB/s). */
}
