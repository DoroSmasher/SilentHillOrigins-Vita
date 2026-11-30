/* Fable s2 (2026-11-02): Vita skeletal animation subsystem.
 *
 * What the game does (RenderWare RtAnim / RpHAnim plus the game's billboard
 * frame plugin): every animated object (Travis, monsters, effect models)
 * calls, once a frame,
 *   08945DDC advance(interpolator, dt)  -> per bone the two bracketing key
 *            frames and the interpolated rotation/translation(/scale);
 *   0894A5E4 pose(hierarchy)            -> per bone local matrix, product with
 *            its parent (push/pop stack), the skinning palette array and the
 *            bone frames' world matrices;
 *   088E31AC billboards(root, camera)   -> frames tagged by the billboard
 *            plugin are turned to the camera, the others get local * parent.
 * The guest versions walk the interleaved RW key stream through the
 * interpolator's records, call the interpolate/apply callbacks per bone and
 * re-enter the frame helpers (08976CA0, 08976E54, 08991D30, 08992FF0,
 * 08991BDC, 0899617C) per frame. fab45 fights: 088E2AB0 18, 08945DDC 16,
 * 0894A5E4 10, 08976CA0 9, 08976E54 5, 088E31AC 4 ms per second.
 *
 * Here those three calls are the boundary of a host subsystem:
 *  - clips are imported once into host arrays, one track per bone in time
 *    order (time, quaternion, translation, scale); validity is the guest
 *    write generation of the key block plus the animation header, so a clip
 *    the game re-decodes (compressed 0x1101, 088E4CB4) is re-imported;
 *  - a host player per interpolator keeps one cursor per track; sampling is a
 *    forward cursor step and a slerp, no key-stream walk and no callbacks;
 *  - skeletons (parent index per bone, the bone frames) are imported once per
 *    hierarchy and re-imported only when the node block is written;
 *  - pose takes the host samples (when nothing else wrote the interpolator
 *    since) and computes the bone matrices with NEON;
 *  - the billboard walk runs over the frame tree in C with host math.
 * Outputs are handed to the rest of the game where it already looks: the
 * hierarchy's matrix array (native skinning A4/skin_*), the frames' world
 * and local matrices with their dirty bits (render, attachments), and the
 * interpolator's time/records/next key (game logic reads the time; Travis's
 * layer blend 08945C98 reads the records). The guest is read only to import
 * assets and to take the per-call inputs (dt, the interpolator's time,
 * camera, plugin data).
 *
 * Kept in the game: starting a clip (0894588C), stepping backwards
 * (08945A54), the blend of two layers (08945C98), clip events (the
 * interpolator's timed/loop callbacks are game code and are called through
 * psp_call_guest, as is the animation format's acquire/release on a loop),
 * and formats the subsystem does not import (UV/material animations, the
 * cut-scene override channel 0x1108/0x1109): va_* return 0 and the caller
 * runs the A1 path. */
#include "anim_vita.h"
#include "guest_preemption.h"
#include <psprecomp/recomp_rt.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(VA_NEON_TEST)   /* desktop: the NEON path over tests/particle_vector_test.h */
#include "tests/particle_vector_test.h"
#define VA_NEON 1
#elif defined(__ARM_NEON) && !defined(VA_NO_NEON)
#include <arm_neon.h>
#define VA_NEON 1
#endif
#ifdef __clang__
#pragma clang fp contract(off)
#endif

/* street-fix bones: the slerp weights without libm (acosf and three sinf per
 * track, 0.4 ms a frame in 08945DDC with the rest of advance). Not bit for bit:
 * weights within 4e-7 of the exact ones in float arithmetic. 0 restores libm. */
#define SHO_FIX_VA_FAST_SLERP 1
/* cpu/game. SHO_FIX_CPUGAME is set per file, see wall44.c.
 * SHO_FIX_CPUGAME_ANIMCLK: va_advance, va_pose and va_billboards read the clock on
 * entry and on exit only to fill PERF ANIM_VITA us= and to time its print. About 4 k
 * reads a second at 0.7 us in town, three times that in the seconds of a death
 * effect (run-chain4). Now every 16th call is timed and counts 16 times: us= is an
 * estimate. The game reads neither; the outputs of the three calls do not change. */
#ifndef SHO_FIX_CPUGAME
#define SHO_FIX_CPUGAME 1
#endif
#ifndef SHO_FIX_CPUGAME_ANIMCLK
#define SHO_FIX_CPUGAME_ANIMCLK SHO_FIX_CPUGAME
#endif
/* A2 (2026-11-18): the kernels made cheaper, same outputs. 0 restores every
 * piece below to the previous code (fx_native then gets the three calls back).
 *  FASTMAP  objects in RAM above the game module are reached through the
 *           runtime's RAM window (sho_spw) with one compare, not a call into
 *           the memory map per field; only while the runtime's own fast path
 *           would apply (sho_mem_write_ok: no observer, barrier, profiling).
 *  MARKS    write marks of one kernel call are merged into runs; two marks
 *           are merged only when fewer than 256 bytes lie between them, so the
 *           run covers exactly the same 256-byte write granules (a gap shorter
 *           than a granule cannot hold a whole one) with the same stamp (the
 *           runtime's stamp is the epoch, it moves only at a generation read).
 *           Flushed before every generation read, game call and return.
 *  SKELGEN  a skeleton's node block is compared byte for byte only when its
 *           write generation is newer than at import (as clips already are).
 *  BBFUSE   a dirty effect tree: the frame sync (08979E28) and the billboard
 *           walk (088E2AB0) in one visit per frame instead of two passes.
 *  FXCLIP   va_effect_clip: advance, pose and billboards of one effect slot in
 *           one call; bone world matrices the following sync recomputes anyway
 *           (dirty root, flag 0x2000) are not written by the pose. */
#ifndef SHO_FIX_ANIM_A2
#define SHO_FIX_ANIM_A2 1
#endif
#ifndef SHO_FIX_ANIM_A2_FASTMAP
#define SHO_FIX_ANIM_A2_FASTMAP SHO_FIX_ANIM_A2
#endif
#ifndef SHO_FIX_ANIM_A2_MARKS
#define SHO_FIX_ANIM_A2_MARKS SHO_FIX_ANIM_A2
#endif
#ifndef SHO_FIX_ANIM_A2_SKELGEN
#define SHO_FIX_ANIM_A2_SKELGEN SHO_FIX_ANIM_A2
#endif
#ifndef SHO_FIX_ANIM_A2_BBFUSE
#define SHO_FIX_ANIM_A2_BBFUSE SHO_FIX_ANIM_A2
#endif
#ifndef SHO_FIX_ANIM_A2_FXCLIP
#define SHO_FIX_ANIM_A2_FXCLIP SHO_FIX_ANIM_A2
#endif
#if SHO_FIX_ANIM_A2_FASTMAP && (defined(__vita__) || defined(VA_SPW_TEST)) && !defined(VA_NO_SPW)
#define VA_FASTMAP 1
#else
#define VA_FASTMAP 0
#endif

unsigned long long va_guest_entries[VA_G_COUNT];

/* ------------------------------------------------------------------ guest view */
#define VA_STD_APPLY   0x0894B1A8u   /* RpHAnim standard: quaternion + translation */
#define VA_STD_INTERP  0x0894AE10u
#define VA_RICH_APPLY  0x088E5E60u   /* the game's 0x44A07195: + scale */
#define VA_RICH_INTERP 0x088E61D8u
#define VA_RW_GLOBALS  0x08cf8634u   /* RwEngineInstance */
#define VA_MATRIX_MODULE 0x08d8ab60u /* matrix module offset: +0xc tolerances */
#define VA_VECTOR_MODULE 0x08d8ac0cu /* vector module offset: +8 point transform */
#define VA_POINT_DEFAULT 0x08995EECu
#define VA_PLUGIN_OFFSET 0x089f54a0u /* billboard plugin offset in RwFrame */
#define VA_FLIP_PENDING  0x089f54a4u
#define VA_FLIP_MATRIX   0x08d46070u

#if VA_FASTMAP
struct sho_spw_t { uint32_t lo, span; const uint8_t *base; };
extern struct sho_spw_t sho_spw;
extern int sho_mem_write_ok;
#define VA_WRITE_OK sho_mem_write_ok
#else
#define VA_WRITE_OK 1
#endif
static inline void *va_map(uint32_t a, uint32_t n) {
#if VA_FASTMAP
    if (__builtin_expect(sho_mem_write_ok && sho_spw.span >= n && a - sho_spw.lo <= sho_spw.span + 4u - n, 1))
        return (uint8_t *)sho_spw.base + (a - PSP_RAM_BASE);
#endif
    return psp_mem_ptr(a & PSP_ADDR_MASK, n);
}
/* write marks, merged per kernel call (SHO_FIX_ANIM_A2_MARKS) */
enum { A2_FX, A2_FX_DONE, A2_FX_DEFER_POSE, A2_DEFERRED_WORLDS, A2_TRUSTED_SAMPLES, A2_BB_FUSED, A2_MARKS_IN, A2_MARKS_OUT,
       A2_SKEL_GEN, A2_SKEL_CMP, A2_COUNT };
static unsigned long long va_a2[A2_COUNT];
static unsigned long long va_stat[16];
enum { S_ADV, S_ADV_FALLBACK, S_POSE, S_POSE_FALLBACK, S_POSE_HOST, S_POSE_RECORDS, S_BB, S_BB_FALLBACK,
       S_BB_FRAMES, S_CLIP_IMPORT, S_SKEL_IMPORT, S_BONES, S_US, S_LOOP_NOTIFY, S_CALLBACKS, S_TRACKS };
_Static_assert((int)A2_COUNT <= (int)VA_FX_A2_N && 16 <= (int)VA_FX_STAT_N, "va_fx_job counters");
/* FXCLIPX (2026-11-21): the state of one kernel run. va_cx0 is the game thread's (the
 * globals as before); an effect clip run in fx_mc's phase X (va_fx_run) has its own: its
 * merged marks, its counters (added to the globals by va_fx_finish on the game thread),
 * and job != 0, which in the kernels means: no game call, no write-generation read, no
 * host cache lookup (the caches were looked up by va_fx_prepare on the game thread), the
 * dirty-frame list link noted in the job instead of made (va_fx_finish makes it). */
typedef struct {
    uint32_t mb_lo, mb_hi;   /* the pending run [lo, hi), empty when equal */
    int mb_on;
    unsigned long long *stat, *a2;
    va_fx_job *job;
    void *buf;               /* job: room for the products of a no-matrix hierarchy (va_m[256]) */
} va_cx;
static va_cx va_cx0 = { 0u, 0u, 0, va_stat, va_a2, 0, 0 };
static void va_mark_flush(va_cx *x) {
    if (x->mb_hi != x->mb_lo) { x->a2[A2_MARKS_OUT]++; psp_mem_mark_write(x->mb_lo, x->mb_hi - x->mb_lo); }
    x->mb_lo = x->mb_hi = 0;
}
static inline void va_mark(va_cx *x, uint32_t a, uint32_t n) {
    a &= PSP_ADDR_MASK;
#if SHO_FIX_ANIM_A2_MARKS
    if (x->mb_on && n) {
        x->a2[A2_MARKS_IN]++;
        if (x->mb_hi != x->mb_lo) {
            if (a <= x->mb_hi + 255u && a + n + 255u >= x->mb_lo) {   /* overlaps, or a gap under one granule */
                if (a < x->mb_lo) x->mb_lo = a;
                if (a + n > x->mb_hi) x->mb_hi = a + n;
                return;
            }
            va_mark_flush(x);
        }
        x->mb_lo = a; x->mb_hi = a + n;
        return;
    }
#endif
    x->a2[A2_MARKS_OUT]++;
    psp_mem_mark_write(a, n);
}
static inline int va_batch_begin(va_cx *x) { const int was = x->mb_on; va_mark_flush(x); x->mb_on = SHO_FIX_ANIM_A2_MARKS && VA_WRITE_OK; return was; }
static inline void va_batch_end(va_cx *x, int was) { va_mark_flush(x); x->mb_on = was; }
/* write generations and game calls (game thread only): pending marks first */
static uint64_t va_gen(uint32_t a, uint32_t n) { va_mark_flush(&va_cx0); return psp_mem_range_generation(a & PSP_ADDR_MASK, n); }
static uint64_t va_gen_since(uint32_t a, uint32_t n, uint64_t since, uint32_t (*spans)[2], unsigned max, unsigned *count) {
    va_mark_flush(&va_cx0);
    return psp_mem_range_generation_since(a & PSP_ADDR_MASK, n, since, spans, max, count);
}
static unsigned va_guest_calls;   /* game code ran (events, acquire/release) */
static uint32_t va_guest(uint32_t fn, uint32_t a0, uint32_t a1) {
    const uint32_t args[2] = { a0, a1 };
    va_mark_flush(&va_cx0);
    va_guest_calls++;
    return psp_call_guest(fn, args, 2);
}
static inline uint32_t va_rw(const void *p, unsigned o) { uint32_t v; memcpy(&v, (const uint8_t *)p + o, 4); return v; }
static inline float va_rf(const void *p, unsigned o) { float v; memcpy(&v, (const uint8_t *)p + o, 4); return v; }
static inline uint32_t va_fbits(float f) { uint32_t v; memcpy(&v, &f, 4); return v; }

