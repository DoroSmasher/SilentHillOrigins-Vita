/* Claude 238: 08955BF0's per-vertex packing loop natively for all vertices
 * but the last (included into guest134-native.c by prepare_skin238.py).
 *
 * At the first entry of the loop head L_08955D88 the loop has N = s4+1
 * vertices left. Vertices 0..N-2 are computed here from host spans: bone
 * weights (mode 1), UV (packer 0896CA00), normal (0896CBE4) and position
 * (0896C8E4, with 089962C8's transform when fp != 0 and the device table
 * points at 08995EEC), each in the original arithmetic: the fast COP1 path's
 * single-precision product/sum (kept only where sho_f177 keeps it) and
 * trunc.w.s toward zero. Their bytes go into a copy of the output range,
 * committed with one block write; the caller then advances s0/s1/s4/s5 and
 * the ORIGINAL loop body runs the last vertex. Every vertex follows the same
 * path (the format word and flags are loop invariants), so that last pass
 * leaves every register, the guest stack bytes and FCR31's cause and C as
 * the whole loop would; the sticky I flag of the earlier conversions is ORed
 * here. Write stamps (one fresh stamp per block) and probe replay are the
 * relaxed internal rules (COORDINATION 9d8e2a9).
 *
 * Declined (nothing written, the original loop runs every vertex): fewer
 * than SKIN238_MIN vertices, a non-default FCR31 or fast COP1 path off, a
 * memory observer/barrier, weight mode 3 (float weights) or a colour stream,
 * a span outside plain RAM, the output overlapping any input or the guest
 * stack, any operand or result the fast path would hand to the old function,
 * a conversion out of range, or another transform target. */
#include <math.h>
uint32_t sho_skin238_on = 1;
enum { SKIN238_MIN = 8, SKIN238_OUT = 64 * 1024 };
static uint64_t skin238_calls, skin238_native, skin238_vertices, skin238_declined[8], skin238_us;
static uint8_t skin238_buf[SKIN238_OUT];

static inline int s238_in(uint32_t x) { return (x & 0x7F800000u) - 0x00800000u < 0x7F000000u || !(x << 1); }
/* sho_f177's fast path for one product/sum: 0 when it would decline. */
static inline int s238_op(int add, float a, float b, float *out) {
    uint32_t ab, bb; memcpy(&ab, &a, 4); memcpy(&bb, &b, 4);
    if (!s238_in(ab) || !s238_in(bb)) return 0;
    const float r = add ? a + b : a * b;
    uint32_t rb; memcpy(&rb, &r, 4);
    int keep = (rb & 0x7F800000u) - 0x00800000u < 0x7F000000u;
    if (!keep && !(rb << 1)) keep = add ? a == -b : (!(ab << 1) || !(bb << 1));
    if (!keep) return 0;
    *out = r; return 1;
}
/* trunc.w.s (psp_f32_to_i32 RZ) for in-range values; *inexact |= fraction. */
static inline int s238_trunc(float v, int32_t *out, int *inexact) {
    if (!(v > -2147483648.0f && v < 2147483648.0f)) return 0;   /* NaN, inf, out of range */
    const int32_t i = (int32_t)v;
    if ((float)i != v) *inexact = 1;
    *out = i; return 1;
}
static inline float s238_ld(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }
static inline uint32_t s238_ld32(const uint8_t *p) { uint32_t w; memcpy(&w, p, 4); return w; }
static inline const uint8_t *s238_span(uint32_t a, uint64_t n) {
    const uint32_t m = a & PSP_ADDR_MASK;
    if (!n || n > PSP_RAM_SIZE || m < PSP_RAM_BASE || (uint64_t)m + n > (uint64_t)PSP_RAM_BASE + PSP_RAM_SIZE) return NULL;
    return (const uint8_t *)psp_mem_read_ptr(a, (unsigned)n);
}
static inline int s238_apart(uint32_t a, uint64_t an, uint32_t b, uint64_t bn) {
    a &= PSP_ADDR_MASK; b &= PSP_ADDR_MASK;
    return (uint64_t)a + an <= b || (uint64_t)b + bn <= a;
}
#define S238_DECLINE(k) do { skin238_declined[k]++; return; } while (0)

/* A vector packer (0896CA00/0896CBE4): mode 1 bytes of trunc(v*127), 2
 * halves of trunc(v*32767), 3 the float bits; anything else writes nothing.
 * (0896CC48: bne on slti(mode,3) from the previous delay slot -> mode 2 is the
 * 32767 path, mode 3 the copy.) */
