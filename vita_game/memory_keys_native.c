/* Fable M4 (2026-11-01): the game's byte copy/fill primitives and its particle
 * key-record builder as Vita C (SHO_MEMORY_KEYS_NATIVE=1; build.py renames the
 * generated psp_func_X to native_reference_X, kept for unmapped spans).
 *
 * fab15 hitches: a zone load spent 23% of its second in the guest copy
 * 088DB4A0 (one checked guest store per word); the 737 ms load frame after
 * boot was 088EF7B8 + 088EF46C (61%): for each key the builder searched track
 * 6 forward for the next key above 0.001, one guest call and one guest store
 * per step, quadratic in the key count.
 *
 * Semantics follow the MIPS (lean-batch-022/023/035, fab15):
 *  088DB4A0 (dst, src, n) -> dst. Word loop when dst, src and n are all
 *     4-aligned, else bytes; always forward (an overlap with dst > src
 *     repeats the source as the original does).
 *  089A4F78 (dst, byte, n): bytes; void. (088FDBEC, the other fill, is memory_fast.c.)
 *  088EF46C (set, track, i) -> f0: values of track at set + word(set+8+4*track),
 *     count first, values from +8; i outside [0, count) reads the last.
 *  088EF7B8 (obj): see psp_func_088EF7B8 below. */
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/dispatch.h>
#include <stdlib.h>
#include <string.h>
#include "guest_preemption.h"

void native_reference_088DB4A0(void), native_reference_089A4F78(void);
void psp_unimplemented(uint32_t at, const char *what);

static void mk_copy(uint32_t d, uint32_t s, uint32_t n){
    if (!n) return;
    uint8_t *dp = psp_mem_ptr(d, n); const uint8_t *sp = psp_mem_ptr(s, n);
    if (d > s && d - s < n) {   /* overlapping forward copy, as the original loops */
        if (!(((d & 3) + (s & 3) + (n & 3)))) for (uint32_t i = 0; i < n; i += 4) { uint32_t w; memcpy(&w, sp + i, 4); memcpy(dp + i, &w, 4); }
        else for (uint32_t i = 0; i < n; i++) dp[i] = sp[i];
    } else memmove(dp, sp, n);
    psp_mem_mark_write(d, n);
}
void psp_func_088DB4A0(void){
    const uint32_t d = psp_cpu.r[4], s = psp_cpu.r[5], n = psp_cpu.r[6];
    if (n && (!psp_mem_ptr(d, n) || !psp_mem_ptr(s, n))) { native_reference_088DB4A0(); return; }
    GUEST_PREEMPT_CHECK(0x088DB4A0u);
    mk_copy(d, s, n);
    psp_cpu.r[2] = d;
}
static int mk_fill(uint32_t d, uint32_t v, uint32_t n){
    if (!n) return 1;
    uint8_t *dp = psp_mem_ptr(d, n);
    if (!dp) return 0;
    memset(dp, (int)(v & 0xFFu), n); psp_mem_mark_write(d, n);
    return 1;
}
void psp_func_089A4F78(void){
    const uint32_t d = psp_cpu.r[4], v = psp_cpu.r[5], n = psp_cpu.r[6];
    if (n && !psp_mem_ptr(d, n)) { native_reference_089A4F78(); return; }
    GUEST_PREEMPT_CHECK(0x089A4F78u);
    mk_fill(d, v, n);
    psp_cpu.r[4] = n; psp_cpu.r[5] = v & 0xFFu; psp_cpu.r[7] = 0;   /* the loop's final registers */
    if (n) psp_cpu.r[8] = d + n;
}

/* Particle key tracks. */
static uint32_t mk_track(uint32_t set, unsigned track){ return set + psp_read32(set + 8 + track * 4u); }   /* count, ?, values */
static uint32_t mk_value(uint32_t hdr, int32_t i){   /* word of value i, clamped as 088EF46C */
    const int32_t count = (int32_t)psp_read32(hdr);
    if (i < 0 || i >= count) i = count - 1;
    return psp_read32(hdr + 8 + (uint32_t)i * 4u);
}
static float mk_f(uint32_t w){ float f; memcpy(&f, &w, 4); return f; }
void psp_func_088EF46C(void){
    GUEST_PREEMPT_CHECK(0x088EF46Cu);
    psp_cpu.f[0] = mk_f(mk_value(mk_track(psp_cpu.r[4], psp_cpu.r[5]), (int32_t)psp_cpu.r[6]));
}

/* Guest allocator: *(word(08CF8634) + 0x108) (size, 0), through the ABI. */
static uint32_t mk_alloc(uint32_t bytes, uint32_t return_pc){
    const uint32_t fn = psp_read32(psp_read32(0x08CF8634u) + 0x108u);
    const uint32_t ra = psp_cpu.r[31], pc = psp_cpu.pc;
    psp_cpu.r[4] = bytes; psp_cpu.r[5] = 0; psp_cpu.r[31] = return_pc; psp_cpu.pc = return_pc - 4;
    psp_dispatch(fn);
    const uint32_t p = psp_cpu.r[2]; psp_cpu.r[31] = ra; psp_cpu.pc = pc;
    return p;
}