#ifdef PSPRECOMP_VITA_NATIVE_SYNC
extern volatile uint32_t sho_prof_fn;
extern unsigned sho_probe_budget;
void sho_probe_slow(uint32_t);
static inline void va_tag(uint32_t pc) {
    sho_prof_fn = pc;
    if (__builtin_expect(--sho_probe_budget == 0u, 0)) sho_probe_slow(pc);
}
#else
static inline void va_tag(uint32_t pc) { (void)pc; }
#endif
static inline void va_enter(uint32_t pc) { va_tag(pc); GUEST_PREEMPT_CHECK(pc); }
uint64_t sho_pool_us(void);

/* ------------------------------------------------------------------ host math */
typedef struct { float f[16]; } va_m;   /* RwMatrix: right, up, at, pos rows; f[3] = flags word */
static inline uint32_t va_flags(const va_m *m) { return va_fbits(m->f[3]); }
static inline void va_set_flags(va_m *m, uint32_t w) { memcpy(&m->f[3], &w, 4); }
static inline void va_ident(va_m *m, uint32_t flags) {
    memset(m, 0, sizeof *m); m->f[0] = m->f[5] = m->f[10] = m->f[15] = 1.0f; va_set_flags(m, flags);
}
/* out = l * r (affine, row vectors); flags = l & r; pads 0,0,1. out may alias. */
static inline void va_mul(va_m *out, const va_m *l, const va_m *r) {
    const uint32_t flags = va_flags(l) & va_flags(r);
#ifdef VA_NEON
    const float32x4_t r0 = vld1q_f32(r->f), r1 = vld1q_f32(r->f + 4), r2 = vld1q_f32(r->f + 8), r3 = vld1q_f32(r->f + 12);
    /* row = ((l0 r0 + l1 r1) + l2 r2) (+ pos): the scalar order, VMLA is not fused */
#define VA_ROW(k) vaddq_f32(vaddq_f32(vmulq_f32(vdupq_n_f32(l->f[k]), r0), vmulq_f32(vdupq_n_f32(l->f[k + 1]), r1)), vmulq_f32(vdupq_n_f32(l->f[k + 2]), r2))
    const float32x4_t o0 = VA_ROW(0), o1 = VA_ROW(4), o2 = VA_ROW(8), o3 = vaddq_f32(VA_ROW(12), r3);
#undef VA_ROW
    vst1q_f32(out->f, o0); vst1q_f32(out->f + 4, o1); vst1q_f32(out->f + 8, o2); vst1q_f32(out->f + 12, o3);
#else
    va_m d;
    for (unsigned row = 0; row < 4; row++)
        for (unsigned c = 0; c < 3; c++) {
            const float v = (l->f[row * 4] * r->f[c] + l->f[row * 4 + 1] * r->f[4 + c]) + l->f[row * 4 + 2] * r->f[8 + c];
            d.f[row * 4 + c] = row == 3 ? v + r->f[12 + c] : v;
        }
    *out = d;
#endif
    out->f[7] = out->f[11] = 0.0f; out->f[15] = 1.0f; va_set_flags(out, flags);
}
/* rotation of a unit quaternion (x y z w), translation t, flags 3 (standard key) */
static inline void va_key_matrix(va_m *m, const float *q, const float *t) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float xx = x * x, yy = y * y, zz = z * z, xy = x * y, xz = x * z, yz = y * z;
    m->f[0] = 1.0f - 2.0f * (yy + zz); m->f[1] = 2.0f * (xy + w * z); m->f[2] = 2.0f * (xz - w * y);
    m->f[4] = 2.0f * (xy - w * z); m->f[5] = 1.0f - 2.0f * (xx + zz); m->f[6] = 2.0f * (yz + w * x);
    m->f[8] = 2.0f * (xz + w * y); m->f[9] = 2.0f * (yz - w * x); m->f[10] = 1.0f - 2.0f * (xx + yy);
    m->f[12] = t[0]; m->f[13] = t[1]; m->f[14] = t[2];
    m->f[7] = m->f[11] = 0.0f; m->f[15] = 1.0f; va_set_flags(m, 3u);
}
/* rows scaled by s (the game's scaled key), flags 0 */
static inline void va_scaled_key_matrix(va_m *m, const float *q, const float *t, const float *s) {
    va_key_matrix(m, q, t);
    for (unsigned row = 0; row < 3; row++) for (unsigned c = 0; c < 3; c++) m->f[row * 4 + c] *= s[row];
    va_set_flags(m, 0u);
}
#if SHO_FIX_VA_FAST_SLERP
/* acos on [0, 1]: Abramowitz & Stegun 4.4.46 */
static inline float va_acos01(float x) {
    float p = -0.0012624911f;
    p = p * x + 0.0066700901f; p = p * x - 0.0170881256f; p = p * x + 0.0308918810f;
    p = p * x - 0.0501743046f; p = p * x + 0.0889789874f; p = p * x - 0.2145988016f;
    p = p * x + 1.5707963050f;
    return sqrtf(1.0f - x) * p;
}
/* sin on [0, pi/2]: Chebyshev fit of sin(x)/x in x^2 */
static inline float va_sin_quarter(float x) {
    const float s = x * x;
    float p = 2.60510774e-06f;
    p = p * s - 0.000198090172f; p = p * s + 0.00833304971f; p = p * s - 0.166666582f;
    return x * (p * s + 1.0f);
}
/* sin(angle) of angle = acos(d), d in [0, 1]; (1-d)(1+d) keeps its digits near 1 */
static inline float va_sin_of_acos(float d) { return sqrtf((1.0f - d) * (1.0f + d)); }
/* wa = sin((1-t) angle) / den, wb = sin(t angle) / den; t outside [0, 1] (a time
 * before the first key) leaves the polynomial's range and takes libm. */
static inline void va_slerp_weights(float angle, float den, float t, float *wa, float *wb) {
    if (t >= 0.0f && t <= 1.0f) {
        const float inv = 1.0f / den;
        *wa = va_sin_quarter((1.0f - t) * angle) * inv; *wb = va_sin_quarter(t * angle) * inv;
    } else { *wa = sinf((1.0f - t) * angle) / den; *wb = sinf(t * angle) / den; }
}
#endif
/* RtQuatSlerp as the standard interpolator uses it */
static inline void va_slerp(float out[4], const float a[4], const float b[4], float t) {
    float dot = ((a[0] * b[0] + a[1] * b[1]) + a[2] * b[2]) + a[3] * b[3];
    dot = fminf(1.0f, fmaxf(-1.0f, dot));
    float wa = 1.0f - t, wb = t;
    if (dot < 0.998046875f) {
#if SHO_FIX_VA_FAST_SLERP
        const float d = fabsf(dot), den = va_sin_of_acos(d);
        if (den < 0.00005f) { memcpy(out, a, 16); return; }
        va_slerp_weights(va_acos01(d), den, t, &wa, &wb);
#else
        const float angle = acosf(fabsf(dot)), den = sinf(angle);
        if (den < 0.00005f) { memcpy(out, a, 16); return; }
        wa = sinf((1.0f - t) * angle) / den; wb = sinf(t * angle) / den;
#endif
        if (dot < 0.0f) wb = -wb;
    }
    float d[4];
    for (unsigned k = 0; k < 4; k++) d[k] = wa * a[k] + wb * b[k];
    memcpy(out, d, 16);
}
static inline void va_v3_norm(float v[3]) {
    float l = sqrtf((v[0] * v[0] + v[1] * v[1]) + v[2] * v[2]);
    if (0.0f < l) l = 1.0f / l;
    v[0] *= l; v[1] *= l; v[2] *= l;
}
static inline void va_cross(float o[3], const float a[3], const float b[3]) {
    const float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    o[0] = x; o[1] = y; o[2] = z;
}

/* ------------------------------------------------------------------ statistics */
/* sampled time per kind of call (PERF ANIM_A2): advance, pose, billboards, effect clip */
enum { K_ADV, K_POSE, K_BB, K_FX, K_KINDS };
static unsigned long long va_kus[K_KINDS], va_kn[K_KINDS];
#if SHO_FIX_CPUGAME_ANIMCLK
static unsigned va_clock_calls;
static inline uint64_t va_clock(void) { return ++va_clock_calls & 15u ? 0u : sho_pool_us(); }
static inline void va_spent_k(uint64_t t0, unsigned k) {
    if (!t0) return;
    const uint64_t d = sho_pool_us() - t0;
    va_stat[S_US] += d * 16u; va_kus[k] += d; va_kn[k]++;
}
#else
static inline uint64_t va_clock(void) { return sho_pool_us(); }
static inline void va_spent_k(uint64_t t0, unsigned k) { const uint64_t d = sho_pool_us() - t0; va_stat[S_US] += d; va_kus[k] += d; va_kn[k]++; }
#endif
static double va_per(unsigned k) { return va_kn[k] ? (double)va_kus[k] / (double)va_kn[k] : 0.0; }
static void va_report(uint64_t now) {
    static uint64_t next;
#if SHO_FIX_CPUGAME_ANIMCLK
    if (!now) return;
#endif
    if (now < next) return;
    next = now + 10000000u;
    fprintf(stderr, "PERF ANIM_A2 on=%d fx=%llu fx_done=%llu fx_defer_pose=%llu deferred_worlds=%llu trusted_samples=%llu bb_fused=%llu "
            "marks_in=%llu marks_out=%llu skel_gen=%llu skel_cmp=%llu us_per_call adv=%.1f pose=%.1f bb=%.1f fx=%.1f sampled=%llu/%llu/%llu/%llu\n",
            SHO_FIX_ANIM_A2, va_a2[A2_FX], va_a2[A2_FX_DONE], va_a2[A2_FX_DEFER_POSE], va_a2[A2_DEFERRED_WORLDS], va_a2[A2_TRUSTED_SAMPLES],
            va_a2[A2_BB_FUSED], va_a2[A2_MARKS_IN], va_a2[A2_MARKS_OUT], va_a2[A2_SKEL_GEN], va_a2[A2_SKEL_CMP],
            va_per(K_ADV), va_per(K_POSE), va_per(K_BB), va_per(K_FX), va_kn[K_ADV], va_kn[K_POSE], va_kn[K_BB], va_kn[K_FX]);
    fprintf(stderr, "PERF ANIM_VITA advance=%llu adv_fallback=%llu pose=%llu pose_fallback=%llu pose_host=%llu pose_records=%llu "
            "billboards=%llu bb_fallback=%llu bb_frames=%llu clip_imports=%llu skel_imports=%llu bones=%llu tracks=%llu loops=%llu callbacks=%llu us=%llu "
            "guest_088E2AB0=%llu guest_08976E54=%llu guest_08976CA0=%llu guest_0894588C=%llu a1_08945DDC=%llu a1_0894A5E4=%llu a1_08949D10=%llu guest_088E31AC=%llu\n",
            va_stat[S_ADV], va_stat[S_ADV_FALLBACK], va_stat[S_POSE], va_stat[S_POSE_FALLBACK], va_stat[S_POSE_HOST], va_stat[S_POSE_RECORDS],
            va_stat[S_BB], va_stat[S_BB_FALLBACK], va_stat[S_BB_FRAMES], va_stat[S_CLIP_IMPORT], va_stat[S_SKEL_IMPORT], va_stat[S_BONES],
            va_stat[S_TRACKS], va_stat[S_LOOP_NOTIFY], va_stat[S_CALLBACKS], va_stat[S_US],
            va_guest_entries[VA_G_088E2AB0], va_guest_entries[VA_G_08976E54], va_guest_entries[VA_G_08976CA0], va_guest_entries[VA_G_0894588C],
            va_guest_entries[VA_G_08945DDC], va_guest_entries[VA_G_0894A5E4], va_guest_entries[VA_G_08949D10], va_guest_entries[VA_G_088E31AC]);
}
static unsigned va_tick;   /* LRU clock: one step per boundary call */