static inline int s238_pack(uint8_t *o, const uint8_t *src, unsigned n, unsigned mode, int *inexact) {
    if (mode == 3) { memcpy(o, src, 4u * n); return 1; }
    if (mode != 1 && mode != 2) return 1;
    const float k = mode == 1 ? 127.0f : 32767.0f;   /* 42FE0000, 46FFFE00 */
    for (unsigned c = 0; c < n; c++) {
        float p; int32_t t;
        if (!s238_op(0, s238_ld(src + 4u * c), k, &p) || !s238_trunc(p, &t, inexact)) return 0;
        if (mode == 1) o[c] = (uint8_t)t; else { const uint16_t h = (uint16_t)t; memcpy(o + 2u * c, &h, 2); }
    }
    return 1;
}

/* One call's invariants: host spans, the stack palette, the matrix. */
typedef struct {
    const uint8_t *idx, *bone, *wts, *uv, *nrm, *pos, *st;
    float m[15];
    uint32_t k;
    unsigned stride, o_uv, o_nrm, o_pos, o_w, slots, wmode, umode, nmode, pmode;
    int fp;
    int ok[3], inexact[3];
} s238_job;

/* Vertices [lo, hi) into skin238_buf; 0 when one of them would decline. Reads
 * only the job's spans, writes only these vertices' bytes. */
static int s238_range(const s238_job *j, uint32_t lo, uint32_t hi, int *inexact) {
    for (uint32_t q = lo; q < hi; q++) {
        uint16_t ix; memcpy(&ix, j->idx + 2u * q, 2);
        uint8_t *v = skin238_buf + (size_t)j->stride * q;
        if (j->wmode == 1) {
            /* 08955DCC..08955EF8: bytes of trunc(w*128) placed into the slots
             * whose palette byte (stack 1+slot) matches the bone byte. */
            const uint32_t bw = s238_ld32(j->bone + 4u * ix);
            uint8_t b[4] = { (uint8_t)bw, (uint8_t)(bw >> 8), (uint8_t)(bw >> 16), (uint8_t)(bw >> 24) }, w[4];
            for (unsigned c = 0; c < 4; c++) {
                float p; int32_t t;
                if (!s238_op(0, s238_ld(j->wts + 16u * ix + 4u * c), 128.0f, &p) || !s238_trunc(p, &t, inexact)) return 0;
                w[c] = (uint8_t)t;
            }
            for (unsigned s = 0; s < j->slots; s++) {
                v[j->o_w + s] = 0;
                for (unsigned c = 0; c < 4; c++)
                    if (w[c] && b[c] == j->st[1 + s]) { v[j->o_w + s] = w[c]; break; }
            }
        }
        if (j->uv && !s238_pack(v + j->o_uv, j->uv + 8u * ix, 2, j->umode, inexact)) return 0;
        if (j->nrm && !s238_pack(v + j->o_nrm, j->nrm + 12u * ix, 3, j->nmode, inexact)) return 0;
        /* 0896C8E4: the point, transformed by 08995EEC when fp != 0. */
        const uint8_t *pp = j->pos + 12u * ix;
        float p[3];
        if (j->fp) {
            const float x = s238_ld(pp), y = s238_ld(pp + 4), z = s238_ld(pp + 8);
            const float *m = j->m;
            float a0, a1, a2, s0, s1, s2;
            for (unsigned c = 0; c < 3; c++) {
                if (!s238_op(0, x, m[c], &a0) || !s238_op(0, y, m[4 + c], &a1) || !s238_op(0, z, m[8 + c], &a2) ||
                    !s238_op(1, a0, a1, &s0) || !s238_op(1, s0, a2, &s1) || !s238_op(1, s1, m[12 + c], &s2)) return 0;
                p[c] = s2;
            }
        } else { memcpy(p, pp, 12); }
        if (j->pmode == 3) memcpy(v + j->o_pos, p, 12);
        else if (j->pmode == 1 || j->pmode == 2) {
            for (unsigned c = 0; c < 3; c++) {
                int32_t t; if (!s238_trunc(p[c], &t, inexact)) return 0;
                if (j->pmode == 1) v[j->o_pos + c] = (uint8_t)t; else { const uint16_t h = (uint16_t)t; memcpy(v + j->o_pos + 2u * c, &h, 2); }
            }
        }
    }
    return 1;
}
#include "claude_pool.h"
/* P73 (Claude 2026-10-31): off. P69/P72 A/B at the truck: ~640 vertices
 * pack in 1.1 ms on the caller alone, 1.7-2.1 ms through the pool (wake and
 * join ~1.6 ms); with the lanes off the crowded CPU2 the frame is 41.75 vs
 * 42.22 ms. */