/* 088EF7B8 (obj): obj[1] the track set; obj[7] = count of track 6, obj[8] the
 * first key of track 6 above 0.001 (!(v <= 0.001): NaN stops too); obj[4] =
 * max(obj[4], counts of tracks 5 C D 3 4 A B E F 8 9 6 7) = N; obj[6] = 4N
 * bytes, obj[5] = 68N bytes from the game allocator, the latter zeroed; record
 * k (68 bytes): +0 t5, +4 tC, +8 tD, +12 t3 (tD first, overwritten), +20 tA,
 * +24 tB, +28 tE, +32 tF, +44 t8, +48 t9, +36 t6, +40 t7 (value k, the last
 * for k past a track); +16 stays 0 (track 4 is read, not used). If obj[0] == 3
 * and obj[11]: +36 and +40 times (float)(int)obj[12]. +52 = the first j >= k
 * of track 6 with !(v <= 0.001), -1 if none (k < count6), k when k > count6.
 * obj[9] = (float)N * 0x3D2AAAAB. */
void psp_func_088EF7B8(void){
    GUEST_PREEMPT_CHECK(0x088EF7B8u);
    const uint32_t obj = psp_cpu.r[4], set = psp_read32(obj + 4);
    const float limit = mk_f(0x3A83126Fu);   /* 0.001 */
    const uint32_t t6 = mk_track(set, 6); const uint32_t count6 = psp_read32(t6);
    psp_write32(obj + 28, count6); psp_write32(obj + 32, 0);
    for (uint32_t u = 0; u < count6; ) {
        if (!(mk_f(mk_value(t6, (int32_t)u)) <= limit)) break;
        u++; psp_write32(obj + 32, u);
    }
    static const unsigned order[13] = { 5, 0xC, 0xD, 3, 4, 0xA, 0xB, 0xE, 0xF, 8, 9, 6, 7 };
    int32_t n = (int32_t)psp_read32(obj + 16);
    for (unsigned k = 0; k < 13; k++) { const int32_t c = (int32_t)psp_read32(mk_track(set, order[k])); if (!(c < n)) n = c; }
    psp_write32(obj + 16, (uint32_t)n);
    const uint32_t sp = psp_cpu.r[29]; psp_cpu.r[29] = sp - 144u;   /* the original frame, for the callees */
    psp_write32(obj + 24, mk_alloc((uint32_t)n << 2, 0x088EFA10u));
    const uint32_t records = mk_alloc((uint32_t)n * 68u, 0x088EFA28u);
    psp_write32(obj + 20, records);
    psp_cpu.r[29] = sp;
    mk_fill(records, 0, (uint32_t)n * 68u);
    /* Record fields in the original's store order (+12 twice). */
    static const struct { unsigned track; uint8_t off; } field[13] = {
        {5,0},{0xC,4},{0xD,8},{0xD,12},{3,12},{0xA,20},{0xB,24},{0xE,28},{0xF,32},{8,44},{9,48},{6,36},{7,40} };
    uint32_t hdr[13];
    for (unsigned k = 0; k < 13; k++) hdr[k] = mk_track(set, field[k].track);
    for (int32_t i = 0; i < n; i++)
        for (unsigned k = 0; k < 13; k++) psp_write32(records + (uint32_t)i * 68u + field[k].off, mk_value(hdr[k], i));
    /* The next track-6 key above the limit from each index, one backward pass. */
    int32_t *next = count6 ? malloc(sizeof *next * (count6 + 1u)) : NULL;
    if (count6 && !next) psp_unimplemented(0x088EF7B8u, "M4 key index allocation");
    if (next) { next[count6] = (int32_t)count6;
        for (int32_t j = (int32_t)count6 - 1; j >= 0; j--) next[j] = !(mk_f(mk_value(t6, j)) <= limit) ? j : next[j + 1]; }
    const uint32_t scale = psp_read32(obj + 48);
    const int scaled = psp_read32(obj) == 3 && psp_read32(obj + 44);
    for (int32_t i = 0; i < n; i++) {
        const uint32_t r = records + (uint32_t)i * 68u;
        if (scaled) {
            const float s = (float)(int32_t)scale;
            const float a = mk_f(psp_read32(r + 36)) * s; psp_write_f32(r + 36, a);
            const float b = mk_f(psp_read32(r + 40)) * s; psp_write_f32(r + 40, b);
        }
        int32_t j = i;
        if (i < (int32_t)count6) j = next[i];
        psp_write32(r + 52, j == (int32_t)count6 ? 0xFFFFFFFFu : (uint32_t)j);
    }
    free(next);
    psp_write_f32(obj + 36, (float)n * mk_f(0x3D2AAAABu));
}