/* ------------------------------------------------------------------ clips */
/* One imported animation. Tracks are the interpolator's nodes; key k of
 * track n is keys[first[n] + k], in time order. */
#define VA_VALS 10   /* q x y z w, t x y z, s x y z (rich only) */
typedef struct {
    uint32_t anim, keys, frames, type, nodes, key_stride, interp;
    uint32_t dur_bits, custom;
    uint64_t gen;
    unsigned serial, last_use;
    int rich, bad;       /* bad: this exact block does not import (not an RW stream) */
    uint32_t *first;     /* nodes + 1 */
    float *time;         /* frames */
    float *val;          /* frames * VA_VALS */
    uint32_t *stream;    /* frames: index in the guest key block */
    uint32_t *succ;      /* frames: stream index of the track's next key, or frames */
    uint8_t *raw;        /* the imported key block: a newer write generation is checked against it */
} va_clip;
#define VA_CLIPS 128
static va_clip va_clips[VA_CLIPS];
static unsigned va_clip_serial;

static void va_clip_free(va_clip *c) {
    free(c->first); free(c->time); free(c->val); free(c->stream); free(c->succ); free(c->raw);
    memset(c, 0, sizeof *c);
}
static unsigned va_hash(uint32_t a, unsigned bits) { return (unsigned)(((a >> 2) * 2654435761u) >> (32 - bits)); }

/* Build host tracks from the guest key block: the first `nodes` keys open the
 * tracks, the next `nodes` are their second keys, every later key names its
 * track by its previous key. */
static int va_clip_import(va_clip *c, uint32_t anim, const uint8_t *ah, uint32_t nodes, int rich, uint32_t interp) {
    const uint32_t frames = va_rw(ah, 4), keys = va_rw(ah, 16), ks = rich ? 0x30u : 0x24u;
    if (!nodes || nodes > 512u || frames < 2u * nodes || frames > 65536u) return 0;
    const uint8_t *k = va_map(keys, frames * ks);
    if (!k) return 0;
    va_clip n; memset(&n, 0, sizeof n);
    n.first = malloc((nodes + 1) * sizeof *n.first);
    n.time = malloc(frames * sizeof *n.time);
    n.val = malloc((size_t)frames * VA_VALS * sizeof *n.val);
    n.stream = malloc(frames * sizeof *n.stream);
    n.succ = malloc(frames * sizeof *n.succ);
    n.raw = malloc(frames * ks);
    uint32_t *track = malloc(frames * sizeof *track), *count = calloc(nodes, sizeof *count), *at = malloc(nodes * sizeof *at);
    uint32_t *last = malloc(nodes * sizeof *last);
    int ok = n.first && n.time && n.val && n.stream && n.succ && n.raw && track && count && at && last;
    if (ok) memcpy(n.raw, k, frames * ks);
    for (uint32_t i = 0; ok && i < frames; i++) {
        uint32_t t;
        if (i < 2u * nodes) t = i % nodes;
        else {
            const uint32_t prev = va_rw(k, i * ks);
            if (prev < keys || (prev - keys) % ks || (prev - keys) / ks >= i) { ok = 0; break; }
            const uint32_t pi = (prev - keys) / ks;
            t = track[pi];
            if (last[t] != pi) { ok = 0; break; }   /* not the track's newest key: not an RW stream */
        }
        track[i] = t; last[t] = i; count[t]++;
    }
    if (ok) {
        uint32_t o = 0;
        for (uint32_t t = 0; t < nodes; t++) { n.first[t] = at[t] = o; o += count[t]; }
        n.first[nodes] = o;
        for (uint32_t i = 0; i < frames; i++) {
            const uint32_t t = track[i], j = at[t]++;
            const uint8_t *src = k + i * ks;
            n.stream[j] = i; n.time[j] = va_rf(src, 4);
            float *v = n.val + (size_t)j * VA_VALS;
            memcpy(v, src + 8, 7 * 4);   /* q, t */
            if (rich) memcpy(v + 7, src + 36, 12); else v[7] = v[8] = v[9] = 1.0f;
        }
        for (uint32_t t = 0; t < nodes; t++)
            for (uint32_t j = n.first[t]; j < n.first[t + 1]; j++)
                n.succ[j] = j + 1 < n.first[t + 1] ? n.stream[j + 1] : frames;
    }
    free(track); free(count); free(at); free(last);
    if (!ok) { va_clip_free(&n); return 0; }
    va_clip_free(c);
    *c = n;
    c->anim = anim; c->keys = keys; c->frames = frames; c->type = va_rw(ah, 0); c->nodes = nodes;
    c->key_stride = ks; c->interp = interp; c->dur_bits = va_rw(ah, 12); c->custom = va_rw(ah, 20);
    c->rich = rich; c->gen = va_gen(keys, frames * ks);
    c->serial = ++va_clip_serial;
    va_stat[S_CLIP_IMPORT]++;
    return 1;
}
/* Unchanged since import: no newer write, or the newer writes (a neighbour
 * sharing a 256-byte granule) left the key bytes as imported. */
static int va_clip_same(va_clip *c, uint32_t ks) {
    const uint32_t bytes = c->frames * ks;
    uint32_t spans[8][2]; unsigned n = 0;
    const uint64_t gen = va_gen_since(c->keys, bytes, c->gen, spans, 8, &n);
    if (gen <= c->gen) return 1;
    if (!c->raw) return 0;   /* a negative entry: import again */
    const uint8_t *k = va_map(c->keys, bytes);
    if (!k) return 0;
    for (unsigned i = 0; i < n; i++) if (memcmp(k + spans[i][0], c->raw + spans[i][0], spans[i][1] - spans[i][0])) return 0;
    c->gen = gen;
    return 1;
}
static va_clip *va_clip_get(uint32_t anim, uint32_t nodes, int rich, uint32_t interp) {
    const uint8_t *ah = va_map(anim, 24);
    if (!ah) return 0;
    const uint32_t frames = va_rw(ah, 4), keys = va_rw(ah, 16), ks = rich ? 0x30u : 0x24u;
    const unsigned h = va_hash(anim ^ nodes, 7);
    va_clip *victim = 0;
    for (unsigned p = 0; p < 8; p++) {
        va_clip *c = &va_clips[(h + p) & (VA_CLIPS - 1)];
        if (c->anim == anim && c->nodes == nodes && c->rich == rich) {
            if (c->keys == keys && c->frames == frames && c->type == va_rw(ah, 0) && c->dur_bits == va_rw(ah, 12) &&
                c->interp == interp && c->custom == va_rw(ah, 20) && va_clip_same(c, ks)) {
                c->last_use = va_tick; return c->bad ? 0 : c;
            }
            victim = c; break;   /* changed in place: re-import into this slot */
        }
        if (!victim || !c->anim || (victim->anim && c->last_use < victim->last_use)) victim = c;
    }
    if (!va_clip_import(victim, anim, ah, nodes, rich, interp)) {
        va_clip_free(victim);
        victim->anim = anim; victim->keys = keys; victim->frames = frames; victim->type = va_rw(ah, 0); victim->nodes = nodes;
        victim->rich = rich; victim->interp = interp; victim->dur_bits = va_rw(ah, 12); victim->custom = va_rw(ah, 20);
        victim->gen = va_gen(keys, frames * ks); victim->bad = 1; victim->last_use = va_tick;
        return 0;
    }
    victim->last_use = va_tick;
    return victim;
}

/* ------------------------------------------------------------------ players */
/* Host state of one RtAnimInterpolator: the cursor of every track and the
 * last sample, plus what this subsystem last wrote to the guest object so a
 * write by anyone else (clip start, backward step, blend) is noticed. */
typedef struct {
    uint32_t ip, anim;
    unsigned clip_serial, last_use, nodes;
    uint32_t time_bits, next_key;
    uint64_t rec_gen;
    int rich, fresh;
    uint16_t *cursor;   /* nodes: key index within the track */
    float *sample;      /* nodes * VA_VALS */
} va_player;
#define VA_PLAYERS 256
static va_player va_players[VA_PLAYERS];

static va_player *va_player_find(uint32_t ip) {
    const unsigned h = va_hash(ip, 8);
    for (unsigned p = 0; p < 8; p++) {
        va_player *s = &va_players[(h + p) & (VA_PLAYERS - 1)];
        if (s->ip == ip) return s;
    }
    return 0;
}
static va_player *va_player_get(uint32_t ip, uint32_t nodes) {
    const unsigned h = va_hash(ip, 8);
    va_player *victim = 0;
    for (unsigned p = 0; p < 8; p++) {
        va_player *s = &va_players[(h + p) & (VA_PLAYERS - 1)];
        if (s->ip == ip) {
            if (s->nodes == nodes) { s->last_use = va_tick; return s; }
            victim = s; break;
        }
        if (!victim || !s->ip || (victim->ip && s->last_use < victim->last_use)) victim = s;
    }
    free(victim->cursor); free(victim->sample);
    memset(victim, 0, sizeof *victim);
    victim->cursor = calloc(nodes, sizeof *victim->cursor);
    victim->sample = malloc((size_t)nodes * VA_VALS * sizeof *victim->sample);
    if (!victim->cursor || !victim->sample) { free(victim->cursor); free(victim->sample); memset(victim, 0, sizeof *victim); return 0; }
    victim->ip = ip; victim->nodes = nodes; victim->last_use = va_tick;
    return victim;
}

/* The animation format's acquire/release (compressed clips keep their decoded
 * keys in a refcounted cache): game code, called as the original reset does. */
static void va_anim_notify(uint32_t anim, uint32_t acquire) {
    const uint32_t *a = va_map(anim, 4);
    if (!a) return;
    const uint32_t *type = va_map(a[0], 0x34);
    if (!type || !type[12]) return;
    va_stat[S_LOOP_NOTIFY]++;
    va_guest(type[12], anim, acquire);
}

/* Interpolate track samples between keys a and b at `time` (0894AE10 /
 * 088E61D8 semantics, the latter's scalar weights included). */