uint32_t sho_skin239_pool = 0;
uint32_t sho_skin239_min = 96;   /* fewer vertices: the caller alone */
static uint64_t skin239_parallel, skin239_parallel_life;
static void s238_lane(void *ctx, unsigned lane) {
    s238_job *j = ctx;
    const uint32_t lo = (uint32_t)((uint64_t)j->k * lane / SHO_POOL_LANES), hi = (uint32_t)((uint64_t)j->k * (lane + 1u) / SHO_POOL_LANES);
    int inexact = 0;
    j->ok[lane] = s238_range(j, lo, hi, &inexact);
    j->inexact[lane] = inexact;
}

static void sho_skin238_loop(pack137_context *__restrict__ c137) {
    skin238_calls++;
    const uint64_t t0 = skin_pack_clock();
    uint32_t *r = c137->r;
    const uint32_t n = r[20] + 1u;                          /* s4 + 1 vertices left */
    if (!sho_skin238_on || n < SKIN238_MIN || n > 65536u) S238_DECLINE(0);
    if (!sho_mem_write_ok || !sho_fpu68_on || (psp_cpu.fcr31 & SHO_FPU68_GUARD) || r[20] != r[21]) S238_DECLINE(1);
    const uint32_t sp = r[29], k = n - 1u;
    const uint8_t *st = s238_span(sp, 176);
    const uint8_t *obj = s238_span(r[19] + 44u, 4);
    if (!st || !obj) S238_DECLINE(2);
    const uint32_t fmt = s238_ld32(obj);
    const unsigned wmode = (fmt >> 16) & 0xF, umode = (fmt >> 12) & 0xF, nmode = (fmt >> 8) & 0xF, pmode = fmt & 0xF;
    const uint32_t uv_on = s238_ld32(st + 100), col_on = s238_ld32(st + 96), nrm_on = s238_ld32(st + 92);
    if (wmode == 3 || col_on) S238_DECLINE(3);
    if (wmode == 1 && psp_f32_to_bits(psp_cpu.f[20]) != 0x43000000u) S238_DECLINE(3);
    const unsigned stride = st[108], o_uv = st[107], o_nrm = st[105], o_pos = st[104], o_w = r[22] & 0xFFu;
    const unsigned slots = st[0];
    if (r[22] > 0xFFu || slots > 32) S238_DECLINE(3);
    /* Bytes one vertex writes, from s1. */
    unsigned extent = o_pos + (pmode == 3 ? 12u : pmode == 2 ? 6u : pmode == 1 ? 3u : 0u);
    if (uv_on) { const unsigned e = o_uv + (umode == 3 ? 8u : umode == 2 ? 4u : umode == 1 ? 2u : 0u); if (e > extent) extent = e; }
    if (nrm_on) { const unsigned e = o_nrm + (nmode == 3 ? 12u : nmode == 2 ? 6u : nmode == 1 ? 3u : 0u); if (e > extent) extent = e; }
    if (wmode == 1 && o_w + slots > extent) extent = o_w + slots;
    const uint64_t out_bytes = (uint64_t)stride * (k - 1u) + extent;
    if (!extent || out_bytes > SKIN238_OUT) S238_DECLINE(4);
    /* Inputs: the index list, then each stream up to the largest index. */
    const uint8_t *idx = s238_span(r[16], 2ull * k);
    if (!idx) S238_DECLINE(4);
    unsigned hi = 0;
    for (uint32_t j = 0; j < k; j++) { uint16_t v; memcpy(&v, idx + 2u * j, 2); if (v > hi) hi = v; }
    const uint64_t cnt = (uint64_t)hi + 1u;
    const uint32_t out = r[17];
    const uint8_t *cur = s238_span(out, out_bytes);
    const uint8_t *bone = NULL, *wts = NULL, *uv = NULL, *nrm = NULL, *pos = NULL, *mtx = NULL;
    const uint32_t uv_a = s238_ld32(st + 16), nrm_a = s238_ld32(st + 116), pos_a = s238_ld32(st + 120), fp = r[30];
    if (wmode == 1) { bone = s238_span(r[23], 4u * cnt); wts = s238_span(r[18], 16u * cnt); }
    if (uv_on && umode >= 1 && umode <= 3) uv = s238_span(uv_a, 8u * cnt);
    if (nrm_on && nmode >= 1 && nmode <= 3) nrm = s238_span(nrm_a, 12u * cnt);
    pos = s238_span(pos_a, 12u * cnt);
    if (!cur || !pos || (wmode == 1 && (!bone || !wts)) || (uv_on && umode >= 1 && umode <= 3 && !uv) ||
        (nrm_on && nmode >= 1 && nmode <= 3 && !nrm)) S238_DECLINE(4);
    if (fp) {
        /* 089962C8: jalr *(*(08CF8634) + *(08D8AC0C) + 8) */
        const uint8_t *t1 = s238_span(0x08CF8634u, 4), *t2 = s238_span(0x08D8AC0Cu, 4);
        if (!t1 || !t2) S238_DECLINE(5);
        const uint8_t *slot = s238_span(s238_ld32(t1) + s238_ld32(t2) + 8u, 4);
        if (!slot || s238_ld32(slot) != 0x08995EECu) S238_DECLINE(5);
        mtx = s238_span(fp, 60);
        if (!mtx || !s238_apart(out, out_bytes, 0x08CF8634u, 4) || !s238_apart(out, out_bytes, 0x08D8AC0Cu, 4) ||
            !s238_apart(out, out_bytes, fp, 60)) S238_DECLINE(6);
    }
    /* Nothing the loop reads may be written by it, the stack included. */
    if (!s238_apart(out, out_bytes, sp - 64u, 240) || !s238_apart(out, out_bytes, r[19] + 44u, 4) ||
        !s238_apart(out, out_bytes, r[16], 2ull * n) || !s238_apart(out, out_bytes, pos_a, 12u * cnt) ||
        (wmode == 1 && (!s238_apart(out, out_bytes, r[23], 4u * cnt) || !s238_apart(out, out_bytes, r[18], 16u * cnt))) ||
        (uv && !s238_apart(out, out_bytes, uv_a, 8u * cnt)) || (nrm && !s238_apart(out, out_bytes, nrm_a, 12u * cnt)))
        S238_DECLINE(6);
    memcpy(skin238_buf, cur, (size_t)out_bytes);
    s238_job j = { idx, bone, wts, uv, nrm, pos, st, {0}, k, stride, o_uv, o_nrm, o_pos, o_w, slots, wmode, umode, nmode, pmode, fp != 0,
                   {0}, {0} };
    if (fp) memcpy(j.m, mtx, 60);
    /* Claude 239: independent vertices on the pool lanes when no vertex's
     * bytes reach into the next one's (extent <= stride). */
    int ok, inexact;
    if (sho_skin239_pool && extent <= stride && k >= sho_skin239_min) {
        sho_pool_run(SHO_POOL_SKIN, s238_lane, &j);
        skin239_parallel++; skin239_parallel_life++;
        ok = j.ok[0] & j.ok[1] & j.ok[2]; inexact = j.inexact[0] | j.inexact[1] | j.inexact[2];
    } else {
        inexact = 0; ok = s238_range(&j, 0, k, &inexact);
    }
    if (!ok) S238_DECLINE(7);
    if (psp_mem_write_block(out, skin238_buf, (uint32_t)out_bytes)) S238_DECLINE(6);
    if (inexact) psp_cpu.fcr31 |= PSP_FE_I << 2;
    r[16] += 2u * k; r[17] += stride * k; r[20] -= k; r[21] = r[20];
    skin238_native++; skin238_vertices += k; skin238_us += skin_pack_clock() - t0;
}
uint64_t sho_skin238_native_count(void) { return skin238_native; }
uint64_t sho_skin239_parallel_count(void) { return skin239_parallel_life; }
void sho_skin238_report(unsigned long long frame) {
    fprintf(stderr, "PERF SKIN238 frame=%llu calls=%llu native=%llu parallel=%llu vertices=%llu us=%llu declined=%llu/%llu/%llu/%llu/%llu/%llu/%llu/%llu"
            " fields=min/state/stack/mode/span/target/overlap/arith\n", frame,
            (unsigned long long)skin238_calls, (unsigned long long)skin238_native, (unsigned long long)skin239_parallel, (unsigned long long)skin238_vertices,
            (unsigned long long)skin238_us,
            (unsigned long long)skin238_declined[0], (unsigned long long)skin238_declined[1], (unsigned long long)skin238_declined[2],
            (unsigned long long)skin238_declined[3], (unsigned long long)skin238_declined[4], (unsigned long long)skin238_declined[5],
            (unsigned long long)skin238_declined[6], (unsigned long long)skin238_declined[7]);
    skin238_calls = skin238_native = skin238_vertices = skin238_us = skin239_parallel = 0; memset(skin238_declined, 0, sizeof skin238_declined);
}