static inline void va_sample(float *out, const va_clip *c, uint32_t a, uint32_t b, float time) {
    const float ta = c->time[a], u = (time - ta) / (c->time[b] - ta);
    const float *va = c->val + (size_t)a * VA_VALS, *vb = c->val + (size_t)b * VA_VALS;
    if (!c->rich) {
        for (unsigned i = 4; i < 7; i++) out[i] = va[i] + u * (vb[i] - va[i]);
        va_slerp(out, va, vb, u);
        out[7] = out[8] = out[9] = 1.0f;
        return;
    }
    float qb[4]; memcpy(qb, vb, 16);
    float dot = ((va[0] * qb[0] + va[1] * qb[1]) + va[2] * qb[2]) + va[3] * qb[3];
    if (dot < 0.0f) { for (unsigned i = 0; i < 4; i++) qb[i] = -qb[i]; dot = -dot; }
    float wa = 1.0f - u, wb = u;
#if SHO_FIX_VA_FAST_SLERP
    if (dot < 0.999f) va_slerp_weights(va_acos01(dot), va_sin_of_acos(dot), u, &wa, &wb);
#else
    if (dot < 0.999f) { const float angle = acosf(dot), den = sinf(angle); wa = sinf(wa * angle) / den; wb = sinf(u * angle) / den; }
#endif
    for (unsigned i = 0; i < 4; i++) out[i] = wa * va[i] + wb * qb[i];
    for (unsigned i = 4; i < 10; i++) out[i] = va[i] + wb * (vb[i] - va[i]);
}

/* RtAnimInterpolator (0x4c header, records at +0x4c):
 * +0 anim, +4 time, +8 next key, +c timed cb, +10 data, +14 cb time,
 * +18 loop cb, +1c data, +24 record size, +28 key size, +2c nodes,
 * +3c apply, +40 blend, +44 interpolate. Record: key1, key2, value. */
#define VA_PC_ADVANCE 0x08945DDCu
#define VA_PC_POSE    0x0894A5E4u
#define VA_PC_POSE_NM 0x08949D10u
#define VA_PC_BB      0x088E31ACu
/* dt > 0; t0: the sampled clock of the caller's PERF kind, 0 when not timed here */
int amc_callback(uint32_t fn, uint32_t interp, uint32_t data, int *keep) __attribute__((weak));
static uint32_t va_clip_cb(uint32_t fn, uint32_t a0, uint32_t a1) {
    int keep;
    if (amc_callback) { va_mark_flush(&va_cx0); if (amc_callback(fn, a0, a1, &keep)) return (uint32_t)keep; }
    return va_guest(fn, a0, a1);   /* not reached (PERF ANIM_MC cb_unknown) */
}
/* the acquire/release function va_anim_notify would call for anim (0: none, no game code) */
static uint32_t va_notify_fn(uint32_t anim) {
    const uint32_t *a = va_map(anim, 4);
    const uint32_t *type = a ? va_map(a[0], 0x34) : 0;
    return type ? type[12] : 0u;
}
/* FXCLIPX: the host objects va_fx_prepare looked up for the job, when they still are
 * the ones the lookup would return (0: the kernel declines, nothing written) */
static va_clip *va_job_clip(const va_fx_job *j, uint32_t anim, uint32_t nodes, int rich, uint32_t interp) {
    va_clip *c = j->clip;
    return c && c->serial == j->clip_serial && !c->bad && c->anim == anim && c->nodes == nodes && c->rich == rich && c->interp == interp ? c : 0;
}
static va_player *va_job_player(const va_fx_job *j, uint32_t ipa) {
    va_player *pl = j->player;
    return pl && pl->ip == ipa && pl->cursor == j->cursor ? pl : 0;
}
static int va_advance_k(va_cx *x, uint32_t ipa, float dt, uint64_t t0) {
    va_fx_job *const job = x->job;
    if (!job) va_tick++;
    uint8_t *ip = va_map(ipa, 0x4c);
    if (!ip) goto fallback;
    const uint32_t interp = va_rw(ip, 0x44), rs = va_rw(ip, 0x24), ks = va_rw(ip, 0x28);
    const int32_t nodes = (int32_t)va_rw(ip, 0x2c);
    int rich;
    if (interp == VA_STD_INTERP && rs == 0x24u && ks == 0x24u) rich = 0;
    else if (interp == VA_RICH_INTERP && rs == 0x30u && ks == 0x30u) rich = 1;
    else goto fallback;
    if (nodes <= 0 || nodes > 512) goto fallback;
    uint32_t anim = va_rw(ip, 0);
    const uint8_t *ah = va_map(anim, 24);
    if (!ah) goto fallback;
    const float duration = va_rf(ah, 12);
    if (!(duration > 0.0f)) goto fallback;
    uint8_t *rec = va_map(ipa + 0x4c, (uint32_t)nodes * rs);
    if (!rec) goto fallback;
    va_clip *c = job ? va_job_clip(job, anim, (uint32_t)nodes, rich, interp) : va_clip_get(anim, (uint32_t)nodes, rich, interp);
    if (!c) goto fallback;
    va_player *pl = job ? va_job_player(job, ipa) : va_player_get(ipa, (uint32_t)nodes);
    if (!pl || (job && pl->nodes != (unsigned)nodes)) goto fallback;

    /* Time, events and looping exactly as the game's interpolator. */
    const float when = va_rf(ip, 0x14), before = va_rf(ip, 4);
    float time = before + dt;
    int hit = before < when && when <= time, looped = 0;
    if (duration < time) {
        do { time -= duration; hit |= when <= time; looped = 1; } while (duration < time);
    }
    /* a job runs no game code: a tick that would (acquire/release on the reset, clip
     * events) is declined here, before any write (va_fx_prepare predicted it already) */
    if (job && (((looped || va_rw(ip, 8) == 0u) && va_notify_fn(anim)) || (hit && va_rw(ip, 0x0c)) || (looped && va_rw(ip, 0x18)))) goto fallback;
    x->stat[S_ADV]++;
    int reset = looped || va_rw(ip, 8) == 0u;
    /* Someone else moved the interpolator (clip start, backward step,
     * another advance): the cursors restart from the guest's own time. */
    if (!pl->fresh || pl->anim != anim || pl->clip_serial != c->serial || pl->rich != rich ||
        pl->time_bits != va_fbits(before) || pl->next_key != va_rw(ip, 8)) reset = 1;
    if (looped || va_rw(ip, 8) == 0u) {
        if (!job) {
            /* the reset's release/acquire may re-decode a compressed clip */
            va_anim_notify(anim, 0); va_anim_notify(anim, 1);
            ip = va_map(ipa, 0x4c); rec = va_map(ipa + 0x4c, (uint32_t)nodes * rs);
            if (!ip || !rec) { x->stat[S_ADV]--; goto fallback; }
            c = va_clip_get(anim, (uint32_t)nodes, rich, interp);
            if (!c) {   /* the format no longer imports: leave a clean reset for the old path */
                x->stat[S_ADV]--; goto fallback;
            }
            pl = va_player_get(ipa, (uint32_t)nodes);   /* guest code ran: slots may have moved */
            if (!pl) { x->stat[S_ADV]--; goto fallback; }
        }   /* a job: no acquire/release function (above), so no game code ran and the lookups stand */
        reset = 1;
    }
    if (reset) memset(pl->cursor, 0, (size_t)nodes * sizeof *pl->cursor);
    pl->anim = anim; pl->clip_serial = c->serial; pl->rich = rich;

    /* Per track: the bracketing keys at `time`, the sample, the record. */
    uint32_t next = c->frames;
    for (uint32_t n = 0; n < (uint32_t)nodes; n++) {
        const uint32_t f0 = c->first[n], f1 = c->first[n + 1];
        uint32_t j = f0 + pl->cursor[n];
        while (j + 2 < f1 && c->time[j + 1] <= time) j++;
        while (j > f0 && time < c->time[j]) j--;
        pl->cursor[n] = (uint16_t)(j - f0);
        float *s = pl->sample + (size_t)n * VA_VALS;
        va_sample(s, c, j, j + 1, time);
        uint8_t *r = rec + n * rs;
        const uint32_t k1 = c->keys + c->stream[j] * c->key_stride, k2 = c->keys + c->stream[j + 1] * c->key_stride;
        memcpy(r, &k1, 4); memcpy(r + 4, &k2, 4);
        memcpy(r + 8, s, rich ? 40u : 28u);
        if (c->succ[j + 1] < next) next = c->succ[j + 1];
    }
    x->stat[S_TRACKS] += (uint32_t)nodes;
    const uint32_t next_key = c->keys + next * c->key_stride;
    memcpy(ip + 4, &time, 4); memcpy(ip + 8, &next_key, 4);
    va_mark(x, ipa + 4, 8);
    va_mark(x, ipa + 0x4c, (uint32_t)nodes * rs);
    pl->time_bits = va_fbits(time); pl->next_key = next_key;
    /* a job reads no write generation: the records' one is left unknown, so a later pose
     * that is not this advance's own (not trusted) takes the records, the same values */
    pl->rec_gen = job ? ~0ull : va_gen(ipa + 0x4c, (uint32_t)nodes * rs);
    pl->fresh = 1;
    if (!job) va_spent_k(t0, K_ADV);
    if (job) return 1;   /* no events (declined above) */

    /* Clip events: game callbacks, after every write. */
    const uint32_t timed = va_rw(ip, 0x0c), loop = va_rw(ip, 0x18);
    if (hit && timed) {
        x->stat[S_CALLBACKS]++;
        if (!va_clip_cb(timed, ipa, va_rw(ip, 0x10))) { ip = va_map(ipa, 0x4c); if (ip) { memset(ip + 0x0c, 0, 4); va_mark(x, ipa + 0x0c, 4); } }
    }
    if (looped && loop) {
        ip = va_map(ipa, 0x4c);
        if (ip) {
            x->stat[S_CALLBACKS]++;
            if (!va_clip_cb(va_rw(ip, 0x18), ipa, va_rw(ip, 0x1c))) { ip = va_map(ipa, 0x4c); if (ip) { memset(ip + 0x18, 0, 4); va_mark(x, ipa + 0x18, 4); } }
        }
    }
    return 1;
fallback:
    x->stat[S_ADV_FALLBACK]++;
    if (!job) { va_player *pl = va_player_find(ipa); if (pl) pl->fresh = 0; }
    return 0;
}
int va_advance(uint32_t ipa, float dt) {
    if (!(dt > 0.0f)) return 1;   /* the original does nothing */
    va_enter(VA_PC_ADVANCE);
    const uint64_t t0 = va_clock();
    const int was = va_batch_begin(&va_cx0);
    const int r = va_advance_k(&va_cx0, ipa, dt, t0);
    va_batch_end(&va_cx0, was);
    va_report(t0);
    return r;
}

/* ------------------------------------------------------------------ frames */
/* RwFrame: +3 private flags, +4 parent, +8 dirty link, +10 local, +50 world,
 * +90 attachments, +98 child, +9c sibling, +a0 root. These are the game's
 * scene objects; the subsystem writes their matrices as its output. */
typedef struct {
    uint8_t tag[4]; uint32_t parent, link[2];
    va_m local, world;
    uint32_t att[2], child, sibling, root;
} va_frame;
_Static_assert(sizeof(va_frame) == 0xa4, "RwFrame");
static inline va_frame *va_f(uint32_t a) { return a ? va_map(a, sizeof(va_frame)) : 0; }

/* matrices only (RW 08979E28 / 08979EB8): no attachment notification */
static void va_frame_children(va_cx *x, uint32_t fa, uint32_t inherited, unsigned depth) {
    while (fa && depth < 256) {
        va_frame *f = va_f(fa);
        if (!f) return;
        const uint32_t flags = inherited | f->tag[3];
        if (flags & 4u) {
            va_frame *p = va_f(f->parent);
            if (p) va_mul(&f->world, &f->local, &p->world);
            f->tag[3] &= (uint8_t)~4u;
            va_mark(x, fa, 0x90);
        }
        va_frame_children(x, f->child, flags, depth + 1);
        fa = f->sibling;
    }
}
static void va_frame_sync(va_cx *x, uint32_t roota) {
    va_frame *r = va_f(roota);
    if (!r) return;
    const uint8_t flags = r->tag[3];
    if (flags & 4u) r->world = r->local;
    va_frame_children(x, r->child, flags, 0);
    r->tag[3] = flags & 0xfau;
    va_mark(x, roota, 0x90);
}
/* RwFrameGetLTM (08976CA0) */
static va_m *va_world(va_cx *x, uint32_t a) {
    va_frame *f = va_f(a);
    if (!f) return 0;
    va_frame *r = va_f(f->root);
    if (r && (r->tag[3] & 1u)) va_frame_sync(x, f->root);
    return &f->world;
}
/* the list part of RwFrameUpdateObjects: roota+8 at the head of the engine's dirty frame list */
static void va_list_link(va_cx *x, uint32_t roota) {
    const uint32_t *g = va_map(VA_RW_GLOBALS, 4);
    if (!g) return;
    const uint32_t head = *g + 0xbc;
    uint32_t *sentinel = va_map(head, 8), *link = va_map(roota + 8, 8);
    if (!sentinel || !link) return;
    uint32_t *first = va_map(sentinel[0], 8);
    if (!first) return;
    link[0] = sentinel[0]; link[1] = head;
    first[1] = roota + 8; va_mark(x, sentinel[0] + 4, 4);
    sentinel[0] = roota + 8; va_mark(x, head, 4); va_mark(x, roota + 8, 8);
}
/* the list's globals readable: the link va_list_link makes for a root can be taken
 * for granted (a job notes it, va_fx_finish makes it) */
static __attribute__((unused)) int va_list_ok(void) {
    const uint32_t *g = va_map(VA_RW_GLOBALS, 4);
    const uint32_t *sentinel = g ? va_map(*g + 0xbc, 8) : 0;
    return sentinel && va_map(sentinel[0], 8);
}
/* add the root to the engine's dirty frame list (RwFrameUpdateObjects) */
static void va_queue_root(va_cx *x, uint32_t frame, uint8_t bits) {
    va_frame *f = va_f(frame);
    if (!f) return;
    const uint32_t roota = f->root;
    va_frame *r = va_f(roota);
    if (!r) return;
    const uint8_t prior = r->tag[3];
    if (!(prior & 3u)) {
        if (x->job) {   /* the link is the finish's, in slot order on the game thread */
            if (!x->job->link_root) x->job->link_root = roota; else if (x->job->link_root != roota) x->job->link_extra++;
        } else {
            const uint32_t *g = va_map(VA_RW_GLOBALS, 4);
            if (!g) return;
            const uint32_t head = *g + 0xbc;
            uint32_t *sentinel = va_map(head, 8), *link = va_map(roota + 8, 8);
            if (!sentinel || !link) return;
            if (!va_map(sentinel[0], 8)) return;
            va_list_link(x, roota);
        }
    }
    r->tag[3] = prior | bits; va_mark(x, roota + 3, 1);
}
static void va_mark_frame_dirty(va_cx *x, uint32_t frame) {   /* RwFrameUpdateObjects on a frame */
    va_queue_root(x, frame, 3);
    va_frame *f = va_f(frame);
    if (f) { f->tag[3] |= 12u; va_mark(x, frame + 3, 1); }
}
/* the world matrix a frame's parent gives it, without syncing a dirty tree */
static void va_parent_matrix(va_cx *x, va_m *out, uint32_t frame) {
    va_frame *f = va_f(frame);
    uint32_t p = f ? f->parent : 0;
    va_frame *pf = va_f(p);
    if (!pf) { va_ident(out, 0x20003u); return; }
    va_frame *pr = va_f(pf->root);
    if (!pr || !(pr->tag[3] & 3u)) { va_m *w = va_world(x, p); if (w) *out = *w; else va_ident(out, 0x20003u); return; }
    *out = pf->local;
    for (p = pf->parent; p; ) {
        va_frame *q = va_f(p);
        if (!q) break;
        va_mul(out, out, &q->local);
        p = q->parent;
    }
}

/* ------------------------------------------------------------------ skeletons */
/* RpHAnimHierarchy: +0 flags, +4 count, +8 matrices, +10 nodes, +14 frame,
 * +18 parent hierarchy, +1c parent index, +20 interpolator.
 * Node: id, index, flags (2 push, 1 pop), frame. */
typedef struct {
    uint32_t h, nodes, count;
    uint32_t *copy;      /* the imported node block */
    uint64_t gen;        /* its write generation when last found equal */
    unsigned last_use;
    int16_t *parent;     /* -1: the base matrix */
    uint32_t *frame;
} va_skel;
#define VA_SKELS 128
static va_skel va_skels[VA_SKELS];

static va_skel *va_skel_get(uint32_t h, uint32_t nodes, uint32_t count) {
    const uint32_t *nd = va_map(nodes, count * 16u);
    if (!nd) return 0;
    const unsigned hh = va_hash(h, 7);
    va_skel *victim = 0;
    for (unsigned p = 0; p < 8; p++) {
        va_skel *s = &va_skels[(hh + p) & (VA_SKELS - 1)];
        if (s->h == h) {
            if (s->nodes == nodes && s->count == count) {
#if SHO_FIX_ANIM_A2_SKELGEN
                const uint64_t g = va_gen(nodes, count * 16u);
                if (g <= s->gen) { va_a2[A2_SKEL_GEN]++; s->last_use = va_tick; return s; }
                va_a2[A2_SKEL_CMP]++;
                if (!memcmp(s->copy, nd, count * 16u)) { s->gen = g; s->last_use = va_tick; return s; }
#else
                if (!memcmp(s->copy, nd, count * 16u)) { s->last_use = va_tick; return s; }
#endif
            }
            victim = s; break;
        }
        if (!victim || !s->h || (victim->h && s->last_use < victim->last_use)) victim = s;
    }
    int16_t *parent = malloc(count * sizeof *parent);
    uint32_t *frame = malloc(count * sizeof *frame);
    int16_t stack[256]; unsigned depth = 0; int current = -1, ok = parent && frame;
    for (uint32_t i = 0; ok && i < count; i++) {
        parent[i] = (int16_t)current;
        frame[i] = nd[i * 4 + 3];
        const unsigned op = nd[i * 4 + 2] & 3u;
        if (op == 2u) { if (depth >= 256) { ok = 0; break; } stack[depth++] = (int16_t)current; }
        if (op == 0u || op == 2u) current = (int)i;
        else if (op == 1u) { if (depth) current = stack[--depth]; else if (i + 1 < count) ok = 0; }
    }
    uint32_t *copy = ok ? malloc(count * 16u) : 0;
    if (!copy) { free(parent); free(frame); return 0; }
    memcpy(copy, nd, count * 16u);
    free(victim->parent); free(victim->frame); free(victim->copy);
    victim->h = h; victim->nodes = nodes; victim->count = count; victim->copy = copy;
    victim->parent = parent; victim->frame = frame; victim->last_use = va_tick;
    victim->gen = SHO_FIX_ANIM_A2_SKELGEN ? va_gen(nodes, count * 16u) : 0u;
    va_stat[S_SKEL_IMPORT]++;
    return victim;
}

/* RpHAnimHierarchyUpdateMatrices (0894A5E4, and 08949D10 when the hierarchy
 * keeps no matrix array). */
/* defer_root: the bone frames under this root get no world matrix here
 * (the caller's sync recomputes them: see va_effect_clip); trusted: no game
 * code ran since this subsystem's own advance of the interpolator. */
static va_skel *va_job_skel(const va_fx_job *j, uint32_t ha, uint32_t nodes, uint32_t count) {
    va_skel *sk = j->skel;
    return sk && sk->h == ha && sk->nodes == nodes && sk->count == count && sk->frame == j->skel_frame ? sk : 0;
}
static int va_pose_k(va_cx *x, uint32_t ha, int no_matrices, uint32_t defer_root, int trusted) {
    va_fx_job *const job = x->job;
    if (!job) va_tick++;
    const uint32_t *h = va_map(ha, 0x24);
    if (!h) goto fallback;
    const uint32_t flags = h[0], matrices = h[2], nodes = h[4], hframe = h[5], ipa = h[8];
    const int32_t count = (int32_t)h[1];
    if (count <= 0 || count > 256) goto fallback;
    const uint8_t *ip = va_map(ipa, 0x4c);
    if (!ip) goto fallback;
    const uint32_t apply = va_rw(ip, 0x3c), rs = va_rw(ip, 0x24);
    int rich;
    if (apply == VA_STD_APPLY && rs == 0x24u) rich = 0;
    else if (apply == VA_RICH_APPLY && rs == 0x30u) rich = 1;
    else goto fallback;
    if ((int32_t)va_rw(ip, 0x2c) < count) goto fallback;
    va_skel *sk = job ? va_job_skel(job, ha, nodes, (uint32_t)count) : va_skel_get(ha, nodes, (uint32_t)count);
    if (!sk) goto fallback;
    va_m *out = 0;
    if (!no_matrices) { out = va_map(matrices, (uint32_t)count * 64u); if (!out || (matrices & 15u)) goto fallback; }

    /* Bone values: the host samples when nothing has written the
     * interpolator since this subsystem did, else its records. A job reads no write
     * generation: untrusted, it takes the records (the same values when unchanged). */
    const float *samples = 0;
    va_player *pl = job ? va_job_player(job, ipa) : va_player_find(ipa);
    if (pl && pl->fresh && pl->rich == rich && pl->nodes >= (unsigned)count && pl->anim == va_rw(ip, 0) &&
        pl->time_bits == va_rw(ip, 4) &&
        ((trusted && ++x->a2[A2_TRUSTED_SAMPLES]) || (!job && va_gen(ipa + 0x4c, (uint32_t)pl->nodes * rs) == pl->rec_gen))) {
        samples = pl->sample; x->stat[S_POSE_HOST]++;
    } else {
        if (pl) pl->fresh = 0;
        x->stat[S_POSE_RECORDS]++;
    }
    const uint8_t *rec = samples ? 0 : va_map(ipa + 0x4c, (uint32_t)count * rs);
    if (!samples && !rec) goto fallback;
    x->stat[S_POSE]++;

    /* The base the root bones hang from. */
    va_m base, identity, scratch_parent;
    const va_m *root_parent = &base;
    va_ident(&base, 0x20003u); identity = base;
    if (no_matrices) va_parent_matrix(x, &base, hframe);
    else {
        uint32_t parent_frame = 0; int resolve = 0;
        if ((flags & 1u) && (int32_t)h[7] != -1) {
            const uint32_t *outer = va_map(h[6], 0x24);
            const va_m *om = outer ? va_map(outer[2] + h[7] * 64u, 64) : 0;
            if (!om) goto fallback;
            scratch_parent = *om; root_parent = &scratch_parent;
            if ((flags & 0x2000u) && (flags & 0x4000u)) { parent_frame = outer[5]; resolve = 1; }
        } else if (!(flags & 0x4000u)) { parent_frame = hframe; resolve = 1; }
        else { root_parent = &identity; if (flags & 0x2000u) { parent_frame = hframe; resolve = 1; } }
        if (resolve) va_parent_matrix(x, &base, parent_frame);
    }
    if (flags & 0x2000u) va_queue_root(x, hframe, 2);
    /* a bone on the root itself would clear the root's flag 4: then the sync
     * would not recompute the others, nothing is deferred */
    for (int32_t i = 0; defer_root && i < count; i++) if (sk->frame[i] == defer_root) defer_root = 0;

    static va_m local_buf[256];   /* products of a no-matrix hierarchy (no guest call runs in here; a job has its own) */
    va_m *prod = out ? out : job ? (va_m *)x->buf : local_buf;
    if (!prod) goto fallback;
    for (int32_t i = 0; i < count; i++) {
        float v[VA_VALS];
        if (samples) memcpy(v, samples + (size_t)i * VA_VALS, sizeof v);
        else {
            const uint8_t *r = rec + (uint32_t)i * rs;
            memcpy(v, r + 8, 28);
            if (rich) memcpy(v + 7, r + 36, 12); else v[7] = v[8] = v[9] = 1.0f;
        }
        va_m local;
        if (rich) va_scaled_key_matrix(&local, v, v + 4, v + 7); else va_key_matrix(&local, v, v + 4);
        const int p = sk->parent[i];
        const va_m *parent = p < 0 ? root_parent : &prod[p];
        va_m product;
        va_mul(&product, &local, parent);
        prod[i] = product;
        const uint32_t fa = sk->frame[i];
        if (fa) {
            va_frame *f = va_f(fa);
            if (!f) continue;
            if (flags & 0x1000u) {
                f->local = local; va_mark(x, fa + 0x10, 64);
                if (!(flags & 0x2000u)) va_mark_frame_dirty(x, fa);
            }
            if (flags & 0x2000u) {
                if (defer_root && f->root == defer_root) x->a2[A2_DEFERRED_WORLDS]++;
                else if (!no_matrices && (flags & 0x4000u)) va_mul(&f->world, &product, &base); else f->world = product;
                f->tag[3] = (uint8_t)((f->tag[3] & ~4u) | 8u);
                va_mark(x, fa, 0x90);
            }
        }
    }
    if (out) va_mark(x, matrices, (uint32_t)count * 64u);
    x->stat[S_BONES] += (uint32_t)count;
    return 1;
fallback:
    x->stat[S_POSE_FALLBACK]++;
    return 0;
}
int va_pose(uint32_t ha, int no_matrices) {
    va_enter(no_matrices ? VA_PC_POSE_NM : VA_PC_POSE);
    const uint64_t t0 = va_clock();
    const int was = va_batch_begin(&va_cx0);
    const int r = va_pose_k(&va_cx0, ha, no_matrices, 0u, 0);
    va_batch_end(&va_cx0, was);
    if (r) va_spent_k(t0, K_POSE);
    va_report(t0);
    return r;
}

/* ------------------------------------------------------------------ billboards */
/* Billboard plugin data in every RwFrame at the plugin offset: +0 kind
 * (0 follow the parent, 1 face the camera, 2 face it about the vertical,
 * 3 take the camera's orientation), +4 position in the parent's space,
 * +10 scale. */
typedef struct {
    va_m view;          /* the camera's axes mirrored in x and z, scaled; pos row = last billboard position */
    float campos[3];
    float tol[3];       /* RwMatrix tolerances: normal, orthogonal, identity */
    uint32_t plugin;
    unsigned frames;
} va_bb;

/* RwMatrixUpdate's classification of a written matrix (08991BDC) */
static void va_classify(va_m *m, const float tol[3]) {
    const float *f = m->f;
    const float n0 = (f[0] * f[0] + f[1] * f[1] + f[2] * f[2]) - 1.0f, n1 = (f[4] * f[4] + f[5] * f[5] + f[6] * f[6]) - 1.0f,
                n2 = (f[8] * f[8] + f[9] * f[9] + f[10] * f[10]) - 1.0f;
    const float normal = n0 * n0 + n1 * n1 + n2 * n2;
    const float o0 = f[4] * f[8] + f[5] * f[9] + f[6] * f[10], o1 = f[8] * f[0] + f[9] * f[1] + f[10] * f[2], o2 = f[0] * f[4] + f[1] * f[5] + f[2] * f[6];
    const float ortho = o0 * o0 + o1 * o1 + o2 * o2;
    int identity = 0;
    if (normal <= tol[0] && ortho <= tol[1]) {
        const float id = (f[0] - 1.0f) * (f[0] - 1.0f) + f[1] * f[1] + f[2] * f[2] + f[4] * f[4] + (f[5] - 1.0f) * (f[5] - 1.0f) + f[6] * f[6]
                       + f[8] * f[8] + f[9] * f[9] + (f[10] - 1.0f) * (f[10] - 1.0f) + f[12] * f[12] + f[13] * f[13] + f[14] * f[14];
        identity = id <= tol[2];
    }
    uint32_t w = va_flags(m);
    w = normal <= tol[0] ? w | 1u : w & ~1u;
    w = ortho <= tol[1] ? w | 2u : w & ~2u;
    w = identity ? w | 0x20000u : w & ~0x20000u;
    va_set_flags(m, w);
}
/* rows right, up, at, pos scaled by s; written as the frame's local and world */
static void va_bb_write(va_cx *x, va_frame *f, uint32_t fa, const float r[3], const float u[3], const float a[3], const float pos[3], float s, const va_bb *bb) {
    va_m m;
    for (unsigned k = 0; k < 3; k++) { m.f[k] = r[k] * s; m.f[4 + k] = u[k] * s; m.f[8 + k] = a[k] * s; m.f[12 + k] = pos[k]; }
    m.f[7] = m.f[11] = 0.0f; m.f[15] = 1.0f; va_set_flags(&m, 0u);
    va_classify(&m, bb->tol);
    f->local = m; f->world = m;
    va_mark(x, fa + 0x10, 0x80);
}
/* the oriented matrix of a billboard of kind 1 (full) or 2 (vertical axis) at pos */
static void va_bb_face(va_cx *x, va_frame *f, uint32_t fa, int kind, const float pos[3], float s, va_bb *bb) {
    float r[3], u[3], a[3];
    a[0] = bb->campos[0] - pos[0]; a[2] = bb->campos[2] - pos[2];
    if (kind == 1) {
        a[1] = bb->campos[1] - pos[1];
        va_v3_norm(a);
        memcpy(u, bb->view.f + 4, 12);
        va_cross(r, u, a); va_cross(u, a, r);
        va_v3_norm(r); va_v3_norm(u);
    } else {
        a[1] = 0.0f;
        va_v3_norm(a);
        u[0] = 0.0f; u[1] = 1.0f; u[2] = 0.0f;
        va_cross(r, u, a);
    }
    va_bb_write(x, f, fa, r, u, a, pos, s, bb);
}
static inline void va_point(float out[3], const float in[3], const va_m *m) {
    const float *f = m->f;
    const float x = ((in[0] * f[0] + in[1] * f[4]) + in[2] * f[8]) + f[12];
    const float y = ((in[0] * f[1] + in[1] * f[5]) + in[2] * f[9]) + f[13];
    const float z = ((in[0] * f[2] + in[1] * f[6]) + in[2] * f[10]) + f[14];
    out[0] = x; out[1] = y; out[2] = z;
}
/* 088E2AB0 for one frame and its subtree */
static void va_bb_frame(va_cx *x, uint32_t fa, va_bb *bb, unsigned depth) {
    va_frame *f = va_f(fa);
    if (!f || !f->parent || depth > 64) return;
    bb->frames++;
    const uint8_t *pd = va_map(fa + bb->plugin, 0x14);
    va_frame *pf = va_f(f->parent);
    if (pd && pf) {
        const int32_t kind = (int32_t)va_rw(pd, 0);
        const va_m *pw = &pf->world;
        if (kind == 0) { va_mul(&f->world, &f->local, pw); va_mark(x, fa + 0x50, 64); }
        else if (kind >= 1 && kind <= 3) {
            float pos[3]; memcpy(pos, pd + 4, 12);
            va_point(bb->view.f + 12, pos, pw);
            if (kind == 3) { f->local = bb->view; va_classify(&f->local, bb->tol); f->world = f->local; va_mark(x, fa + 0x10, 0x80); }
            else va_bb_face(x, f, fa, kind, bb->view.f + 12, va_rf(pd, 0x10), bb);
        }
    }
    for (uint32_t c = f->child; c; ) {
        va_frame *cf = va_f(c);
        if (!cf) break;
        const uint32_t next = cf->sibling;
        va_bb_frame(x, c, bb, depth + 1);
        c = next;
    }
}

/* BBFUSE: a dirty tree synced (08979E28: world = local * parent world where
 * the inherited flags have 4, flag 4 cleared) and walked (088E2AB0) in one
 * visit. The walk follows the sync in the original, so per frame:
 *   S (after the sync)  = local * parent's S when dirty, else the old world;
 *   W (after the walk)  = kind 0: local * parent's W; kinds 1-3: the billboard
 *                         at the parent's W; otherwise (or where the walk does
 *                         not go: no parent, deeper than 64) S.
 * ps is the parent's S; it is the parent's own world matrix whenever S == W
 * there, and then kind 0 needs one product, not two. Children of a frame whose
 * S and W differ get S from a copy. Marks: the sync's [frame, +0x90) covers
 * the walk's writes. A frame whose parent field is not the frame it hangs
 * from (not a RenderWare tree) is read through its parent field. */
static void va_fused_children(va_cx *x, uint32_t pa, va_frame *pf, uint32_t inh, const va_m *ps, unsigned sdepth, int walk, va_bb *bb);
static void va_fused_frame(va_cx *x, uint32_t fa, va_frame *f, uint32_t pa, va_frame *pf, uint32_t inh, const va_m *ps, unsigned sdepth, int walk, va_bb *bb) {
    const uint32_t flags = inh | f->tag[3];
    const int dirty = (flags & 4u) != 0u, linked = f->parent == pa;
    const va_m *sp = 0;   /* the parent's S, for a dirty frame */
    if (dirty) { if (linked) sp = ps; else { va_frame *q = va_f(f->parent); sp = q ? &q->world : 0; } }
    const int w = walk && f->parent && sdepth + 1u <= 64u;   /* the walk's depth is the sync's + 1 */
    const uint8_t *pd = 0; va_frame *wp = 0; int32_t kind = -1;
    if (w) {
        bb->frames++;
        pd = va_map(fa + bb->plugin, 0x14);
        wp = linked ? pf : va_f(f->parent);
        if (pd && wp) kind = (int32_t)va_rw(pd, 0);
    }
    va_m S; const va_m *cs = &f->world;   /* the children's ps */
    if (kind == 0) {
        if (dirty && linked && ps == &pf->world) va_mul(&f->world, &f->local, &pf->world);   /* S == W */
        else {
            if (f->child) { if (dirty && sp) va_mul(&S, &f->local, sp); else S = f->world; cs = &S; }
            va_mul(&f->world, &f->local, &wp->world);
        }
        if (!dirty) va_mark(x, fa + 0x50, 64);
    } else if (kind >= 1 && kind <= 3) {
        if (f->child) { if (dirty && sp) va_mul(&S, &f->local, sp); else S = f->world; cs = &S; }   /* from the local before the walk */
        float pos[3]; memcpy(pos, pd + 4, 12);
        va_point(bb->view.f + 12, pos, &wp->world);
        if (kind == 3) { f->local = bb->view; va_classify(&f->local, bb->tol); f->world = f->local; if (!dirty) va_mark(x, fa + 0x10, 0x80); }
        else { va_bb_face(x, f, fa, kind, bb->view.f + 12, va_rf(pd, 0x10), bb); }
    } else if (dirty && sp) va_mul(&f->world, &f->local, sp);
    if (dirty) { f->tag[3] &= (uint8_t)~4u; va_mark(x, fa, 0x90); }
    va_fused_children(x, fa, f, flags, cs, sdepth + 1u, w, bb);
}
static void va_fused_children(va_cx *x, uint32_t pa, va_frame *pf, uint32_t inh, const va_m *ps, unsigned sdepth, int walk, va_bb *bb) {
    for (uint32_t c = pf->child; c && sdepth < 256u; ) {
        va_frame *f = va_f(c);
        if (!f) break;
        const uint32_t next = f->sibling;
        va_fused_frame(x, c, f, pa, pf, inh, ps, sdepth, walk, bb);
        c = next;
    }
}

/* 088E31AC in two parts. Begin: the mirror-matrix init and the inputs;
 * 2 nothing to do, 1 ready, 0 not this subsystem's (the caller runs the game's). */
static int va_bb_begin(va_cx *x, va_bb *bb, uint32_t roota, uint32_t cama, va_frame **root_out, const uint8_t **pd_out) {
    uint32_t *pending = va_map(VA_FLIP_PENDING, 4);
    if (pending && *pending && x->job) return 0;   /* not a job's write (va_fx_prepare declines it) */
    if (pending && *pending) {   /* the game's one-time init of its mirror matrix, kept for other readers */
        uint32_t *m = va_map(VA_FLIP_MATRIX, 0x3c);
        if (m) {
            static const uint32_t w[] = { 0xbf800000u, 0, 0, 0, 0, 0x3f800000u, 0, 0, 0, 0, 0xbf800000u, 0, 0, 0, 0 };
            for (unsigned k = 0; k < 15; k++) if (k != 3 && k != 7 && k != 11) m[k] = w[k];
            va_mark(x, VA_FLIP_MATRIX, 0x3c);
        }
        *pending = 0; va_mark(x, VA_FLIP_PENDING, 4);
    }
    if (!roota || !cama) return 2;
    const uint32_t *po = va_map(VA_PLUGIN_OFFSET, 4), *g = va_map(VA_RW_GLOBALS, 4), *mm = va_map(VA_MATRIX_MODULE, 4), *vm = va_map(VA_VECTOR_MODULE, 4);
    if (!po || !g || !mm || !vm) return 0;
    const uint32_t *pt = va_map(*g + *vm + 8, 4);
    const float *tol = va_map(*g + *mm + 0xc, 12);
    if (!pt || *pt != VA_POINT_DEFAULT || !tol) return 0;
    memcpy(bb->tol, tol, 12);
    bb->plugin = *po; bb->frames = 0;
    *root_out = va_f(roota);
    *pd_out = va_map(roota + bb->plugin, 0x14);
    if (!*root_out || !*pd_out || !va_f(cama)) return 0;
    return 1;
}
/* the effect tree is the root's own and dirty, the camera is in another tree */
static int va_bb_fusable(uint32_t roota, const va_frame *root, uint32_t cama) {
    if (!SHO_FIX_ANIM_A2_BBFUSE || root->root != roota || !(root->tag[3] & 1u)) return 0;
    const va_frame *cf = va_f(cama);
    return cf && cf->root != roota;
}
/* Run: cannot decline after a begin that returned 1. */
static void va_bb_run(va_cx *x, va_bb *bb, uint32_t roota, uint32_t cama, va_frame *root, const uint8_t *pd) {
    x->stat[S_BB]++;
    const int fused = va_bb_fusable(roota, root, cama);
    va_m *rw = fused ? &root->world : va_world(x, roota);
    const va_m *cw = va_world(x, cama);
    /* view: camera rotation mirrored by diag(-1, 1, -1), position 0 */
    for (unsigned row = 0; row < 3; row++) {
        bb->view.f[row * 4 + 0] = -cw->f[row * 4 + 0]; bb->view.f[row * 4 + 1] = cw->f[row * 4 + 1]; bb->view.f[row * 4 + 2] = -cw->f[row * 4 + 2];
    }
    bb->view.f[12] = bb->view.f[13] = bb->view.f[14] = 0.0f;
    bb->view.f[7] = bb->view.f[11] = 0.0f; bb->view.f[15] = 1.0f; va_set_flags(&bb->view, 0u);
    memcpy(bb->campos, cw->f + 12, 12);
    const float rs = va_rf(pd, 0x10);
    for (unsigned row = 0; row < 3; row++) for (unsigned c = 0; c < 3; c++) bb->view.f[row * 4 + c] *= rs;
    const int32_t kind = (int32_t)va_rw(pd, 0);
    if (fused) {
        x->a2[A2_BB_FUSED]++;
        const uint8_t flags = root->tag[3];
        if (flags & 4u) root->world = root->local;   /* the sync's root */
        va_m S; const va_m *cs = &root->world;
        if (kind == 0) {
            if (!(flags & 4u)) { if (root->child) { S = root->world; cs = &S; } root->world = root->local; }
        } else if (kind >= 1 && kind <= 3) {
            if (root->child) { S = root->world; cs = &S; }
            memcpy(bb->view.f + 12, pd + 4, 12);   /* the root's position is taken as is */
            if (kind == 3) { root->local = bb->view; va_classify(&root->local, bb->tol); root->world = root->local; }
            else va_bb_face(x, root, roota, kind, bb->view.f + 12, rs, bb);
        }
        root->tag[3] = flags & 0xfau; va_mark(x, roota, 0x90);
        va_fused_children(x, roota, root, flags, cs, 0u, 1, bb);
    } else {
        if (kind == 0) { *rw = root->local; va_mark(x, roota + 0x50, 64); }
        else if (kind >= 1 && kind <= 3) {
            memcpy(bb->view.f + 12, pd + 4, 12);   /* the root's position is taken as is */
            if (kind == 3) { root->local = bb->view; va_classify(&root->local, bb->tol); root->world = root->local; va_mark(x, roota + 0x10, 0x80); }
            else va_bb_face(x, root, roota, kind, bb->view.f + 12, rs, bb);
        }
        for (uint32_t c = root->child; c; ) {
            va_frame *cf = va_f(c);
            if (!cf) break;
            const uint32_t next = cf->sibling;
            va_bb_frame(x, c, bb, 1);
            c = next;
        }
    }
    x->stat[S_BB_FRAMES] += bb->frames + 1;
}
int va_billboards(uint32_t roota, uint32_t cama) {
    va_cx *const x = &va_cx0;
    va_enter(VA_PC_BB);
    const uint64_t t0 = va_clock();
    va_tick++;
    const int was = va_batch_begin(x);
    va_bb bb; va_frame *root = 0; const uint8_t *pd = 0;
    const int b = va_bb_begin(x, &bb, roota, cama, &root, &pd);
    if (b == 1) va_bb_run(x, &bb, roota, cama, root, pd);
    else if (b == 2) x->stat[S_BB]++;
    else x->stat[S_BB_FALLBACK]++;
    va_batch_end(x, was);
    if (b == 1) va_spent_k(t0, K_BB);
    va_report(t0);
    return b != 0;
}

/* SHO_FIX_ANIM_A2_FXCLIP: an effect slot's clip (fx_native.c), the three calls
 * above in their order. Returns how many of them were done: 0 the advance
 * declined (nothing changed: the caller runs the game's three), 1 advanced
 * (pose and billboards are the caller's), 2 posed too, 3 all. cama 0: no
 * billboards (the caller does not call 088E31AC then). The billboards' root is
 * the clump's frame (+4), read after the advance as the caller did after the
 * pose (no game code runs in the pose). When the tree under it is dirty (root flags 1 and 4) and the billboards will sync it, the
 * pose leaves the bone frames' world matrices to that sync (flag 0x2000: the
 * sync recomputes every frame of a tree whose root has flag 4, from the locals
 * and its own parent results, and the pose reads none of them). */
#if SHO_FIX_ANIM_A2_FXCLIP
/* the body, on the game thread (va_cx0) or as a job (FXCLIPX: x->job; no sampler tags,
 * no clock; trusted = advanced, since a job's advance runs no game code) */
static int va_effect_clip_k(va_cx *x, uint32_t ipa, uint32_t ha, uint32_t clump, uint32_t cama, float dt) {
    va_fx_job *const job = x->job;
    x->a2[A2_FX]++;
    int done = 0;
    const unsigned calls = va_guest_calls;
    const int advanced = dt > 0.0f;
    if (advanced) { if (!job) va_enter(VA_PC_ADVANCE); if (!va_advance_k(x, ipa, dt, 0u)) goto out; }
    done = 1;
    const int trusted = advanced && (job || va_guest_calls == calls);
    const uint32_t *h = va_map(ha, 4);
    if (!h) goto out;
    const int no_matrices = (h[0] & 2u) != 0u;
    const uint32_t *cl = va_map(clump + 4u, 4);   /* the clump's frame: the billboards' root */
    const uint32_t roota = cl ? *cl : 0u;
    /* the billboards' inputs before the pose: only when the camera's tree is
     * another one (its sync, done here, cannot see the pose's writes) */
    va_bb bb; va_frame *root = 0; const uint8_t *pd = 0;
    const va_frame *rf = cama && roota ? va_f(roota) : 0, *cf = rf ? va_f(cama) : 0;
    const int early = rf && cf && rf->root == roota && cf->root != roota;
    int b = -1;
    if (early) b = va_bb_begin(x, &bb, roota, cama, &root, &pd);
    const uint32_t defer = b == 1 && (h[0] & 0x2000u) && (root->tag[3] & 5u) == 5u && va_bb_fusable(roota, root, cama) ? roota : 0u;
    if (defer) x->a2[A2_FX_DEFER_POSE]++;
    if (!job) va_enter(no_matrices ? VA_PC_POSE_NM : VA_PC_POSE);
    if (!va_pose_k(x, ha, no_matrices, defer, trusted)) goto out;
    done = 2;
    if (!cama) { done = 3; goto out; }
    if (!job) { va_enter(VA_PC_BB); va_tick++; }
    if (b < 0) b = va_bb_begin(x, &bb, roota, cama, &root, &pd);
    if (b == 1) va_bb_run(x, &bb, roota, cama, root, pd);
    else if (b == 2) x->stat[S_BB]++;
    else { x->stat[S_BB_FALLBACK]++; goto out; }
    done = 3;
out:
    if (done == 3) x->a2[A2_FX_DONE]++;
    return done;
}
#endif
int va_effect_clip(uint32_t ipa, uint32_t ha, uint32_t clump, uint32_t cama, float dt) {
#if !SHO_FIX_ANIM_A2_FXCLIP
    if (!va_advance(ipa, dt)) return 0;
    const uint32_t *h0 = va_map(ha, 4);
    if (!h0 || !va_pose(ha, (h0[0] & 2u) != 0u)) return 1;
    const uint32_t *cl0 = va_map(clump + 4u, 4);
    return !cama || va_billboards(cl0 ? *cl0 : 0u, cama) ? 3 : 2;
#else
    va_cx *const x = &va_cx0;
    const uint64_t t0 = va_clock();
    const int was = va_batch_begin(x);
    const int done = va_effect_clip_k(x, ipa, ha, clump, cama, dt);
    va_batch_end(x, was);
    if (done == 3) va_spent_k(t0, K_FX);
    va_report(t0);
    return done;
#endif
}

/* ------------------------------------------------------------------ FXGPU */
/* fx_mc/fx_gpu.c packs the host clip of an effect for the GPU (anim_vita.h). Read only: the
 * player by interpolator, the clip in its hash run by the player's serial. */
_Static_assert(VA_VALS == VA_VIEW_VALS, "va_clip_view values");
int va_fxgpu_clip_view(uint32_t ipa, va_clip_view *v) {
    memset(v, 0, sizeof *v);
    const va_player *pl = va_player_find(ipa);
    if (!pl || !pl->fresh || !pl->anim) return 0;
    const unsigned h = va_hash(pl->anim ^ pl->nodes, 7);
    for (unsigned p = 0; p < 8; p++) {
        const va_clip *c = &va_clips[(h + p) & (VA_CLIPS - 1)];
        if (c->anim != pl->anim || c->nodes != pl->nodes || c->rich != pl->rich) continue;
        if (c->bad || c->serial != pl->clip_serial || !c->first) return 0;
        v->first = c->first; v->time = c->time; v->val = c->val;
        v->anim = c->anim; v->nodes = c->nodes; v->frames = c->frames; v->rich = c->rich; v->serial = c->serial;
        return 1;
    }
    return 0;
}


/* ------------------------------------------------------------------ FXCLIPX */
/* fx_mc.c's phase X runs an effect slot's va_effect_clip on CPU0..CPU2 (anim_vita.h has
 * the calling contract). What the body above touches, and how a job keeps to its own:
 *   writes   the interpolator and its records, the hierarchy's matrix array, frames of
 *            the slot's clone tree (bones, the hierarchy's frame and its parents, the
 *            billboard walk: va_fx_scan checks that every one has the clump's frame as
 *            root and that the walks stay inside that tree), that root's flags; the host
 *            player of this interpolator (one per interpolator; fx_mc lists the
 *            interpolator among the slot's written objects, so no two PAR slots share
 *            one). Not a job's: the dirty-frame list (noted, linked by va_fx_finish in
 *            slot order on the game thread), the mirror matrix init (prepare declines
 *            while it is pending), the camera tree's sync (va_fx_camera before X; prepare
 *            declines a dirty camera root), game calls (prepare and the job's advance
 *            decline a tick that would make one), write-generation reads and host cache
 *            lookups (prepare, game thread), the global counters (the job's own, added
 *            by the finish).
 *   reads    the clip's key block (slots may share it: read only, and only game code,
 *            an acquire/release, writes it, never during X), the host clip and skeleton
 *            (read only in X; confirm makes sure no later lookup moved them), the camera
 *            frame's world matrix (clean, no one writes it in X), the RenderWare globals
 *            (tolerances, plugin offset, point function). */
#if SHO_FIX_ANIM_A2_FXCLIP
static unsigned long long va_x_count[VA_FX_COUNTERS];
/* frames of the tree under roota: every one has roota as root and a parent in it;
 * bounded (the walks recurse: a job runs on a 32 KB worker stack) */
static int va_x_tree(uint32_t fa, uint32_t roota, uint32_t plugin, unsigned depth, unsigned *count) {
    for (; fa; ) {
        if (depth > 24u || ++*count > 1024u) return 0;
        const va_frame *f = va_f(fa);
        if (!f || f->root != roota) return 0;
        const va_frame *p = va_f(f->parent);
        if (!p || p->root != roota) return 0;
        if (!va_map(fa + plugin, 0x14)) return 0;
        if (!va_x_tree(f->child, roota, plugin, depth + 1u, count)) return 0;
        fa = f->sibling;
    }
    return 1;
}
/* a frame and its parents up to the root: all in the tree */
static int va_x_chain(uint32_t fa, uint32_t roota) {
    for (unsigned k = 0; fa; k++) {
        const va_frame *f = va_f(fa);
        if (!f || f->root != roota || k > 64u) return 0;
        fa = f->parent;
    }
    return 1;
}
int va_fx_scan(va_fx_job *j, uint32_t ipa, uint32_t ha, uint32_t clump, uint32_t cama) {
    memset(j, 0, sizeof *j);
    j->ipa = ipa; j->ha = ha; j->clump = clump; j->cama = cama;
    const uint32_t *po = va_map(VA_PLUGIN_OFFSET, 4);
    if (!po) return 0;
    const uint8_t *ip = va_map(ipa, 0x4c);
    if (!ip) return 0;
    const uint32_t interp = va_rw(ip, 0x44), rs = va_rw(ip, 0x24), ks = va_rw(ip, 0x28), apply = va_rw(ip, 0x3c);
    const int32_t nodes = (int32_t)va_rw(ip, 0x2c);
    if (!((interp == VA_STD_INTERP && rs == 0x24u && ks == 0x24u && apply == VA_STD_APPLY) ||
          (interp == VA_RICH_INTERP && rs == 0x30u && ks == 0x30u && apply == VA_RICH_APPLY))) return 0;
    if (nodes <= 0 || nodes > 512 || !va_map(ipa + 0x4c, (uint32_t)nodes * rs)) return 0;
    const uint32_t *h = va_map(ha, 0x24);
    if (!h || h[8] != ipa) return 0;
    const int32_t count = (int32_t)h[1];
    if (count <= 0 || count > 256 || nodes < count) return 0;
    if ((h[0] & 1u) && (int32_t)h[7] != -1) return 0;   /* hangs from another hierarchy's matrices */
    if (!(h[0] & 2u) && (!va_map(h[2], (uint32_t)count * 64u) || (h[2] & 15u))) return 0;
    const uint32_t *cl = va_map(clump + 4u, 4);
    const uint32_t roota = cl ? *cl : 0u;
    const va_frame *rf = va_f(roota);
    if (!rf || rf->root != roota) return 0;   /* the clump's frame is a root (va_effect_clip's early billboards) */
    if (cama) { const va_frame *cf = va_f(cama); if (!cf || cf->root == roota) return 0; }
    unsigned frames = 0;
    if (!va_map(roota + *po, 0x14) || !va_x_tree(rf->child, roota, *po, 0u, &frames)) return 0;
    if (h[5] && !va_x_chain(h[5], roota)) return 0;
    const uint32_t *nd = va_map(h[4], (uint32_t)count * 16u);
    if (!nd) return 0;
    for (int32_t i = 0; i < count; i++) if (nd[i * 4 + 3] && !va_x_chain(nd[i * 4 + 3], roota)) return 0;
    j->root = roota;
    j->scan = 1;
    return 1;
}
void va_fx_camera(uint32_t cama) {
    va_cx *const x = &va_cx0;
    const int was = va_batch_begin(x);
    if (cama) va_world(x, cama);
    va_batch_end(x, was);
}
int va_fx_prepare(va_fx_job *j, float dt) {
    j->ready = j->ran = 0; j->done = 0; j->dt = dt;
    j->clip = j->player = j->skel = 0; j->cursor = j->skel_frame = 0;
    if (!j->scan) return 0;
    va_x_count[VA_FXC_PREP]++;
    const uint8_t *ip = va_map(j->ipa, 0x4c);
    const uint32_t *h = va_map(j->ha, 0x24);
    if (!ip || !h) goto no;
    const uint32_t interp = va_rw(ip, 0x44);
    const int rich = interp == VA_RICH_INTERP;
    const uint32_t nodes = va_rw(ip, 0x2c), anim = va_rw(ip, 0);
    if (dt > 0.0f) {   /* the advance: game code ahead declines, else the lookups it would make */
        const uint8_t *ah = va_map(anim, 24);
        if (!ah) goto no;
        const float duration = va_rf(ah, 12);
        if (!(duration > 0.0f)) goto no;
        const float when = va_rf(ip, 0x14), before = va_rf(ip, 4);
        float time = before + dt;
        int hit = before < when && when <= time, looped = 0;
        if (duration < time) { do { time -= duration; hit |= when <= time; looped = 1; } while (duration < time); }
        if (((looped || va_rw(ip, 8) == 0u) && va_notify_fn(anim)) || (hit && va_rw(ip, 0x0c)) || (looped && va_rw(ip, 0x18))) {
            va_x_count[VA_FXC_GAME]++; goto no;
        }
        va_tick++;
        va_clip *c = va_clip_get(anim, nodes, rich, interp);
        if (!c) goto no;
        va_player *pl = va_player_get(j->ipa, nodes);
        if (!pl) goto no;
        j->clip = c; j->clip_serial = c->serial; j->player = pl; j->cursor = pl->cursor;
        j->anim = anim; j->nodes = nodes; j->rich = rich; j->interp = interp;
    } else {
        va_player *pl = va_player_find(j->ipa);
        j->player = pl; j->cursor = pl ? pl->cursor : 0;
    }
    va_tick++;
    const uint32_t count = h[1];
    if (count < 1u || count > 256u || h[8] != j->ipa) goto no;
    va_skel *sk = va_skel_get(j->ha, h[4], count);
    if (!sk) goto no;
    j->skel = sk; j->skel_frame = sk->frame; j->skel_nodes = h[4]; j->skel_count = count;
    if (j->cama) {   /* the billboards: inputs readable, the camera's tree clean, no mirror init due */
        va_tick++;
        const uint32_t *pending = va_map(VA_FLIP_PENDING, 4);
        if (pending && *pending) goto no;
        const va_frame *cf = va_f(j->cama), *cr = cf ? va_f(cf->root) : 0;
        if (!cf || (cr && (cr->tag[3] & 1u))) goto no;
        const uint32_t *po = va_map(VA_PLUGIN_OFFSET, 4), *g = va_map(VA_RW_GLOBALS, 4), *mm = va_map(VA_MATRIX_MODULE, 4), *vm = va_map(VA_VECTOR_MODULE, 4);
        if (!po || !g || !mm || !vm) goto no;
        const uint32_t *pt = va_map(*g + *vm + 8, 4);
        if (!pt || *pt != VA_POINT_DEFAULT || !va_map(*g + *mm + 0xc, 12)) goto no;
    }
    if (!va_list_ok()) goto no;
    va_x_count[VA_FXC_READY]++;
    j->ready = 1;
    return 1;
no:
    va_x_count[VA_FXC_PREP_NO]++;
    return 0;
}
int va_fx_confirm(va_fx_job *j) {
    if (!j->ready) return 0;
    const int ok = (j->dt > 0.0f ? va_job_clip(j, j->anim, j->nodes, j->rich, j->interp) && va_job_player(j, j->ipa) : 1) &&
                   va_job_skel(j, j->ha, j->skel_nodes, j->skel_count);
    if (!ok) { va_x_count[VA_FXC_LOST]++; j->ready = 0; }
    return ok;
}
/* products of no-matrix hierarchies: one buffer per running job (at most 3 at once) */
static va_m va_x_buf[4][256];
static int va_x_buf_used[4];
void va_fx_run(va_fx_job *j) {
    j->ran = 0; j->done = 0; j->link_root = 0; j->link_extra = 0;
    if (!j->ready) return;
    memset(j->stat, 0, sizeof j->stat); memset(j->a2, 0, sizeof j->a2);
    const uint32_t *h = va_map(j->ha, 4);
    int slot = -1;
    if (h && (h[0] & 2u)) {
        for (int k = 0; k < 4 && slot < 0; k++) if (!__atomic_exchange_n(&va_x_buf_used[k], 1, __ATOMIC_ACQUIRE)) slot = k;
        if (slot < 0) return;
    }
    va_cx x = { 0u, 0u, 0, j->stat, j->a2, j, slot >= 0 ? (void *)va_x_buf[slot] : 0 };
    const int was = va_batch_begin(&x);
    j->done = va_effect_clip_k(&x, j->ipa, j->ha, j->clump, j->cama, j->dt);
    va_batch_end(&x, was);
    if (slot >= 0) __atomic_store_n(&va_x_buf_used[slot], 0, __ATOMIC_RELEASE);
    j->ran = j->done > 0;   /* 0: the advance declined before any write */
}
int va_fx_finish(va_fx_job *j) {
    const int ready = j->ready;
    j->ready = 0;
    if (!ready) return -1;
    if (!j->ran) { va_x_count[VA_FXC_DECLINED]++; return -1; }
    va_x_count[VA_FXC_RAN]++;
    if (j->done != 3 || j->link_extra) va_x_count[VA_FXC_PARTIAL]++;
    va_enter(VA_PC_BB);   /* the game thread's probe point and sampler tag of the clip */
    va_cx *const x = &va_cx0;
    const int was = va_batch_begin(x);
    if (j->link_root) { va_list_link(x, j->link_root); va_x_count[VA_FXC_LINKS]++; }
    va_batch_end(x, was);
    for (unsigned k = 0; k < 16u; k++) va_stat[k] += j->stat[k];
    for (unsigned k = 0; k < A2_COUNT; k++) va_a2[k] += j->a2[k];
    return j->done;
}
void va_fx_counters(unsigned long long out[VA_FX_COUNTERS]) { memcpy(out, va_x_count, sizeof va_x_count); }
#else
int va_fx_scan(va_fx_job *j, uint32_t ipa, uint32_t ha, uint32_t clump, uint32_t cama) { memset(j, 0, sizeof *j); (void)ipa; (void)ha; (void)clump; (void)cama; return 0; }
void va_fx_camera(uint32_t cama) { (void)cama; }
int va_fx_prepare(va_fx_job *j, float dt) { (void)dt; j->ready = 0; return 0; }
int va_fx_confirm(va_fx_job *j) { (void)j; return 0; }
void va_fx_run(va_fx_job *j) { j->ran = 0; }
int va_fx_finish(va_fx_job *j) { j->ready = 0; return -1; }
void va_fx_counters(unsigned long long out[VA_FX_COUNTERS]) { memset(out, 0, VA_FX_COUNTERS * sizeof *out); }
#endif
