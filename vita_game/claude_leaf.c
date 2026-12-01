/* Claude: native replacements for two leaf guest functions.
 *
 *   088F9454  floorf (fdlibm, by bit manipulation), 8 callers
 *   088DE630  2D value noise: bilinear lookup in a 64x64 float table at
 *             0x089F140C, coordinates wrapped & 63; calls 088F9454 twice
 *
 * Each follows the MIPS code path by path and leaves every register the
 * original leaves (temporaries included), using the same FPU helpers as the
 * generated code (sho_fadd68/sho_fsub68/sho_fmul68 from fpu_fast68.h, psp_fcmp, trap check after each
 * COP1 op) and psp_read_f32 for the table. What is not reproduced: the
 * original spills to its own stack frame below the caller's sp and reloads at
 * once; those dead bytes (and their write stamps) are not written.
 *
 * prepare_claude_leaf.py renames the generated psp_func_088F9454/088DE630 to
 * sho_leaf_ref_*; sho_leaf_on = 0 calls them instead (same-build A/B). */
#include <psprecomp/recomp_rt.h>
#include <psprecomp/mem.h>
#include <stdint.h>
#include <stdio.h>
#include "fpu_fast68.h"   /* the same COP1 helpers the lean batches use */
#ifdef SHO_PARTICLES_NATIVE_AB
#include "particles_native_control.h"
#endif
#ifdef SHO_GAME_NATIVE
#include "game_native_control.h"
#endif
#ifndef SHO_NGX_DEBUG_FAST
#define SHO_NGX_DEBUG_FAST 0
#endif
#if SHO_NGX_DEBUG_FAST
extern int sho_ngx_debug_omit_particles(void);
static uint64_t debug_particle_omitted[3];
#define DEBUG_PARTICLE_OMIT(site) do { if(sho_ngx_debug_omit_particles()){debug_particle_omitted[site]++;return;} } while(0)
#else
#define DEBUG_PARTICLE_OMIT(site) do {} while(0)
#endif

extern volatile uint32_t sho_prof_fn;
extern unsigned sho_probe_budget;
void sho_probe_slow(uint32_t pc);
/* The generated code probes the scheduler at every function entry (PSP_ENTER)
 * and loop back-edge (PSP_LOOP); the native code probes at the same points. */
#define PROBE(a) do { if (__builtin_expect(--sho_probe_budget == 0u, 0)) sho_probe_slow(a); } while (0)
void psp_unimplemented(uint32_t addr, const char *what);
void sho_leaf_ref_088F9454(void);
void sho_leaf_ref_088DE630(void);
uint32_t sho_leaf_on = 1;
uint32_t sho_leaf_calls[5];

#define R(n) psp_cpu.r[n]
#define F(n) psp_cpu.f[n]
#define TRAP(pc) do { if (psp_fpu_trap_pending()) psp_unimplemented((pc), "FPU exception"); } while (0)
enum { A0 = 4, A1 = 5, A2 = 6, A3 = 7, T0 = 8, S0 = 16, S1 = 17, S2 = 18, S3 = 19 };

static void floor_native(void) {
    const float x = F(12);
    uint32_t a2 = psp_f32_to_bits(x);
    R(A2) = a2;
    uint32_t a1 = ((uint32_t)((int32_t)a2 >> 23) & 0xFFu) - 127u;
    R(A1) = a1;
    R(A0) = (int32_t)a1 < 23;
    if (!R(A0)) {                                    /* |x| >= 2^23, inf or NaN */
        F(0) = x;                                    /* beql delay slot */
        R(A0) = 0x80u;
        if (a1 == 0x80u) { F(0) = sho_fadd68(x, x); TRAP(0x088F955Cu); }
        return;
    }
    if ((int32_t)a1 >= 0) {                          /* 088F94E4: 1 <= |x| < 2^23 */
        const uint32_t m = (uint32_t)((int32_t)0x007FFFFF >> (a1 & 31u));
        R(A0) = m;
        const uint32_t a3 = a2 & m;
        R(A3) = 0x71490000u;                         /* beq delay slot */
        if (!a3) { F(0) = x; return; }               /* integral already */
        F(13) = psp_bits_to_f32(0);
        R(A3) = 0x7149F2CAu;
        F(14) = psp_bits_to_f32(0x7149F2CAu);
        F(12) = sho_fadd68(x, F(14)); TRAP(0x088F9504u);
        psp_fpu_set_cond(psp_fcmp(14, F(12), F(13))); TRAP(0x088F9508u);
        if (psp_fpu_cond()) { PROBE(0x088F94B4u); F(0) = psp_bits_to_f32(a2); return; }   /* bc1tl back to 94B4 */
        R(A3) = 0x00800000u;                         /* bgez delay slot */
        if ((int32_t)a2 < 0) { R(A1) = (uint32_t)((int32_t)0x00800000 >> (a1 & 31u)); a2 += R(A1); }
        R(A0) = ~m;
        a2 &= ~m;
        R(A2) = a2;
        F(0) = psp_bits_to_f32(a2);
        return;
    }
    /* 088F9480: |x| < 1 */
    F(13) = psp_bits_to_f32(0);
    R(A0) = 0x7149F2CAu;
    F(14) = psp_bits_to_f32(0x7149F2CAu);
    F(12) = sho_fadd68(x, F(14)); TRAP(0x088F9490u);
    psp_fpu_set_cond(psp_fcmp(14, F(12), F(13))); TRAP(0x088F9494u);
    if (psp_fpu_cond()) { F(0) = psp_bits_to_f32(a2); return; }
    R(A0) = 0x80000000u;                             /* bltz delay slot */
    if ((int32_t)a2 < 0) {
        R(A0) = 0x7FFFFFFFu & a2;
        if (!R(A0)) { PROBE(0x088F94B4u); F(0) = psp_bits_to_f32(a2); return; }   /* -0, beql back to 94B4 */
        R(A2) = 0xBF800000u;
        F(0) = psp_bits_to_f32(0xBF800000u);
        return;
    }
    R(A2) = 0;
    F(0) = psp_bits_to_f32(0);
}

void psp_func_088F9454(void) {
    if (!sho_leaf_on) { sho_leaf_ref_088F9454(); return; }
    sho_prof_fn = 0x088F9454u;
    PROBE(0x088F9454u);
    sho_leaf_calls[0]++;
    floor_native();
}

void psp_func_088DE630(void) {
    if (!sho_leaf_on) { sho_leaf_ref_088DE630(); return; }
    sho_prof_fn = 0x088DE630u;
    PROBE(0x088DE630u);
    sho_leaf_calls[1]++;
    const uint32_t ra = R(31);
    const float f20 = F(20), f22 = F(22);
    const uint32_t s0r = R(S0), s1r = R(S1), s2r = R(S2), s3r = R(S3);
    const float x = F(12), y = F(13);
    F(14) = psp_bits_to_f32(psp_f32_to_i32(x, PSP_RM_RZ)); TRAP(0x088DE640u);
    F(15) = psp_bits_to_f32(psp_f32_to_i32(y, PSP_RM_RZ)); TRAP(0x088DE648u);
    const uint32_t s0 = psp_f32_to_bits(F(14)) & 0x3Fu, s1 = psp_f32_to_bits(F(15)) & 0x3Fu;
    const uint32_t s2 = (s0 + 1u) & 0x3Fu, s3 = (s1 + 1u) & 0x3Fu;
    /* floor(x) */
    F(12) = x;
    psp_cpu.pc = 0x088DE680u;                    /* kept by the generated code before each call */
    R(31) = 0x088DE684u; sho_prof_fn = 0x088F9454u; PROBE(0x088F9454u); floor_native(); sho_prof_fn = 0x088DE630u;
    const float fx = sho_fsub68(x, F(0)); TRAP(0x088DE684u);
    /* floor(y): mov.s $f12, $f20 in the delay slot */
    F(12) = y;
    psp_cpu.pc = 0x088DE68Cu;
    R(31) = 0x088DE690u; sho_prof_fn = 0x088F9454u; PROBE(0x088F9454u); floor_native(); sho_prof_fn = 0x088DE630u;
    const float fl_y = F(0);
    const uint32_t base = 0x089F140Cu, t0 = s2 << 8;
    R(A3) = base; R(T0) = t0;
    const float a = psp_read_f32((s0 << 8) + (s1 << 2) + base);
    const float b = psp_read_f32(t0 + (s1 << 2) + base);
    const float c = psp_read_f32((s0 << 8) + (s3 << 2) + base);
    const float d = psp_read_f32(t0 + (s3 << 2) + base);
    R(A2) = s3 << 2; R(A1) = t0 + (s3 << 2); R(A0) = t0 + (s3 << 2) + base;
    F(12) = a;
    F(14) = sho_fsub68(b, a); TRAP(0x088DE6D8u);
    F(16) = sho_fsub68(d, c); TRAP(0x088DE6DCu);
    F(13) = sho_fsub68(y, fl_y); TRAP(0x088DE6E0u);
    F(14) = sho_fmul68(F(14), fx); TRAP(0x088DE6E4u);
    F(16) = sho_fmul68(F(16), fx); TRAP(0x088DE6E8u);
    F(0) = sho_fadd68(F(14), a); TRAP(0x088DE6ECu);
    F(15) = sho_fadd68(F(16), c); TRAP(0x088DE6F0u);
    F(15) = sho_fsub68(F(15), F(0)); TRAP(0x088DE6F4u);
    F(13) = sho_fmul68(F(15), F(13)); TRAP(0x088DE6F8u);
    F(0) = sho_fadd68(F(13), F(0)); TRAP(0x088DE6FCu);
    /* epilogue restores */
    F(20) = f20; F(22) = f22;
    R(S0) = s0r; R(S1) = s1r; R(S2) = s2r; R(S3) = s3r;
    R(31) = ra;
}

/* ---- 08863AF0: particle field update (Claude 01.05-c3) -------------------
 * Literal transcription of the MIPS code. Its own 112-byte stack frame lives
 * in a local array instead of guest RAM (the original spills and reloads it;
 * those bytes are dead after return). Every access to guest data (object,
 * camera, particle array) is the same psp_read32/psp_read_f32/psp_write_f32
 * call in the same order, so bytes, write stamps and serials are the
 * original's. Calls 088F9568/088F932C (sin/cos-like guest code) and 088DE630
 * (noise) with sp, ra and pc set as the generated code sets them. */
void sho_leaf_ref_08863AF0(void);
void psp_func_088F9568(void);
void psp_func_088F932C(void);
#define FB(x) psp_f32_to_bits(x)
#define BF(x) psp_bits_to_f32(x)
#define ADD(a, b, pc) ({ const float r_ = sho_fadd68((a), (b)); TRAP(pc); r_; })
#define SUB(a, b, pc) ({ const float r_ = sho_fsub68((a), (b)); TRAP(pc); r_; })
#define MUL(a, b, pc) ({ const float r_ = sho_fmul68((a), (b)); TRAP(pc); r_; })
#define CMP(code, a, b, pc) do { psp_fpu_set_cond(psp_fcmp((code), (a), (b))); TRAP(pc); } while (0)
#define CALL(fn, ret_, at_) do { R(31) = (ret_); psp_cpu.pc = (at_); fn(); sho_prof_fn = 0x08863AF0u; } while (0)
#define RD(a) psp_read_f32(a)
#define WR(a, v) psp_write_f32((a), (v))
#define SLT(a, b) ((int32_t)(a) < (int32_t)(b))

/* ---- Claude 120: 08863AF0's particle loop on three lanes -----------------
 * Each pass of the loop reads one 16-byte particle, the object's +132/+136,
 * the noise table and loop invariants, and writes only that particle. So all
 * particles but the last are computed by pure copies of the loop body, the
 * noise (088DE630) and floorf (088F9454) on the caller and two workers
 * (claude_pool.c), from host spans resolved on the caller; nothing on a lane
 * touches psp_cpu, guest memory helpers or shared counters. The caller then
 * writes their final x/y/z with one block write, ORs in the sticky FPU flags
 * their conversions raise, adds the noise calls, and runs the loop as before:
 * a computed particle only replays its probes (same pcs, same order), and the
 * last particle -- and any particle a lane could not do exactly -- runs the
 * original body, which leaves every register, FCR31 and probe as before.
 *
 * Exactness: a lane does an add/sub/mul only when the fast COP1 path
 * (fpu_fast68.h) would keep the result -- the same (float) of the double
 * result -- and requires that path to be active for the call; a NaN compare,
 * an out-of-range conversion, or any result the fast path would hand to the
 * old function marks the particle slow, and the caller runs it. The particle
 * array must lie in RAM and must not overlap +132..+140 of the object or the
 * table; otherwise the loop runs serially. */
#include "claude_pool.h"
int psp_sched_stopping(void) __attribute__((weak));   /* psprecomp/sched.h; weak only so the host fixture need not link the scheduler */
uint32_t sho_field120_on = 1;
uint32_t sho_field120_min = 128;   /* fewer particles: the serial loop */
uint64_t sho_field120_stats[9];    /* calls, parallel, particles, slow, prepare/lanes/commit us, worker lanes, inner floor probes */
enum { F120_SLOW = 1, F120_PX = 2, F120_PY = 4, F120_MAX = 8192 };
#define F120_TABLE 0x089F140Cu
#define F120_TABLE_SIZE (64u * 64u * 4u)

typedef struct {
    float o132, o136, f20, f22, f24, f26, f28, f30, st12, st6, st8, st14, st13;
    const uint8_t *src, *table;
    uint32_t n;                    /* particles the lanes do: all but the last */
    float (*out)[3];
    uint8_t *flag;
    uint32_t sticky[SHO_POOL_LANES];
} field120_job;

static inline float f120_ld(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }
/* The fast COP1 path's result, or 0 when it would take the old function. */
static inline int f120_op(int op, float a, float b, float *r) {
    const double x = a, y = b, e = op == 0 ? x + y : op == 1 ? x - y : x * y;
    const float v = (float)e;
    const uint32_t rb = psp_f32_to_bits(v), k = rb & 0x7F800000u;
    if (k - 0x00800000u < 0x7F000000u || (!(rb << 1) && e == 0.0)) { *r = v; return 1; }
    return 0;
}
#define OPF(op, a, b, dst) do { if (!f120_op((op), (a), (b), &(dst))) return 0; } while (0)
#define ORD(a, b) do { if ((a) != (a) || (b) != (b)) return 0; } while (0)   /* lt/le raise V on NaN */

/* floor_native without the registers: F0 in *r, its inner probe in *probe. */
static int f120_floor(float x, float *r, int *probe) {
    uint32_t a2 = psp_f32_to_bits(x);
    const uint32_t a1 = ((uint32_t)((int32_t)a2 >> 23) & 0xFFu) - 127u;
    const float huge = psp_bits_to_f32(0x7149F2CAu);
    float t;
    *probe = 0;
    if (!((int32_t)a1 < 23)) { if (a1 == 0x80u) return 0; *r = x; return 1; }
    if ((int32_t)a1 >= 0) {
        const uint32_t m = (uint32_t)((int32_t)0x007FFFFF >> (a1 & 31u));
        if (!(a2 & m)) { *r = x; return 1; }
        OPF(0, x, huge, t);
        if (t <= 0.0f) { *probe = 1; *r = x; return 1; }
        if ((int32_t)a2 < 0) a2 += (uint32_t)((int32_t)0x00800000 >> (a1 & 31u));
        *r = psp_bits_to_f32(a2 & ~m);
        return 1;
    }
    OPF(0, x, huge, t);
    if (t <= 0.0f) { *r = x; return 1; }
    if ((int32_t)a2 < 0) {
        if (!(a2 & 0x7FFFFFFFu)) { *probe = 1; *r = x; return 1; }
        *r = psp_bits_to_f32(0xBF800000u);
        return 1;
    }
    *r = psp_bits_to_f32(0);
    return 1;
}

/* cvt.w.s under RZ for a finite in-range value: the integer and the sticky I. */
static int f120_trunc(float v, uint32_t *w, uint32_t *sticky) {
    if (v != v || !(v < 2147483648.0f) || v < -2147483648.0f) return 0;
    const int32_t i = (int32_t)v;
    if ((float)i != v) *sticky |= PSP_FE_I << 2;
    *w = (uint32_t)i;
    return 1;
}

/* psp_func_088DE630 on values. */
static int f120_noise(const field120_job *j, float x, float y, float *out, uint8_t *fl, uint32_t *sticky) {
    uint32_t ix, iy;
    if (!f120_trunc(x, &ix, sticky) || !f120_trunc(y, &iy, sticky)) return 0;
    const uint32_t s0 = ix & 0x3Fu, s1 = iy & 0x3Fu, s2 = (s0 + 1u) & 0x3Fu, s3 = (s1 + 1u) & 0x3Fu;
    float flx, fly, fx, fy, e14, e16, e0, e15, e13;
    int px, py;
    if (!f120_floor(x, &flx, &px)) return 0;
    OPF(1, x, flx, fx);
    if (!f120_floor(y, &fly, &py)) return 0;
    *fl |= (px ? F120_PX : 0) | (py ? F120_PY : 0);
    const float a = f120_ld(j->table + (s0 << 8) + (s1 << 2)), b = f120_ld(j->table + (s2 << 8) + (s1 << 2));
    const float c = f120_ld(j->table + (s0 << 8) + (s3 << 2)), d = f120_ld(j->table + (s2 << 8) + (s3 << 2));
    OPF(1, b, a, e14); OPF(1, d, c, e16); OPF(1, y, fly, fy);
    OPF(2, e14, fx, e14); OPF(2, e16, fx, e16);
    OPF(0, e14, a, e0); OPF(0, e16, c, e15); OPF(1, e15, e0, e15);
    OPF(2, e15, fy, e13); OPF(0, e13, e0, *out);
    return 1;
}

/* One pass of the loop body on values: the particle's final x, y, z. */
static int f120_particle(const field120_job *j, uint32_t k, uint32_t *sticky) {
    const uint8_t *p = j->src + 16u * k;
    const float x0 = f120_ld(p), y0 = f120_ld(p + 4), z0 = f120_ld(p + 8);
    float nx, nz, n, f12, f13, f14, f18, px, pz, py;
    uint8_t fl = 0;
    OPF(0, x0, j->o132, nx);
    OPF(0, z0, j->o136, nz);
    if (!f120_noise(j, nx, nz, &n, &fl, sticky)) return 0;
    OPF(2, n, j->f28, f12);
    OPF(0, x0, j->st12, f13);
    OPF(0, y0, f12, f12);
    OPF(0, z0, j->f30, f14);
    OPF(0, j->f24, f12, f18);
    px = f13; py = f18; pz = f14;
    ORD(px, j->st6);  if (px < j->st6)  OPF(0, px, j->f20, px);
    ORD(pz, j->st8);  if (pz < j->st8)  OPF(0, pz, j->f20, pz);
    ORD(px, j->st14); if (!(px <= j->st14)) OPF(1, px, j->f20, px);
    ORD(pz, j->st13); if (!(pz <= j->st13)) OPF(1, pz, j->f20, pz);
    ORD(py, j->f26);  if (py < j->f26)  OPF(0, py, j->f22, py);
    ORD(py, j->f22);  if (!(py <= j->f22)) OPF(1, py, j->f22, py);
    j->out[k][0] = px; j->out[k][1] = py; j->out[k][2] = pz;
    j->flag[k] = fl;
    return 1;
}
#undef OPF
#undef ORD

static void f120_lane(void *ctx, unsigned lane) {
    field120_job *j = ctx;
    const uint32_t lo = (uint32_t)((uint64_t)j->n * lane / SHO_POOL_LANES);
    const uint32_t hi = (uint32_t)((uint64_t)j->n * (lane + 1u) / SHO_POOL_LANES);
    uint32_t sticky = 0;
    for (uint32_t k = lo; k < hi; k++)
        if (!f120_particle(j, k, &sticky)) j->flag[k] = F120_SLOW;
    j->sticky[lane] = sticky;
}

static float f120_out[F120_MAX][3];
static uint8_t f120_flag[F120_MAX];
static uint8_t f120_buf[F120_MAX * 16u];
#include "field120_neon.inc"   /* Claude 90 */
#ifndef SHO_RELAX299
#define SHO_RELAX299 0
#endif
#if defined(__ARM_NEON) || defined(SHO_PARTICLE_VECTOR_TEST)
static uint64_t particle_compute_us,particle_check_us,particle_commits,particle_commit_us;
#ifdef SHO_PARTICLE_VECTOR_TEST
int sho_particle_underflow_guard_test(void){
 float32x4_t a=vdupq_n_f32(0x1p-80f),b=vdupq_n_f32(0x1p-80f);uint32x4_t bad=vdupq_n_u32(0);
 a=vmulq_f32(a,b); /* Test the guard rule against nonzero original operands. */
 bad=particle_result_invalid(a,vdupq_n_u32(0));
 uint32_t lanes[4];vst1q_u32(lanes,bad);return lanes[0]&&lanes[1]&&lanes[2]&&lanes[3];
}
#endif
static float f90_chk_out[F120_MAX][3];
static uint8_t f90_chk_flag[F120_MAX];
/* The NEON pass on the caller; every 8th call the scalar pass on every
   particle too, compared bit for bit (a mismatch keeps the scalar results
   and turns the NEON path off). Returns the sticky flags to OR. */
static uint32_t field90_lanes(field120_job *j) {
    const uint64_t at = sho_pool_us();
    uint32_t sticky = particle_kernel(j);
    particle_compute_us += sho_pool_us()-at;
    const uint64_t check_at=sho_pool_us();
    sho_field90_stats[0]++; sho_field90_stats[1] += j->n;
    if (!SHO_RELAX299 && !(sho_field90_stats[0] & 7u)) {   /* 299: results are NEON's, not bit-checked */
        sho_field90_stats[3]++;
        uint32_t s2 = 0; int bad = 0;
        field120_job c = *j; c.out = f90_chk_out; c.flag = f90_chk_flag;
        for (uint32_t k = 0; k < j->n; k++) {
            c.flag[k] = 0;
            if (!f120_particle(&c, k, &s2)) c.flag[k] = F120_SLOW;
            if (j->flag[k] & F120_SLOW) continue;
            if ((c.flag[k] & F120_SLOW) || c.flag[k] != j->flag[k] || memcmp(c.out[k], j->out[k], 12)) bad = 1;
        }
        if (bad) {
            sho_field90_stats[4]++; sho_field90_on = 0;
            memcpy(j->out, f90_chk_out, (size_t)j->n * 12); memcpy(j->flag, f90_chk_flag, j->n);
            sticky = s2;
            fprintf(stderr, "FIELD90 MISMATCH call=%llu particles=%u; NEON path off\n", (unsigned long long)sho_field90_stats[0], j->n);
        }
    }
    particle_check_us += sho_pool_us()-check_at;
    for (uint32_t k = 0; k < j->n; k++) sho_field90_stats[2] += j->flag[k] & F120_SLOW;
    sho_field90_stats[5] += sho_pool_us() - at;
    if (!(sho_field90_stats[0] & 63u)) {
        static uint64_t last[6];
        fprintf(stderr, "PERF FIELD90 calls=%llu particles=%llu slow=%llu checks=%llu mismatches=%llu us_per_call=%.1f on=%u\n",
                (unsigned long long)(sho_field90_stats[0] - last[0]), (unsigned long long)(sho_field90_stats[1] - last[1]),
                (unsigned long long)(sho_field90_stats[2] - last[2]), (unsigned long long)(sho_field90_stats[3] - last[3]),
                (unsigned long long)(sho_field90_stats[4] - last[4]),
                (double)(sho_field90_stats[5] - last[5]) / (double)(sho_field90_stats[0] - last[0]), sho_field90_on);
        memcpy(last, sho_field90_stats, sizeof last);
    }
    return sticky;
}
#endif

static int f120_disjoint(uint32_t a, uint32_t an, uint32_t b, uint32_t bn) {
    a &= PSP_ADDR_MASK; b &= PSP_ADDR_MASK;
    return (uint64_t)a + an <= b || (uint64_t)b + bn <= a;
}

/* Before the loop: compute particles 0..n-2 on the lanes and write them.
 * Returns their flags, or NULL for the plain serial loop. */
static const uint8_t *field120_run(const uint32_t *st) {
    const uint32_t n = R(S2), base = R(S1);
    sho_field120_stats[0]++;
    if (!sho_field120_on || n < sho_field120_min || n > F120_MAX) return NULL;
    if ((psp_cpu.fcr31 & SHO_FPU68_GUARD) || !sho_fpu68_on) return NULL;
    /* A probe can hand the token over only in psp_sched_stop_all (shutdown):
       then the serial loop's own order holds. */
    if (psp_sched_stopping && psp_sched_stopping()) return NULL;
    const uint32_t bytes = 16u * (n - 1u);
    const uint32_t a = base & PSP_ADDR_MASK;
    if (a < PSP_RAM_BASE || a - PSP_RAM_BASE >= PSP_RAM_SIZE || bytes > PSP_RAM_SIZE - (a - PSP_RAM_BASE)) return NULL;
    if (!f120_disjoint(base, 16u * n, R(S0) + 132u, 8u) || !f120_disjoint(base, 16u * n, F120_TABLE, F120_TABLE_SIZE)) return NULL;
    const uint64_t t0 = sho_pool_us();
    field120_job j;
    j.src = psp_mem_read_ptr(base, bytes);
    j.table = psp_mem_read_ptr(F120_TABLE, F120_TABLE_SIZE);
    if (!j.src || !j.table) return NULL;
    j.o132 = RD(R(S0) + 132); j.o136 = RD(R(S0) + 136);
    j.f20 = F(20); j.f22 = F(22); j.f24 = F(24); j.f26 = F(26); j.f28 = F(28); j.f30 = F(30);
    j.st12 = BF(st[12]); j.st6 = BF(st[6]); j.st8 = BF(st[8]); j.st14 = BF(st[14]); j.st13 = BF(st[13]);
    j.n = n - 1u; j.out = f120_out; j.flag = f120_flag;
    const uint64_t t1 = sho_pool_us();
#if defined(__ARM_NEON) || defined(SHO_PARTICLE_VECTOR_TEST)
    if (sho_field90_on) {   /* Claude 90: NEON on the caller, no pool */
        j.sticky[0] = field90_lanes(&j); j.sticky[1] = j.sticky[2] = 0;
    } else
#endif
    sho_field120_stats[7] += sho_pool_run(SHO_POOL_FIELD, f120_lane, &j);
    const uint64_t t2 = sho_pool_us();
    /* Commit: the computed particles' x/y/z over a copy of the array. */
    memcpy(f120_buf, j.src, bytes);
    uint32_t done = 0;
    for (uint32_t k = 0; k < j.n; k++) {
        if (f120_flag[k] & F120_SLOW) continue;
        memcpy(f120_buf + 16u * k, f120_out[k], 12);
        done++;
        sho_field120_stats[8] += !!(f120_flag[k] & F120_PX) + !!(f120_flag[k] & F120_PY);
    }
    if (psp_mem_write_block(base, f120_buf, bytes)) return NULL;   /* nothing written: serial loop */
    psp_cpu.fcr31 |= j.sticky[0] | j.sticky[1] | j.sticky[2];
    sho_leaf_calls[1] += done;
    sho_field120_stats[1]++; sho_field120_stats[2] += n; sho_field120_stats[3] += j.n - done;
    sho_field120_stats[4] += t1 - t0; sho_field120_stats[5] += t2 - t1; sho_field120_stats[6] += sho_pool_us() - t2;
#if defined(__ARM_NEON) || defined(SHO_PARTICLE_VECTOR_TEST)
    particle_commit_us += sho_pool_us()-t2;particle_commits++;
#endif
    return f120_flag;
}

/* Test hook (tests/claude_leaf_test.c): the lanes' noise on values. */
int sho_field120_noise_test(float x, float y, float *out, uint8_t *fl, uint32_t *sticky) {
    field120_job j;
    j.table = psp_mem_read_ptr(F120_TABLE, F120_TABLE_SIZE);
    return j.table && f120_noise(&j, x, y, out, fl, sticky);
}

/* The probes a computed particle's pass would have made, in order. */
static void field120_probes(uint8_t fl) {
    PROBE(0x088DE630u);
    PROBE(0x088F9454u); if (fl & F120_PX) PROBE(0x088F94B4u);
    PROBE(0x088F9454u); if (fl & F120_PY) PROBE(0x088F94B4u);
}

static void field_native(void) {
    uint32_t st[28];                                /* the 112-byte frame, by word */
    const uint32_t sp0 = R(29);
    R(29) = sp0 - 112u;
    st[17] = FB(F(20)); st[18] = FB(F(22)); st[23] = R(S0); st[24] = R(S1); st[26] = R(S3);
    F(20) = F(12); R(S0) = R(A0); F(22) = F(13); R(S3) = R(A1); R(S1) = R(A2);
    st[19] = FB(F(24)); st[20] = FB(F(26)); st[21] = FB(F(28)); st[22] = FB(F(30));
    st[25] = R(S2); st[27] = R(31);
    { const int c = R(A2) == 0; R(S2) = R(A3); if (c) goto done; }
    R(A0) = psp_read32(R(S3) + 20); R(A0) = psp_read32(R(A0) + 56); R(A0) += 16; R(A0) += 48;
    F(12) = RD(R(A0) + 0); F(13) = RD(R(A0) + 4); R(A1) = FB(F(12)); F(14) = RD(R(A0) + 8); R(A0) = FB(F(13));
    st[3] = R(A1); R(A1) = FB(F(14)); st[4] = R(A0); st[5] = R(A1);
    R(A0) = R(29) + 12u;
    F(15) = BF(st[3]); F(16) = BF(st[5]); R(A1) = FB(F(15)); F(12) = BF(st[4]);
    F(13) = ADD(F(15), F(20), 0x08863B84u);
    st[6] = R(A1); R(A0) = FB(F(16)); F(14) = BF(st[6]); st[8] = R(A0);
    F(16) = ADD(F(16), F(20), 0x08863B98u);
    F(17) = BF(st[8]); R(A0) = FB(F(12)); st[14] = FB(F(13));
    F(13) = SUB(F(14), F(20), 0x08863BA8u);
    st[7] = R(A0);
    F(15) = SUB(F(17), F(20), 0x08863BB0u);
    st[13] = FB(F(16)); R(A0) = 0x40000000u; st[6] = FB(F(13)); st[8] = FB(F(15)); F(13) = BF(R(A0));
    F(12) = RD(R(S0) + 140);
    F(20) = MUL(F(20), F(13), 0x08863BCCu);
    F(24) = RD(R(S0) + 132);                        /* delay slot */
    CALL(psp_func_088F9568, 0x08863BD8u, 0x08863BD4u);
    F(12) = RD(R(S3) + 8); F(14) = RD(R(S0) + 152);
    F(15) = MUL(F(0), F(12), 0x08863BE0u);
    F(13) = MUL(F(15), F(14), 0x08863BE4u);
    F(12) = RD(R(S0) + 140); F(26) = RD(R(S0) + 136);
    F(13) = ADD(F(24), F(13), 0x08863BF0u);
    WR(R(S0) + 132, F(13));                         /* delay slot */
    CALL(psp_func_088F932C, 0x08863BFCu, 0x08863BF8u);
    F(12) = RD(R(S3) + 8); F(13) = RD(R(S0) + 152);
    F(12) = MUL(F(0), F(12), 0x08863C04u);
    F(16) = RD(R(S0) + 164); F(15) = RD(R(S0) + 140); F(14) = RD(R(S0) + 168);
    F(12) = MUL(F(12), F(13), 0x08863C14u);
    F(17) = RD(R(S0) + 144);
    F(12) = ADD(F(26), F(12), 0x08863C1Cu);
    WR(R(S0) + 136, F(12));
    F(12) = RD(R(S3) + 8);
    F(12) = MUL(F(12), F(16), 0x08863C28u);
    F(12) = ADD(F(15), F(12), 0x08863C2Cu);
    WR(R(S0) + 140, F(12));
    F(12) = RD(R(S3) + 8);
    F(12) = MUL(F(12), F(14), 0x08863C38u);
    F(12) = SUB(F(17), F(12), 0x08863C3Cu);
    WR(R(S0) + 144, F(12));                         /* delay slot */
    CALL(psp_func_088F9568, 0x08863C48u, 0x08863C44u);
    F(12) = RD(R(S3) + 8); F(13) = RD(R(S0) + 148);
    F(15) = MUL(F(0), F(12), 0x08863C50u);
    F(16) = RD(R(S0) + 160);
    F(13) = MUL(F(13), F(12), 0x08863C58u);
    F(24) = MUL(F(15), F(16), 0x08863C5Cu);
    F(12) = RD(R(S0) + 144);
    st[15] = FB(F(13));                             /* delay slot */
    CALL(psp_func_088F932C, 0x08863C6Cu, 0x08863C68u);
    F(28) = RD(R(S3) + 8);
    F(26) = BF(0);
    F(30) = RD(R(S0) + 160);
    F(12) = F(26);
    F(13) = MUL(F(0), F(28), 0x08863C7Cu);
    F(14) = RD(R(S0) + 156);
    R(A0) = psp_read32(R(S0) + 176);
    st[12] = FB(F(24));
    F(28) = MUL(F(28), F(14), 0x08863C8Cu);
    {
        const int c = R(A0) != 0;
        F(30) = MUL(F(13), F(30), 0x08863C94u);       /* delay slot */
        if (c) {
            R(A0) = psp_read32(R(S3) + 20);
            F(12) = RD(R(S0) + 172);
            R(A0) = psp_read32(R(A0) + 56);
            R(A1) = psp_read32(R(S0) + 56);
            R(A2) = R(A0) + 16;
            F(13) = RD(R(A2) + 52);
            R(A0) = R(A0) + 16;
            F(14) = RD(R(A0) + 52);
            F(12) = SUB(F(13), F(12), 0x08863CC8u);
            WR(R(A1) + 68, F(14));
        }
    }
    R(S3) = 0;
    R(A0) = SLT(R(S3), R(S2));
    if (!R(A0)) goto done;
    F(24) = BF(st[15]);
    F(24) = ADD(F(12), F(24), 0x08863CE4u);
    /* Claude 120: all particles but the last on three lanes (field120_run);
       the loop below then only replays their probes. */
    const uint8_t *done120 = field120_run(st);
    for (;;) {
        if (done120 && R(S3) + 1u < R(S2) && !(done120[R(S3)] & F120_SLOW)) {
            field120_probes(done120[R(S3)]);
            goto next120;
        }
        st[16] = FB(F(26));
        F(12) = RD(R(S1) + 0); F(13) = RD(R(S0) + 132); F(26) = RD(R(S1) + 4);
        F(12) = ADD(F(12), F(13), 0x08863CF8u);
        F(14) = RD(R(S1) + 8); F(13) = RD(R(S0) + 136);
        F(13) = ADD(F(14), F(13), 0x08863D08u);       /* delay slot */
        CALL(psp_func_088DE630, 0x08863D0Cu, 0x08863D08u);
        F(12) = MUL(F(0), F(28), 0x08863D0Cu);
        F(15) = BF(st[12]);
        F(16) = RD(R(S1) + 0); F(17) = RD(R(S1) + 8);
        F(13) = ADD(F(16), F(15), 0x08863D1Cu);
        F(12) = ADD(F(26), F(12), 0x08863D20u);
        F(14) = ADD(F(17), F(30), 0x08863D24u);
        F(18) = ADD(F(24), F(12), 0x08863D28u);
        WR(R(S1) + 4, F(12)); WR(R(S1) + 0, F(13)); WR(R(S1) + 8, F(14)); WR(R(S1) + 4, F(18));
        F(12) = RD(R(S1) + 0); F(13) = BF(st[6]);
        CMP(12, F(12), F(13), 0x08863D44u);
        { const int c = psp_fpu_cond(); F(26) = BF(st[16]);
          if (c) { F(12) = ADD(F(12), F(20), 0x08863D54u); WR(R(S1) + 0, F(12)); } }
        F(12) = RD(R(S1) + 8); F(13) = BF(st[8]);
        CMP(12, F(12), F(13), 0x08863D64u);
        if (psp_fpu_cond()) { F(12) = ADD(F(12), F(20), 0x08863D74u); WR(R(S1) + 8, F(12)); }
        F(12) = RD(R(S1) + 0); F(13) = BF(st[14]);
        CMP(14, F(12), F(13), 0x08863D84u);
        if (!psp_fpu_cond()) { F(12) = SUB(F(12), F(20), 0x08863D94u); WR(R(S1) + 0, F(12)); }
        F(12) = RD(R(S1) + 8); F(13) = BF(st[13]);
        CMP(14, F(12), F(13), 0x08863DA4u);
        if (!psp_fpu_cond()) { F(12) = SUB(F(12), F(20), 0x08863DB4u); WR(R(S1) + 8, F(12)); }
        F(12) = RD(R(S1) + 4);
        CMP(12, F(12), F(26), 0x08863DC0u);
        if (psp_fpu_cond()) { F(12) = ADD(F(12), F(22), 0x08863DD0u); WR(R(S1) + 4, F(12)); }
        CMP(14, F(12), F(22), 0x08863DD8u);
        if (!psp_fpu_cond()) { F(12) = SUB(F(12), F(22), 0x08863DE8u); WR(R(S1) + 4, F(12)); }
    next120:
        R(S3) += 1;
        R(A0) = SLT(R(S3), R(S2));
        { const int c = R(A0) != 0; R(S1) += 16; if (!c) break; PROBE(0x08863CE8u); }
    }
done:
    F(20) = BF(st[17]); F(22) = BF(st[18]); F(24) = BF(st[19]); F(26) = BF(st[20]);
    F(28) = BF(st[21]); F(30) = BF(st[22]);
    R(S0) = st[23]; R(S1) = st[24]; R(S2) = st[25]; R(S3) = st[26]; R(31) = st[27];
    R(29) = sp0;
}

void psp_func_08863AF0(void) {
    { extern uint64_t sho_ptx_old_calls[16]; sho_ptx_old_calls[8]++; }   /* s1b: 0 while the cloud subsystem runs */
#ifdef SHO_GAME_NATIVE
    sho_game_field_calls++;
#endif
#ifdef SHO_PARTICLES_NATIVE_AB
    sho_particles_field_calls++;
#endif
    DEBUG_PARTICLE_OMIT(0); /* Cosmetic field simulation; invisible in this debug profile. */
    if (!sho_leaf_on) { sho_leaf_ref_08863AF0(); return; }
    sho_prof_fn = 0x08863AF0u;
    PROBE(0x08863AF0u);
    sho_leaf_calls[2]++;
#ifdef SHO_NATIVE_PARTICLE_FIELD
    extern void sho_update_particle_field_entry(void);
#ifdef SHO_GAME_NATIVE_AB
    if(sho_game_native_variant<2){field_native();return;}
#endif
#ifdef SHO_PARTICLES_NATIVE_AB
    if(sho_particles_native_variant<2){field_native();return;}
#endif
    sho_update_particle_field_entry();
#else
    field_native();
#endif
}

/* ---- 0886432C: particle sprites (Claude 01.05-c5) ------------------------
 * Per particle (16-byte entries): depth along the camera axis, near/far fade,
 * one GU_SPRITES vertex pair (2 x 20 bytes: u16 uv, colour, float xyz) into GE
 * list memory; every 128 sprites the batch is drawn through 08982E6C and a new
 * 0x1400-byte buffer is taken from 08982BC0.
 *
 * Literal transcription. The frame is different from 08863AF0: its address
 * (sp+84) is passed to 0898B854, so every stack store is also a real
 * psp_write32 (guest RAM identical to the original, stack included); only the
 * reloads come from a local mirror, which is refreshed from RAM after each
 * guest call in case a callee wrote into the frame. */
void sho_leaf_ref_0886432C(void);
void psp_func_0898B854(void);
void psp_func_0898BCC0(void);
void psp_func_0898B93C(void);
void psp_func_08982BC0(void);
void psp_func_08982E6C(void);
enum { S4 = 20, S5 = 21, S6 = 22, S7 = 23, FP = 30, V0 = 2 };
#define DIV(a, b, pc) ({ const float r_ = sho_fdiv68((a), (b)); TRAP(pc); r_; })

struct frame { uint32_t sp, n, w[88]; };
static inline void fsw(struct frame *f, uint32_t off, uint32_t v) { f->w[off >> 2] = v; psp_write32(f->sp + off, v); }
static inline uint32_t flw(const struct frame *f, uint32_t off) { return f->w[off >> 2]; }
static void fsync(struct frame *f) { for (uint32_t i = 0; i < f->n; i++) f->w[i] = psp_read32(f->sp + 4 * i); }
#define FSW(off, v) fsw(&fr, (off), (v))
#define FLW(off) flw(&fr, (off))
#define FSWC(off, x) fsw(&fr, (off), FB(x))
#define FLWC(off) BF(flw(&fr, (off)))
#define GCALL(fn, ret_, at_) do { R(31) = (ret_); psp_cpu.pc = (at_); fn(); sho_prof_fn = 0x0886432Cu; fsync(&fr); } while (0)
#define GCALL2(fn, ret_, at_) do { R(31) = (ret_); psp_cpu.pc = (at_); fn(); sho_prof_fn = 0x0886490Cu; fsync(&fr); } while (0)

/* ---- Claude 121: 0886432C's sprite loop on three lanes -------------------
 * A pass reads one particle, frame invariants (+240..+264), the object's
 * +88/+92/+96 and the camera at 0x08D8B578+8..+16, and either does nothing
 * more (depth test fails) or writes one 40-byte vertex pair at A1 and counts
 * it; every 128th counted sprite draws (08982E6C) and takes a new buffer
 * (08982BC0) -- guest calls that see the whole CPU state. So the lanes
 * compute, per particle, the depth test, the vertex bytes and every register
 * the pass leaves (FPRs, FCR31 C/cause/sticky I, A2/A3/T0), from host spans
 * and values the caller read before the loop; nothing on a lane touches
 * psp_cpu, guest memory or shared counters. The caller runs the loop as
 * before: a computed particle only sets those registers, appends its bytes
 * to a pending block and counts; the block is written with one block write
 * before every guest call and before any pass that runs the original body
 * (the slow ones, and every pass if the lanes were declined). After each
 * guest call every invariant the lanes used is checked again -- frame words,
 * F20..F30, S2/S4/S5/FP, the object and camera words, the particle array's
 * write generation -- and if anything moved the rest of the loop runs the
 * original body. Same exactness rule as FIELD120 (fast COP1 path only). */
uint32_t sho_sprite121_on = 1;
uint32_t sho_sprite121_min = 64;
/* Claude 236: 0 = the pool lanes (Claude 121) even when the 208 deferred path
 * is available. Measured p236 (lanes, pool on CPU1|CPU2 at 0x70): no frame
 * gain (83.5 vs 82.8 ms): the lanes take 0.94 ms per call instead of the
 * caller's 2.7 ms visibility loop, but the GE front then captures the vertex
 * bytes (StallAddr 16.2 -> 17.8% of the main thread). So 1, the 208 path. */
uint32_t sho_sprite121_defer = 1;
uint64_t sho_sprite121_stats[10];   /* calls, parallel, particles, visible, slow, declined after a call, prepare/lanes/loop us, worker lanes */
enum { S121_MAX = 4096 };
typedef struct {
    float f0, f2, f12, f13, f14, f15, f16, f17, f18, f19;
    uint32_t a2, a3, t0, fcr;          /* fcr: C | cause | sticky bits this pass leaves */
    uint8_t vis, colour, slow;
    uint8_t vtx[40];
} s121_res;
typedef struct {
    float i256, i252, i248, i244, i264, i260, i240;
    float f20, f22, f24, f26, f28, f30, o88, o92, o96, cam8, cam12, cam16;
    uint32_t fp, s5;
    const uint8_t *src;
    uint32_t n;
    s121_res *res;
    int fs;                            /* Claude 208: FCR31 FS at the call */
} s121_job;
static s121_res s121_out[S121_MAX];
static uint64_t sprite_entry_us[2],sprite_mask_skipped,fog_sprite_us;   /* fab42: fog_sprite_us, the native fog sprites */

static __attribute__((noinline)) int sprite_exceptional_operation(int op,float a,float b,float *r){
    const double x=a,y=b,e=op==0?x+y:op==1?x-y:op==2?x*y:x/y;
    const float value=(float)e;const uint32_t bits=psp_f32_to_bits(value),exponent=bits&0x7F800000u;
    if(exponent-0x00800000u<0x7F000000u||(!(bits<<1)&&e==0.0)){*r=value;return 1;}
    return 0;
}
static inline __attribute__((always_inline)) int f121_op(int op, float a, float b, float *r) {
    /* Same normal/zero proof as the compact guest COP1 path. Workers use
     * private values only; unusual inputs/results retain the original double
     * calculation below. Never accept a flushed nonzero result as exact zero. */
    const uint32_t ab=psp_f32_to_bits(a),bb=psp_f32_to_bits(b);
    const int an=(ab&0x7F800000u)-0x00800000u<0x7F000000u||!(ab<<1);
    const int bn=(bb&0x7F800000u)-0x00800000u<0x7F000000u||!(bb<<1);
    if(__builtin_expect(an&&bn,1)){
        const float value=op==0?a+b:op==1?a-b:op==2?a*b:a/b;
        const uint32_t bits=psp_f32_to_bits(value);
        int keep=(bits&0x7F800000u)-0x00800000u<0x7F000000u;
        if(!keep&&!(bits<<1))keep=op==0?a==-b:op==1?a==b:op==2?(!(ab<<1)||!(bb<<1)):(!(ab<<1)&&(bb<<1));
        if(__builtin_expect(keep,1)){*r=value;return 1;}
    }
    return sprite_exceptional_operation(op,a,b,r);
}
#ifdef SHO_SPRITE_ARITHMETIC_TEST
int sho_sprite_arithmetic_test(int op,float a,float b,float *out){return f121_op(op,a,b,out);}
#endif
#define OPS(op, a, b, dst) do { if (!f121_op((op), (a), (b), &(dst))) return 0; } while (0)
#define LTS(a, b, c) do { if ((a) != (a) || (b) != (b)) return 0; (c) = (a) < (b); } while (0)
static inline void s121_put32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static inline void s121_putf(uint8_t *p, float v) { memcpy(p, &v, 4); }

/* One pass on values; 0 when only the original body can do it exactly. */
static int s121_particle(const s121_job *j, uint32_t k, s121_res *q) {
    const uint8_t *p = j->src + 16u * k;
    float x, y, z;
    memcpy(&x, p, 4); memcpy(&y, p + 4, 4); memcpy(&z, p + 8, 4);
    float f12, f13 = x, f14 = y, f15 = z, f16, f17, f18, f19 = j->i264;
    int c;
    OPS(0, j->i256, y, f16);
    OPS(2, j->i252, x, f12);
    OPS(2, j->i248, f16, f17);
    OPS(2, j->i244, z, f18);
    OPS(0, f12, f17, f12);
    OPS(0, f12, f18, f17);
    OPS(0, f17, f19, f17);
    LTS(j->f22, f17, c);
    q->vis = (uint8_t)c; q->colour = 0;
    if (!c) {
        q->f12 = f12; q->f13 = f13; q->f14 = f14; q->f15 = f15; q->f16 = f16; q->f17 = f17; q->f18 = f18; q->f19 = f19;
        q->fcr = 0;
        return 1;
    }
    f19 = j->i260; f18 = j->f20;
    uint32_t a2 = j->fp, a3 = 0, t0 = 0;
    LTS(f17, f19, c);
    f12 = j->o96;
    if (c) { OPS(1, f17, j->f22, f17); OPS(2, f17, j->f30, f18); OPS(2, j->f20, f18, f18); }
    LTS(f14, f12, c);
    if (c) {
        OPS(3, f14, f12, f12); OPS(2, f18, f12, f18); f12 = j->cam8;
    } else {
        f17 = j->i240;
        LTS(f17, f14, c);
        if (!c) f12 = j->cam8;
        else { f17 = j->o88; OPS(1, f17, f14, f14); OPS(3, f14, f12, f12); OPS(2, f18, f12, f18); f12 = j->cam8; }
    }
    float f0, f2;
    f14 = j->cam12;
    OPS(1, f13, f12, f12);
    f17 = j->cam16;
    OPS(1, f16, f14, f14);
    OPS(1, f15, f17, f15);
    OPS(1, f12, j->f28, f19);
    OPS(1, f14, j->f26, f0);
    OPS(1, f15, j->f24, f2);
    OPS(0, j->f26, f14, f13);
    OPS(0, j->f28, f12, f12);
    OPS(0, j->f24, f15, f15);
    const int eq = f18 == j->f20;                     /* c.eq: no V on NaN; f18 is never NaN here */
    uint8_t *v = q->vtx;
    s121_putf(v + 8, f19); s121_putf(v + 12, f0); s121_putf(v + 16, f2);
    s121_putf(v + 28, f12); s121_putf(v + 32, f13); s121_putf(v + 36, f15);
    s121_put32(v + 0, 0); s121_put32(v + 20, j->s5 & 0xFFFFu | (j->s5 & 0xFFFFu) << 16);
    uint32_t fcr = eq ? PSP_FCR31_C : 0u;
    if (!eq) {
        float m;
        OPS(2, f18, j->o92, m);
        if (m != m || !(m < 2147483648.0f) || m < -2147483648.0f) return 0;
        const int32_t i = (int32_t)m;
        if ((float)i != m) fcr |= (PSP_FE_I << 12) | (PSP_FE_I << 2);
        f12 = psp_bits_to_f32((uint32_t)i);
        a3 = (uint32_t)i; t0 = a3 << 8 | a3; a3 <<= 16; a3 = t0 | a3; a2 = a3 | 0xFF000000u;
        q->colour = 1;
    }
    s121_put32(v + 4, a2); s121_put32(v + 24, a2);
    q->f0 = f0; q->f2 = f2; q->f12 = f12; q->f13 = f13; q->f14 = f14; q->f15 = f15; q->f16 = f16; q->f17 = f17;
    q->f18 = f18; q->f19 = f19; q->a2 = a2; q->a3 = a3; q->t0 = t0; q->fcr = fcr;
    return 1;
}
#undef OPS
#undef LTS

static void s121_lane(void *ctx, unsigned lane) {
    s121_job *j = ctx;
    const uint32_t lo = (uint32_t)((uint64_t)j->n * lane / SHO_POOL_LANES);
    const uint32_t hi = (uint32_t)((uint64_t)j->n * (lane + 1u) / SHO_POOL_LANES);
    for (uint32_t k = lo; k < hi; k++) j->res[k].slow = !s121_particle(j, k, &j->res[k]);
}

/* ---- Claude 208: exact, state-free particle passes -----------------------
 * The same passes as s121_particle, with every COP1 operation done exactly
 * as psp_fadd/psp_fsub/psp_fmul/psp_fdiv/psp_fcmp/psp_f32_to_i32 compute it
 * under RN (the native runs only when SHO_FPU68_GUARD is clear: RN, I/U
 * enables off), FS taken from the FCR31 the call started with. No flags are
 * written: the game never reads FCSR (no cfc1 $31 in any batch), and O/Z/V
 * results would have trapped the original, which the guard does not exclude
 * but which the game never reaches (SPRITE121 slow=0 in every run). Pure:
 * safe on the worker thread. */
static inline float s208_op(int op, float a, float b, int fs) {
    const uint32_t ab = psp_f32_to_bits(a), bb = psp_f32_to_bits(b);
    const int an = (ab & 0x7F800000u) == 0x7F800000u && (ab & 0x007FFFFFu), bn = (bb & 0x7F800000u) == 0x7F800000u && (bb & 0x007FFFFFu);
    if (an || bn) return psp_bits_to_f32((an ? ab : bb) | 0x00400000u);
    if (op == 3 && !(bb & 0x7FFFFFFFu) && (ab & 0x7FFFFFFFu) && (ab & 0x7F800000u) != 0x7F800000u)
        return psp_bits_to_f32(((ab ^ bb) & 0x80000000u) | 0x7F800000u);
    const double x = a, y = b, e = op == 0 ? x + y : op == 1 ? x - y : op == 2 ? x * y : x / y;
    if (e != e) return psp_bits_to_f32(PSP_FPU_QNAN);
    const float r = (float)e;
    if (e - e != 0.0) return r;                                 /* an infinite operand */
    const uint32_t rb = psp_f32_to_bits(r);
    if ((rb & 0x7F800000u) == 0x7F800000u || (e < 0 ? -e : e) >= 0x1p128) return r;
    if (op >= 2 && !(rb & 0x7F800000u) && e != 0.0 && fs) return psp_bits_to_f32(rb & 0x80000000u);
    return r;
}
static inline uint32_t s208_trunc(float v) {                  /* psp_f32_to_i32(v, RZ) without flags */
    if (v != v) return 0x7FFFFFFFu;
    const float r = v < 0.0f ? -psp_floorf(-v) : psp_floorf(v);
    if (r >= 2147483648.0f) return 0x7FFFFFFFu;
    if (r < -2147483648.0f) return 0x80000000u;
    return (uint32_t)(int32_t)r;
}
#define OPX(op, a, b, dst) ((dst) = s208_op((op), (a), (b), j->fs))
/* Visibility only (the first seven operations): q gets vis and, for an
   invisible particle, every register the pass leaves. */
static void s208_vis(const s121_job *j, const uint8_t *p, s121_res *q) {
    float x, y, z;
    memcpy(&x, p, 4); memcpy(&y, p + 4, 4); memcpy(&z, p + 8, 4);
    float f12, f16, f17, f18, f19 = j->i264;
    OPX(0, j->i256, y, f16);
    OPX(2, j->i252, x, f12);
    OPX(2, j->i248, f16, f17);
    OPX(2, j->i244, z, f18);
    OPX(0, f12, f17, f12);
    OPX(0, f12, f18, f17);
    OPX(0, f17, f19, f17);
    q->vis = j->f22 < f17; q->colour = 0; q->slow = 0;
    q->f12 = f12; q->f13 = x; q->f14 = y; q->f15 = z; q->f16 = f16; q->f17 = f17; q->f18 = f18; q->f19 = f19; q->fcr = 0;
}
/* A whole pass, exact; always succeeds. */
static void s208_particle(const s121_job *j, const uint8_t *p, s121_res *q) {
    s208_vis(j, p, q);
    if (!q->vis) return;
    float f12, f13 = q->f13, f14 = q->f14, f15 = q->f15, f16 = q->f16, f17 = q->f17, f18, f19 = j->i260;
    uint32_t a2 = j->fp, a3 = 0, t0 = 0;
    f18 = j->f20;
    f12 = j->o96;
    if (f17 < f19) { OPX(1, f17, j->f22, f17); OPX(2, f17, j->f30, f18); OPX(2, j->f20, f18, f18); }
    if (f14 < f12) {
        OPX(3, f14, f12, f12); OPX(2, f18, f12, f18); f12 = j->cam8;
    } else {
        f17 = j->i240;
        if (!(f17 < f14)) f12 = j->cam8;
        else { f17 = j->o88; OPX(1, f17, f14, f14); OPX(3, f14, f12, f12); OPX(2, f18, f12, f18); f12 = j->cam8; }
    }
    float f0, f2;
    f14 = j->cam12;
    OPX(1, f13, f12, f12);
    f17 = j->cam16;
    OPX(1, f16, f14, f14);
    OPX(1, f15, f17, f15);
    OPX(1, f12, j->f28, f19);
    OPX(1, f14, j->f26, f0);
    OPX(1, f15, j->f24, f2);
    OPX(0, j->f26, f14, f13);
    OPX(0, j->f28, f12, f12);
    OPX(0, j->f24, f15, f15);
    const int eq = f18 == j->f20;
    uint8_t *v = q->vtx;
    s121_putf(v + 8, f19); s121_putf(v + 12, f0); s121_putf(v + 16, f2);
    s121_putf(v + 28, f12); s121_putf(v + 32, f13); s121_putf(v + 36, f15);
    s121_put32(v + 0, 0); s121_put32(v + 20, j->s5 & 0xFFFFu | (j->s5 & 0xFFFFu) << 16);
    uint32_t fcr = eq ? PSP_FCR31_C : 0u;
    if (!eq) {
        float m;
        OPX(2, f18, j->o92, m);
        const uint32_t i = s208_trunc(m);
        if (!(m != m) && (float)(int32_t)i != m) fcr |= (PSP_FE_I << 12) | (PSP_FE_I << 2);
        f12 = psp_bits_to_f32(i);
        a3 = i; t0 = a3 << 8 | a3; a3 <<= 16; a3 = t0 | a3; a2 = a3 | 0xFF000000u;
        q->colour = 1;
    }
    s121_put32(v + 4, a2); s121_put32(v + 24, a2);
    q->f0 = f0; q->f2 = f2; q->f12 = f12; q->f13 = f13; q->f14 = f14; q->f15 = f15; q->f16 = f16; q->f17 = f17;
    q->f18 = f18; q->f19 = f19; q->a2 = a2; q->a3 = a3; q->t0 = t0; q->fcr = fcr;
}
#undef OPX
/* defer208 producer: params = s121_job (src/res unused), in = 16-byte particle. */
static void s208_produce(const void *params, const uint8_t *in, uint8_t *out) {
    s121_res q; s208_particle((const s121_job *)params, in, &q); memcpy(out, q.vtx, 40);
}

/* The caller's side of the loop. */
static struct {
    int on;                            /* computed results apply to passes < n */
    uint32_t n;
    s121_job job;
    uint32_t base;
    uint64_t gen;
    uint32_t pend_at, pend_len;
    uint8_t pend[128u * 40u];
    int defer;                         /* Claude 208: deferred mode for this call */
} s121;
#include "defer208.h"
int sho_prim161_front_enabled(void);
/* Claude 208: deferred-mode bookkeeping of one call. */
static struct {
    sho_defer208_record *rec;          /* batch being filled, NULL: immediate */
    uint32_t floor;                    /* first particle after the last guest call */
    int32_t last_visible;              /* >= floor, or -1 */
    uint32_t vis_list[S121_MAX];       /* visible particles since floor, in order */
    uint32_t nvis;
} d121;
uint64_t sho_sprite208_stats[6];       /* calls, deferred records, immediate batches, visible, full passes on CPU0, materialize waits */

static void s121_flush(void) {
    if (!s121.pend_len) return;
    if (psp_mem_write_block(s121.pend_at, s121.pend, s121.pend_len)) {
        /* refused: the original word stores, in its order, for each pair */
        for (uint32_t o = 0; o < s121.pend_len; o += 40) {
            const uint32_t a = s121.pend_at + o; const uint8_t *v = s121.pend + o; uint32_t w; uint16_t h;
            static const uint8_t fw[6] = { 8, 12, 16, 28, 32, 36 };
            for (int i = 0; i < 6; i++) { memcpy(&w, v + fw[i], 4); psp_write32(a + fw[i], w); }
            static const uint8_t hw[4] = { 0, 2, 20, 22 };
            for (int i = 0; i < 4; i++) { memcpy(&h, v + hw[i], 2); psp_write16(a + hw[i], h); }
            memcpy(&w, v + 24, 4); psp_write32(a + 24, w); memcpy(&w, v + 4, 4); psp_write32(a + 4, w);
        }
    }
    s121.pend_len = 0;
}

static int s121_same(const struct frame *fr) {
    const s121_job *j = &s121.job;
    return FB(j->i256) == flw(fr, 256) && FB(j->i252) == flw(fr, 252) && FB(j->i248) == flw(fr, 248) &&
           FB(j->i244) == flw(fr, 244) && FB(j->i264) == flw(fr, 264) && FB(j->i260) == flw(fr, 260) &&
           FB(j->i240) == flw(fr, 240) &&
           FB(j->f20) == FB(F(20)) && FB(j->f22) == FB(F(22)) && FB(j->f24) == FB(F(24)) && FB(j->f26) == FB(F(26)) &&
           FB(j->f28) == FB(F(28)) && FB(j->f30) == FB(F(30)) && j->fp == R(FP) && j->s5 == R(S5) &&
           R(S2) == 0x08D8B578u &&
           FB(j->o88) == psp_read32(R(S4) + 88) && FB(j->o92) == psp_read32(R(S4) + 92) && FB(j->o96) == psp_read32(R(S4) + 96) &&
           FB(j->cam8) == psp_read32(R(S2) + 8) && FB(j->cam12) == psp_read32(R(S2) + 12) && FB(j->cam16) == psp_read32(R(S2) + 16) &&
           psp_mem_range_generation(s121.base, 16u * s121.n) == s121.gen;
}

static void s121_prepare(const struct frame *fr) {
    s121.on = 0; s121.pend_len = 0;
    sho_sprite121_stats[0]++;
    const uint32_t n = psp_read32(R(S4) + 80), base = R(S0);
    if (!sho_sprite121_on || n < sho_sprite121_min || n > S121_MAX) return;
    if ((psp_cpu.fcr31 & SHO_FPU68_GUARD) || !sho_fpu68_on || (psp_sched_stopping && psp_sched_stopping())) return;
    const uint32_t a = base & PSP_ADDR_MASK;
    if (a < PSP_RAM_BASE || a - PSP_RAM_BASE >= PSP_RAM_SIZE || 16u * n > PSP_RAM_SIZE - (a - PSP_RAM_BASE)) return;
    const uint64_t t0 = sho_pool_us();
    s121_job *j = &s121.job;
    j->src = psp_mem_read_ptr(base, 16u * n);
    if (!j->src) return;
    j->i256 = BF(flw(fr, 256)); j->i252 = BF(flw(fr, 252)); j->i248 = BF(flw(fr, 248)); j->i244 = BF(flw(fr, 244));
    j->i264 = BF(flw(fr, 264)); j->i260 = BF(flw(fr, 260)); j->i240 = BF(flw(fr, 240));
    j->f20 = F(20); j->f22 = F(22); j->f24 = F(24); j->f26 = F(26); j->f28 = F(28); j->f30 = F(30);
    j->fp = R(FP); j->s5 = R(S5);
    j->o88 = RD(R(S4) + 88); j->o92 = RD(R(S4) + 92); j->o96 = RD(R(S4) + 96);
    j->cam8 = RD(R(S2) + 8); j->cam12 = RD(R(S2) + 12); j->cam16 = RD(R(S2) + 16);
    j->n = n; j->res = s121_out;
    s121.base = base; s121.n = n; s121.gen = psp_mem_range_generation(base, 16u * n);
    j->fs = (psp_cpu.fcr31 & PSP_FCR31_FS) != 0;
    s121.defer = 0;
    if (sho_sprite121_defer && sho_defer208_on && sho_prim161_front_enabled()) {
        /* Claude 208: no lanes; visibility here, vertex bytes on the worker */
        sho_defer208_call_end(); sho_defer208_materialize_older(); sho_defer208_call_begin();
        s121.defer = 1; s121.on = 1; d121.rec = NULL; d121.floor = 0; d121.last_visible = -1; d121.nvis = 0;
        sho_sprite208_stats[0]++; sho_sprite121_stats[1]++; sho_sprite121_stats[2] += n;
        sho_sprite121_stats[6] += sho_pool_us() - t0;
        return;
    }
    const uint64_t t1 = sho_pool_us();
    sho_sprite121_stats[9] += sho_pool_run(SHO_POOL_SPRITE1, s121_lane, j);
    sho_sprite121_stats[6] += t1 - t0; sho_sprite121_stats[7] += sho_pool_us() - t1;
    s121.on = 1;
    sho_sprite121_stats[1]++; sho_sprite121_stats[2] += n;
}

/* A computed pass: its registers, bytes and count. Returns 1 when it reached
 * the 128th sprite (the caller then draws exactly as the original). */
static int s121_apply(const s121_res *q) {
    F(12) = q->f12; F(13) = q->f13; F(14) = q->f14; F(15) = q->f15; F(16) = q->f16; F(17) = q->f17; F(18) = q->f18; F(19) = q->f19;
    psp_cpu.fcr31 = (psp_cpu.fcr31 & ~(PSP_FCR31_C | PSP_FCR31_CAUSE)) | q->fcr;
    if (!q->vis) return 0;
    sho_sprite121_stats[3]++;
    F(0) = q->f0; F(2) = q->f2;
    R(A2) = q->a2;
    if (q->colour) { R(A3) = q->a3; R(T0) = q->t0; }
    if (!s121.pend_len) s121.pend_at = R(A1);
    memcpy(s121.pend + s121.pend_len, q->vtx, 40); s121.pend_len += 40;
    R(S1) += 1;
    const int c = R(S1) != R(S7);
    R(A1) += 40;
    return !c;
}

/* Claude 208: registers of a pass, applied as s121_apply does (no bytes). */
static void s208_apply_regs(const s121_res *q) {
    F(12) = q->f12; F(13) = q->f13; F(14) = q->f14; F(15) = q->f15; F(16) = q->f16; F(17) = q->f17; F(18) = q->f18; F(19) = q->f19;
    psp_cpu.fcr31 = (psp_cpu.fcr31 & ~(PSP_FCR31_C | PSP_FCR31_CAUSE)) | q->fcr;
    if (!q->vis) return;
    F(0) = q->f0; F(2) = q->f2; R(A2) = q->a2;
    if (q->colour) { R(A3) = q->a3; R(T0) = q->t0; }
}
/* The exact CPU state after pass `last` (vis result q_last): A3/T0 from the
   last coloured visible pass since the last guest call, F0/F2/A2 from the
   last visible one, F12..F19 and FCR C from `last` itself. */
static void s208_settle(uint32_t last, const s121_res *q_last) {
    s121_res q;
    for (uint32_t i = d121.nvis; i-- > 0;) {
        s208_particle(&s121.job, s121.job.src + 16u * d121.vis_list[i], &q); sho_sprite208_stats[4]++;
        if (q.colour) { R(A3) = q.a3; R(T0) = q.t0; break; }
    }
    if (d121.last_visible >= 0 && (uint32_t)d121.last_visible != last) {
        s208_particle(&s121.job, s121.job.src + 16u * (uint32_t)d121.last_visible, &q); sho_sprite208_stats[4]++;
        F(0) = q.f0; F(2) = q.f2; R(A2) = q.a2;
    }
    if (q_last->vis) {
        s208_particle(&s121.job, s121.job.src + 16u * last, &q); sho_sprite208_stats[4]++;
        const uint32_t a3 = R(A3), t0 = R(T0);
        s208_apply_regs(&q);
        if (!q.colour) { R(A3) = a3; R(T0) = t0; }
    } else s208_apply_regs(q_last);
}
/* Close the batch being filled: commit the record (or write the immediate
   bytes) before any guest call can capture or read it. */
static void s208_close(void) {
    if (d121.rec && sho_defer208_count(d121.rec) < SHO_DEFER208_MIN_ITEMS) {
        /* too small to tell its own bytes from GE commands written beside
           them (defer208.h): exact bytes now, written as before */
        const unsigned n = sho_defer208_count(d121.rec);
        s121.pend_at = R(A1) - 40u * n; s121.pend_len = 0;
        for (unsigned k = 0; k < n; k++) {
            s121_res f; s208_particle(&s121.job, sho_defer208_input(d121.rec, k), &f); sho_sprite208_stats[4]++;
            memcpy(s121.pend + s121.pend_len, f.vtx, 40); s121.pend_len += 40;
        }
        sho_defer208_cancel(d121.rec); d121.rec = NULL; sho_sprite208_stats[2]++;
    }
    if (d121.rec) { sho_defer208_commit(d121.rec); sho_sprite208_stats[1]++; d121.rec = NULL; }
    s121_flush();
}
/* One pass in deferred mode. Returns 1 when it reached the 128th sprite. */
static int s208_pass(void) {
    const uint32_t k = R(S3);const uint8_t *p = s121.job.src + 16u * k;
    s121_res q; s208_vis(&s121.job, p, &q);
    if (!q.vis) { s208_apply_regs(&q); return 0; }
    sho_sprite121_stats[3]++; sho_sprite208_stats[3]++;
    if (!d121.rec && !s121.pend_len) d121.rec = sho_defer208_begin(R(A1), s208_produce, &s121.job, sizeof s121.job);
    if (d121.rec) sho_defer208_add(d121.rec, p);
    else {                                          /* immediate: exact bytes now */
        s121_res f; s208_particle(&s121.job, p, &f); sho_sprite208_stats[4]++;
        if (!s121.pend_len) { s121.pend_at = R(A1); sho_sprite208_stats[2]++; }
        memcpy(s121.pend + s121.pend_len, f.vtx, 40); s121.pend_len += 40;
    }
    d121.vis_list[d121.nvis++] = k; d121.last_visible = (int32_t)k;
    R(S1) += 1;
    const int c = R(S1) != R(S7);
    R(A1) += 40;
    if (c) return 0;                                /* registers settle at the next call or exit */
    s208_settle(k, &q);
    return 1;
}

static void sprites_native(int fog) {
    struct frame fr;
    const uint32_t sp0 = R(29);
    R(29) = sp0 - 336u;
    fr.sp = R(29); fr.n = 84;
    fsync(&fr);                                     /* stale bytes the original never writes */
    R(A2) = psp_read32(R(A0) + 76);
    FSWC(268, F(20)); FSWC(272, F(22)); FSWC(276, F(24)); FSWC(280, F(26)); FSWC(284, F(28)); FSWC(288, F(30));
    FSW(292, R(S0)); FSW(296, R(S1)); FSW(300, R(S2)); FSW(304, R(S3)); FSW(308, R(S4)); FSW(312, R(S5));
    FSW(316, R(S6)); FSW(320, R(S7)); FSW(324, R(FP)); FSW(328, R(31));
    { const int c = R(A2) == 0; R(S4) = R(A0); if (c) goto done; }
    R(A0) = psp_read32(0x08CF8634u);
    R(A0) = psp_read32(R(A0) + 0);
    R(A2) = psp_read32(R(A0) + 4);
    R(A2) += 16;
    F(12) = RD(R(A2) + 32); F(13) = RD(R(A2) + 36); F(14) = RD(R(A2) + 48); F(15) = RD(R(A2) + 0); F(16) = RD(R(A2) + 4);
    F(14) = MUL(F(14), F(12), 0x088643A4u);
    F(17) = RD(R(A2) + 40); F(18) = RD(R(A2) + 52); F(19) = RD(R(A2) + 8); F(0) = RD(R(A2) + 16);
    F(18) = MUL(F(18), F(13), 0x088643B8u);
    F(2) = RD(R(A2) + 20); F(1) = RD(R(A2) + 24); F(3) = RD(R(A2) + 56);
    FSWC(252, F(12));
    F(14) = ADD(F(14), F(18), 0x088643CCu);
    F(12) = MUL(F(3), F(17), 0x088643D0u);
    FSWC(248, F(13));
    F(22) = RD(R(A0) + 128);
    FSWC(244, F(17));
    R(A0) = 0x3F000000u;
    F(12) = ADD(F(14), F(12), 0x088643E4u);
    F(13) = RD(R(S4) + 100);
    F(17) = BF(R(A0));
    F(17) = ADD(F(22), F(17), 0x088643F0u);
    F(28) = MUL(F(15), F(13), 0x088643F4u);
    F(12) = psp_fneg_cop1(F(12)); TRAP(0x088643F8u);
    FSWC(264, F(12));
    F(26) = MUL(F(16), F(13), 0x08864400u);
    FSWC(260, F(17));
    F(12) = BF(0);
    F(24) = MUL(F(19), F(13), 0x0886440Cu);
    FSWC(72, F(12));
    F(14) = MUL(F(0), F(13), 0x08864414u);
    FSWC(76, F(12));
    F(17) = MUL(F(2), F(13), 0x0886441Cu);
    FSWC(80, F(12));
    R(A2) = psp_read32(R(S4) + 56);
    R(A0) = psp_read32(R(A1) + 20);
    F(15) = RD(R(A2) + 68);
    F(28) = SUB(F(14), F(28), 0x08864430u);
    F(13) = MUL(F(1), F(13), 0x08864434u);
    R(S2) = 0xFF000000u;
    F(26) = SUB(F(17), F(26), 0x0886443Cu);
    FSWC(256, F(15));
    {
        const int c = R(A0) != 0;
        F(24) = SUB(F(13), F(24), 0x08864448u);     /* delay slot */
        if (c) {
            R(A0) = psp_read32(R(A0) + 56); R(A0) += 16; R(A0) += 48;
            F(13) = RD(R(A0) + 0); F(14) = RD(R(A0) + 4); R(A1) = FB(F(13)); F(15) = RD(R(A0) + 8); R(A0) = FB(F(14));
            FSW(72, R(A1)); R(A1) = FB(F(15)); FSW(76, R(A0)); FSW(80, R(A1));
        }
    }
    /* 0886448C: three 3-word records and seven floats, all f12 (= 0) */
    FSWC(192, F(12)); R(A0) = FB(F(12)); FSWC(196, F(12)); R(A1) = FB(F(12)); R(A2) = R(29) + 108; R(A3) = FB(F(12));
    FSWC(200, F(12)); FSW(108, R(A0)); FSW(112, R(A1)); FSW(116, R(A3));
    FSWC(204, F(12)); R(A0) = FB(F(12)); FSWC(208, F(12)); R(A1) = FB(F(12)); R(A2) = R(29) + 144; R(A3) = FB(F(12));
    FSWC(212, F(12)); FSW(144, R(A0)); FSW(148, R(A1)); FSW(152, R(A3));
    FSWC(216, F(12)); R(A0) = FB(F(12)); FSWC(220, F(12)); R(A1) = FB(F(12)); R(A2) = R(29) + 180; R(A3) = FB(F(12));
    FSWC(224, F(12)); FSW(180, R(A0)); FSW(184, R(A1)); FSW(188, R(A3));
    R(A0) = R(29) + 84; R(A1) = 3; R(A2) = 0; R(A3) = 8;
    GCALL(psp_func_0898B854, 0x08864518u, 0x08864514u);
    if (R(V0) != 0) {
        R(A0) = 5;
        GCALL(psp_func_0898BCC0, 0x08864528u, 0x08864524u);
        GCALL(psp_func_0898B93C, 0x08864530u, 0x0886452Cu);
    }
    /* fab42: the Im3D flush above set the field's texture and blend; the
     * sprites themselves go to the native mask (flash293.c), not the GE */
    if (fog) { extern void sho_flash293_fog_sprites(uint32_t f); sho_flash293_fog_sprites(R(S4)); goto done; }
    F(12) = RD(R(S4) + 92);
    F(12) = BF(psp_f32_to_i32(F(12), PSP_RM_RZ)); TRAP(0x08864534u);
    R(S1) = 0;
    R(S0) = psp_read32(R(S4) + 76);
    R(A0) = 0x1400;
    R(A1) = FB(F(12));
    R(A2) = R(A1) << 8; R(A2) |= R(A1); R(A1) <<= 16; R(FP) = R(A2) | R(A1);
    R(FP) |= R(S2);                                 /* delay slot */
    GCALL(psp_func_08982BC0, 0x08864560u, 0x0886455Cu);
    F(13) = RD(R(S4) + 88); F(12) = RD(R(S4) + 96); R(A2) = psp_read32(R(S4) + 80);
    F(12) = SUB(F(13), F(12), 0x0886456Cu);
    R(A0) = R(V0); R(S3) = 0; R(A1) = R(A0);
    R(A2) = SLT(R(S3), R(A2));
    FSWC(240, F(12));                               /* delay slot */
    if (!R(A2)) goto tail;
    F(20) = BF(0x3F800000u); R(S2) = 0x08D90000u; R(A2) = 0x40000000u; R(S6) = 0x12000000u;
    F(30) = BF(R(A2)); R(S5) = 0x8000u; R(S7) = 0x80u;
    R(S2) += (uint32_t)-19080; R(S6) += 414;
    s121_prepare(&fr);                              /* Claude 121 */
    const uint64_t t121 = sho_pool_us();
    int serial121 = 0;
    for (;;) {
        if (s121.on && s121.defer && R(S3) < s121.n) {
            if (s208_pass()) {
                s208_close();
                R(T0) = R(A0); R(A2) = R(S1) + R(S1); R(A0) = 6; R(A1) = R(S6); R(A3) = 0;
                GCALL(psp_func_08982E6C, 0x08864718u, 0x08864714u);
                R(S1) = 0; R(A0) = 0x1400;
                GCALL(psp_func_08982BC0, 0x08864724u, 0x08864720u);
                R(A0) = R(V0); R(A1) = R(A0);
                d121.floor = R(S3) + 1; d121.last_visible = -1; d121.nvis = 0;
                if (!s121_same(&fr)) { s121.on = 0; s121.defer = 0; sho_sprite121_stats[5]++; }
            } else if (R(S3) + 1 >= psp_read32(R(S4) + 80)) {
                /* the loop ends after this pass: exact registers now */
                s121_res q; s208_vis(&s121.job, s121.job.src + 16u * R(S3), &q);
                s208_settle(R(S3), &q);
            }
            goto next121;
        }
        if (s121.on && R(S3) < s121.n && !s121_out[R(S3)].slow) {
            if (s121_apply(&s121_out[R(S3)])) {
                s121_flush();
                R(T0) = R(A0); R(A2) = R(S1) + R(S1); R(A0) = 6; R(A1) = R(S6); R(A3) = 0;
                GCALL(psp_func_08982E6C, 0x08864718u, 0x08864714u);
                R(S1) = 0; R(A0) = 0x1400;
                GCALL(psp_func_08982BC0, 0x08864724u, 0x08864720u);
                R(A0) = R(V0); R(A1) = R(A0);
                if (!s121_same(&fr)) { s121.on = 0; sho_sprite121_stats[5]++; }
            }
            goto next121;
        }
        if (s121.on && R(S3) < s121.n) sho_sprite121_stats[4]++;
        if (s121.defer) { s208_close(); s121.defer = 0; }   /* Claude 208 */
        s121_flush();                               /* the original body follows */
        serial121 = 1;
        F(14) = RD(R(S0) + 4); F(16) = FLWC(256); F(13) = RD(R(S0) + 0);
        F(16) = ADD(F(16), F(14), 0x088645BCu);
        F(12) = FLWC(252); F(15) = RD(R(S0) + 8); F(17) = FLWC(248);
        F(12) = MUL(F(12), F(13), 0x088645CCu);
        F(18) = FLWC(244);
        F(17) = MUL(F(17), F(16), 0x088645D4u);
        F(19) = FLWC(264);
        F(18) = MUL(F(18), F(15), 0x088645DCu);
        F(12) = ADD(F(12), F(17), 0x088645E0u);
        F(17) = ADD(F(12), F(18), 0x088645E4u);
        F(17) = ADD(F(17), F(19), 0x088645E8u);
        CMP(12, F(22), F(17), 0x088645ECu);
        if (psp_fpu_cond()) {
            F(19) = FLWC(260); F(18) = F(20); R(A2) = R(FP);
            CMP(12, F(17), F(19), 0x08864608u);
            { const int c = psp_fpu_cond();
              F(12) = RD(R(S4) + 96);                   /* delay slot */
              if (c) { F(17) = SUB(F(17), F(22), 0x08864618u); F(18) = MUL(F(17), F(30), 0x0886461Cu); F(18) = MUL(F(20), F(18), 0x08864620u); } }
            CMP(12, F(14), F(12), 0x08864624u);
            if (psp_fpu_cond()) {
                F(12) = DIV(F(14), F(12), 0x08864634u);
                F(18) = MUL(F(18), F(12), 0x0886463Cu);   /* delay slot */
                F(12) = RD(R(S2) + 8);
            } else {
                F(17) = FLWC(240);
                CMP(12, F(17), F(14), 0x08864644u);
                if (!psp_fpu_cond()) {
                    F(12) = RD(R(S2) + 8);               /* bc1fl delay slot */
                } else {
                    F(17) = RD(R(S4) + 88);
                    F(14) = SUB(F(17), F(14), 0x08864658u);
                    F(12) = DIV(F(14), F(12), 0x0886465Cu);
                    F(18) = MUL(F(18), F(12), 0x08864660u);
                    F(12) = RD(R(S2) + 8);
                }
            }
            F(14) = RD(R(S2) + 12);
            F(12) = SUB(F(13), F(12), 0x0886466Cu);
            F(17) = RD(R(S2) + 16);
            F(14) = SUB(F(16), F(14), 0x08864674u);
            F(15) = SUB(F(15), F(17), 0x08864678u);
            F(19) = SUB(F(12), F(28), 0x0886467Cu);
            F(0) = SUB(F(14), F(26), 0x08864680u);
            F(2) = SUB(F(15), F(24), 0x08864684u);
            F(13) = ADD(F(26), F(14), 0x08864688u);
            F(12) = ADD(F(28), F(12), 0x0886468Cu);
            WR(R(A1) + 8, F(19)); WR(R(A1) + 12, F(0));
            F(15) = ADD(F(24), F(15), 0x08864698u);
            WR(R(A1) + 16, F(2));
            CMP(2, F(18), F(20), 0x088646A0u);
            WR(R(A1) + 28, F(12)); WR(R(A1) + 32, F(13)); WR(R(A1) + 36, F(15));
            psp_write16(R(A1) + 0, 0); psp_write16(R(A1) + 2, 0); psp_write16(R(A1) + 20, (uint16_t)R(S5));
            { const int c = psp_fpu_cond();
              psp_write16(R(A1) + 22, (uint16_t)R(S5)); /* delay slot */
              if (!c) {
                  F(12) = RD(R(S4) + 92);
                  F(12) = MUL(F(18), F(12), 0x088646C8u);
                  R(A2) = 0xFF000000u;
                  F(12) = BF(psp_f32_to_i32(F(12), PSP_RM_RZ)); TRAP(0x088646D0u);
                  R(A3) = FB(F(12));
                  R(T0) = R(A3) << 8; R(T0) |= R(A3); R(A3) <<= 16; R(A3) = R(T0) | R(A3); R(A2) = R(A3) | R(A2);
              } }
            psp_write32(R(A1) + 24, R(A2)); psp_write32(R(A1) + 4, R(A2));
            R(S1) += 1;
            { const int c = R(S1) != R(S7); R(A1) += 40;
              if (!c) {
                  R(T0) = R(A0); R(A2) = R(S1) + R(S1); R(A0) = 6; R(A1) = R(S6); R(A3) = 0;
                  GCALL(psp_func_08982E6C, 0x08864718u, 0x08864714u);
                  R(S1) = 0; R(A0) = 0x1400;
                  GCALL(psp_func_08982BC0, 0x08864724u, 0x08864720u);
                  R(A0) = R(V0); R(A1) = R(A0);
              } }
        }
        /* an original pass that reached the 128th sprite drew and took a
           buffer itself: the invariants are checked after it as well */
        if (serial121 && s121.on && R(S1) == 0 && !s121_same(&fr)) { s121.on = 0; sho_sprite121_stats[5]++; }
    next121:
        serial121 = 0;
        R(A2) = psp_read32(R(S4) + 80);
        R(S3) += 1;
        R(A2) = SLT(R(S3), R(A2));
        { const int c = R(A2) != 0; R(S0) += 16; if (!c) break; PROBE(0x088645B0u); }
    }
    if (s121.defer) { s208_close(); s121.defer = 0; }   /* Claude 208 */
    s121_flush();
    if (s121.on) sho_sprite121_stats[8] += sho_pool_us() - t121;
    s121.on = 0;
tail:
    if ((int32_t)R(S1) > 0) {
        R(T0) = R(A0); R(A1) = 0x12000000u; R(A2) = R(S1) + R(S1); R(A0) = 6; R(A3) = 0;
        R(A1) += 414;                                   /* delay slot */
        GCALL(psp_func_08982E6C, 0x08864764u, 0x08864760u);
    }
done:
    sho_defer208_call_end();                        /* Claude 208: after the tail draw */
    F(20) = FLWC(268); F(22) = FLWC(272); F(24) = FLWC(276); F(26) = FLWC(280); F(28) = FLWC(284); F(30) = FLWC(288);
    R(S0) = FLW(292); R(S1) = FLW(296); R(S2) = FLW(300); R(S3) = FLW(304); R(S4) = FLW(308); R(S5) = FLW(312);
    R(S6) = FLW(316); R(S7) = FLW(320); R(FP) = FLW(324); R(31) = FLW(328);
    R(29) = sp0;
}

void psp_func_0886432C(void) {
    { extern uint64_t sho_ptx_old_calls[16]; sho_ptx_old_calls[9]++; }   /* s1b: 0 while the cloud subsystem runs */
    DEBUG_PARTICLE_OMIT(1); /* Do not generate vertices for omitted sprites. */
    {   /* P5: flash293.c; fab42: the native mask draws the field's sprites itself */
        extern int sho_flash293_fog_mask_native(void); extern uint32_t sho_flash293_fog_sprites_on;
        if (sho_flash293_fog_mask_native()) {
            sprite_mask_skipped++;
            if (sho_flash293_fog_sprites_on) { sho_prof_fn = 0x0886432Cu; const uint64_t started = sho_pool_us(); sprites_native(1); fog_sprite_us += sho_pool_us() - started; }
            return;
        }
    }
    if (!sho_leaf_on) { sho_leaf_ref_0886432C(); return; }
    sho_prof_fn = 0x0886432Cu;
    PROBE(0x0886432Cu);
    sho_leaf_calls[3]++;
    const uint64_t started=sho_pool_us();
    sprites_native(0);
    sprite_entry_us[0]+=sho_pool_us()-started;
}

/* ---- 0886490C: object-attached particle sprites (Claude 01.05-c6) ---------
 * Like 0886432C, but first finds the first active object in the list at
 * 0x089EE8F4 (flag byte 238, next 232), transforms each particle into that
 * object's space for a radial fade, and converts the colour with the
 * unsigned float->int idiom. Same frame treatment as 0886432C (352 bytes,
 * real stack stores, reloads from the mirror, refresh after guest calls). */
void sho_leaf_ref_0886490C(void);

/* ---- Claude 122: 0886490C's sprite loop on three lanes -------------------
 * The same scheme as SPRITE121. A pass has three exits (depth test failed;
 * faded to nothing; drawn) and each leaves a different set of FPRs, so a lane
 * records which of F0..F7/F12..F19 the pass wrote (in pass order, so the last
 * write counts) and the caller copies exactly those; FPRs the pass did not
 * write keep the previous pass's values, as in the original. Extra
 * invariants: the active object's 4x3 matrix at S0+0..+56 and the object's
 * +112..+124. */
uint32_t sho_sprite122_on = 1;
uint32_t sho_sprite122_min = 64;
uint64_t sho_sprite122_stats[10];   /* as sho_sprite121_stats */
enum { S122_MAX = 4096 };
typedef struct {
    float f[20];                       /* F0..F19; only the ones in `mask` */
    uint32_t mask, a2, a3, fcr;
    uint8_t drawn, slow;
    uint8_t vtx[40];
} s122_res;
typedef struct {
    float i276, i272, i268, i264, i284, i280, i260, i256, i252;
    float f20, f22, f24, f26, f28, f30, o112, o116, o120, o124, cam8, cam12, cam16;
    float m[16];                       /* S0+0..+60 by word */
    uint32_t s6;
    const uint8_t *src;
    uint32_t n;
    s122_res *res;
} s122_job;
static s122_res s122_out[S122_MAX];

#define SF(n, v) do { F_[n] = (v); mask |= 1u << (n); } while (0)
#define OPX(op, a, b, n) do { float r_; if (!f121_op((op), (a), (b), &r_)) return 0; SF(n, r_); } while (0)
#define LT(a, b, c) do { const float a_ = (a), b_ = (b); if (a_ != a_ || b_ != b_) return 0; (c) = a_ < b_; } while (0)
#define LE(a, b, c) do { const float a_ = (a), b_ = (b); if (a_ != a_ || b_ != b_) return 0; (c) = a_ <= b_; } while (0)
/* cvt.w.s under RZ: the integer, or 0 when it would raise V */
#define CVT(v, w, fcr) do { const float v_ = (v); if (v_ != v_ || !(v_ < 2147483648.0f) || v_ < -2147483648.0f) return 0; \
    const int32_t i_ = (int32_t)v_; if ((float)i_ != v_) (fcr) |= (PSP_FE_I << 12) | (PSP_FE_I << 2); (w) = (uint32_t)i_; } while (0)

static int s122_particle(const s122_job *j, uint32_t k, s122_res *q) {
    const uint8_t *p = j->src + 16u * k;
    float F_[20], x, y, z;
    uint32_t mask = 0;
    int c;
    memcpy(&x, p, 4); memcpy(&y, p + 4, 4); memcpy(&z, p + 8, 4);
    q->drawn = 0; q->fcr = 0;
    SF(14, y); SF(16, j->i276); SF(13, x);
    OPX(0, F_[16], F_[14], 16);
    SF(12, j->i272); SF(15, z); SF(17, j->i268);
    OPX(2, F_[12], F_[13], 12);
    SF(18, j->i264);
    OPX(2, F_[17], F_[16], 17);
    SF(19, j->i284);
    OPX(2, F_[18], F_[15], 18);
    OPX(0, F_[12], F_[17], 12);
    OPX(0, F_[12], F_[18], 17);
    OPX(0, F_[17], F_[19], 17);
    LT(j->f28, F_[17], c);
    if (!c) goto out;                                  /* depth test failed: C clear */
    SF(12, j->m[12]); SF(18, j->m[13]);
    OPX(1, F_[13], F_[12], 12);
    SF(19, j->m[14]);
    OPX(1, F_[16], F_[18], 0);
    SF(2, j->m[8]); SF(1, j->m[9]);
    OPX(1, F_[15], F_[19], 19);
    SF(3, j->m[10]);
    OPX(2, F_[12], F_[2], 2);
    SF(4, j->m[0]);
    OPX(2, F_[0], F_[1], 1);
    SF(5, j->m[1]);
    OPX(2, F_[19], F_[3], 18);
    SF(6, j->m[4]);
    OPX(2, F_[12], F_[4], 4);
    OPX(2, F_[0], F_[5], 5);
    OPX(0, F_[2], F_[1], 2);
    OPX(2, F_[12], F_[6], 12);
    SF(1, j->m[2]);
    OPX(0, F_[2], F_[18], 18);
    SF(7, j->m[5]);
    OPX(0, F_[4], F_[5], 3);
    OPX(2, F_[19], F_[1], 1);
    OPX(2, F_[0], F_[7], 0);
    SF(2, j->m[6]);
    LT(F_[18], j->f20, c);
    OPX(2, F_[19], F_[2], 2);
    OPX(0, F_[12], F_[0], 0);
    OPX(0, F_[3], F_[1], 19);
    SF(12, j->o124);
    OPX(0, F_[0], F_[2], 0);
    if (c) SF(18, j->f20);
    else {
        int c2;
        SF(2, psp_bits_to_f32(0x3CF5C28Fu));
        OPX(0, F_[18], F_[2], 2);
        OPX(3, j->f22, F_[2], 2);
        SF(1, j->o112);
        OPX(3, F_[18], F_[1], 18);
        OPX(2, F_[19], F_[2], 19);
        OPX(2, F_[0], F_[2], 0);
        OPX(2, F_[19], F_[19], 19);
        OPX(2, F_[0], F_[0], 0);
        OPX(1, j->f22, F_[18], 18);
        SF(1, psp_bits_to_f32(0x3F000000u));
        OPX(0, F_[19], F_[0], 19);
        LE(F_[19], F_[1], c2);
        OPX(2, j->f22, F_[18], 18);
        if (c2) { OPX(2, F_[19], j->f26, 19); OPX(1, j->f22, F_[19], 19); OPX(2, F_[18], F_[19], 18); }
        else SF(18, j->f20);
    }
    SF(19, j->i280);
    LT(F_[17], F_[19], c);
    if (c) { OPX(1, F_[17], j->f28, 17); OPX(2, F_[17], j->f26, 17); OPX(2, F_[18], F_[17], 18); }
    LT(F_[14], F_[12], c);
    if (c) { OPX(3, F_[14], F_[12], 12); OPX(2, F_[18], F_[12], 18); }
    else {
        SF(17, j->i260);
        LT(F_[17], F_[14], c);
        if (c) { SF(17, j->o116); OPX(1, F_[17], F_[14], 14); OPX(3, F_[14], F_[12], 12); OPX(2, F_[18], F_[12], 18); }
    }
    LE(F_[18], j->f20, c);
    if (c) { q->fcr = PSP_FCR31_C; goto out; }        /* faded out: C set */
    {
        uint8_t *v = q->vtx;
        SF(12, j->cam8); SF(14, j->cam12);
        OPX(1, F_[13], F_[12], 12);
        SF(17, j->cam16);
        OPX(1, F_[16], F_[14], 14);
        SF(19, j->i256);
        OPX(1, F_[15], F_[17], 15);
        SF(0, j->i252);
        OPX(1, F_[12], F_[19], 2);
        OPX(1, F_[14], F_[0], 13);
        OPX(1, F_[15], j->f30, 1);
        OPX(0, F_[19], F_[12], 12);
        s121_putf(v + 8, F_[2]);
        OPX(0, F_[0], F_[14], 14);
        s121_putf(v + 12, F_[13]);
        OPX(0, j->f30, F_[15], 13);
        s121_putf(v + 16, F_[1]); s121_putf(v + 28, F_[12]); s121_putf(v + 32, F_[14]); s121_putf(v + 36, F_[13]);
        s121_put32(v + 0, 0); s121_put32(v + 20, (j->s6 & 0xFFFFu) | (j->s6 & 0xFFFFu) << 16);
        SF(13, j->o120);
        OPX(2, F_[18], F_[13], 13);
        LT(F_[13], j->f24, c);
        uint32_t a2, a3, w, fcr = c ? PSP_FCR31_C : 0u;
        if (c) { CVT(F_[13], w, fcr); SF(12, psp_bits_to_f32(w)); a2 = w; }
        else { OPX(1, F_[13], j->f24, 12); a2 = 0x80000000u; CVT(F_[12], w, fcr); SF(12, psp_bits_to_f32(w)); a3 = w; a2 = a3 + a2; }
        a3 = a2 << 8; a3 |= a2; a2 <<= 16; a2 = a3 | a2; a3 = 0xFF000000u; a2 |= a3;
        s121_put32(v + 4, a2); s121_put32(v + 24, a2);
        q->a2 = a2; q->a3 = a3; q->fcr = fcr; q->drawn = 1;
    }
out:
    q->mask = mask;
    for (int i = 0; i < 20; i++) if (mask & (1u << i)) q->f[i] = F_[i];
    return 1;
}
#undef SF
#undef OPX
#undef LT
#undef LE
#undef CVT

static void s122_lane(void *ctx, unsigned lane) {
    s122_job *j = ctx;
    const uint32_t lo = (uint32_t)((uint64_t)j->n * lane / SHO_POOL_LANES);
    const uint32_t hi = (uint32_t)((uint64_t)j->n * (lane + 1u) / SHO_POOL_LANES);
    for (uint32_t k = lo; k < hi; k++) j->res[k].slow = !s122_particle(j, k, &j->res[k]);
}

static struct {
    int on;
    uint32_t n, base, obj;
    uint64_t gen;
    s122_job job;
    uint32_t pend_at, pend_len;
    uint8_t pend[128u * 40u];
} s122;

static void s122_flush(void) {
    if (!s122.pend_len) return;
    /* the same block or word stores as SPRITE121 (the pair layout is the same) */
    const uint32_t at = s121.pend_at, len = s121.pend_len;
    uint8_t keep[sizeof s121.pend];
    memcpy(keep, s121.pend, len);
    s121.pend_at = s122.pend_at; s121.pend_len = s122.pend_len; memcpy(s121.pend, s122.pend, s122.pend_len);
    s121_flush();
    s121.pend_at = at; s121.pend_len = len; memcpy(s121.pend, keep, len);
    s122.pend_len = 0;
}

static const uint32_t s122_mat_words[12] = { 0, 1, 2, 4, 5, 6, 8, 9, 10, 12, 13, 14 };

static int s122_same(const struct frame *fr) {
    const s122_job *j = &s122.job;
    static const uint16_t fw[9] = { 276, 272, 268, 264, 284, 280, 260, 256, 252 };
    const float *fv[9] = { &j->i276, &j->i272, &j->i268, &j->i264, &j->i284, &j->i280, &j->i260, &j->i256, &j->i252 };
    for (int i = 0; i < 9; i++) if (FB(*fv[i]) != flw(fr, fw[i])) return 0;
    for (int i = 0; i < 12; i++) if (FB(j->m[s122_mat_words[i]]) != psp_read32(s122.obj + 4u * s122_mat_words[i])) return 0;
    return FB(j->f20) == FB(F(20)) && FB(j->f22) == FB(F(22)) && FB(j->f24) == FB(F(24)) && FB(j->f26) == FB(F(26)) &&
           FB(j->f28) == FB(F(28)) && FB(j->f30) == FB(F(30)) && j->s6 == R(S6) && R(S0) == s122.obj && R(S4) == 0x08D8B578u &&
           FB(j->o112) == psp_read32(R(S3) + 112) && FB(j->o116) == psp_read32(R(S3) + 116) &&
           FB(j->o120) == psp_read32(R(S3) + 120) && FB(j->o124) == psp_read32(R(S3) + 124) &&
           FB(j->cam8) == psp_read32(R(S4) + 8) && FB(j->cam12) == psp_read32(R(S4) + 12) && FB(j->cam16) == psp_read32(R(S4) + 16) &&
           psp_mem_range_generation(s122.base, 16u * s122.n) == s122.gen;
}

static void s122_prepare(const struct frame *fr) {
    s122.on = 0; s122.pend_len = 0;
    sho_sprite122_stats[0]++;
    const uint32_t n = psp_read32(R(S3) + 108), base = R(S1);
    if (!sho_sprite122_on || n < sho_sprite122_min || n > S122_MAX) return;
    if ((psp_cpu.fcr31 & SHO_FPU68_GUARD) || !sho_fpu68_on || (psp_sched_stopping && psp_sched_stopping())) return;
    const uint32_t a = base & PSP_ADDR_MASK;
    if (a < PSP_RAM_BASE || a - PSP_RAM_BASE >= PSP_RAM_SIZE || 16u * n > PSP_RAM_SIZE - (a - PSP_RAM_BASE)) return;
    const uint64_t t0 = sho_pool_us();
    s122_job *j = &s122.job;
    j->src = psp_mem_read_ptr(base, 16u * n);
    if (!j->src) return;
    j->i276 = BF(flw(fr, 276)); j->i272 = BF(flw(fr, 272)); j->i268 = BF(flw(fr, 268)); j->i264 = BF(flw(fr, 264));
    j->i284 = BF(flw(fr, 284)); j->i280 = BF(flw(fr, 280)); j->i260 = BF(flw(fr, 260)); j->i256 = BF(flw(fr, 256));
    j->i252 = BF(flw(fr, 252));
    j->f20 = F(20); j->f22 = F(22); j->f24 = F(24); j->f26 = F(26); j->f28 = F(28); j->f30 = F(30);
    j->s6 = R(S6);
    j->o112 = RD(R(S3) + 112); j->o116 = RD(R(S3) + 116); j->o120 = RD(R(S3) + 120); j->o124 = RD(R(S3) + 124);
    j->cam8 = RD(R(S4) + 8); j->cam12 = RD(R(S4) + 12); j->cam16 = RD(R(S4) + 16);
    for (int i = 0; i < 12; i++) j->m[s122_mat_words[i]] = RD(R(S0) + 4u * s122_mat_words[i]);
    j->n = n; j->res = s122_out;
    s122.base = base; s122.n = n; s122.obj = R(S0); s122.gen = psp_mem_range_generation(base, 16u * n);
    const uint64_t t1 = sho_pool_us();
    sho_sprite122_stats[9] += sho_pool_run(SHO_POOL_SPRITE2, s122_lane, j);
    sho_sprite122_stats[6] += t1 - t0; sho_sprite122_stats[7] += sho_pool_us() - t1;
    s122.on = 1;
    sho_sprite122_stats[1]++; sho_sprite122_stats[2] += n;
}

/* A computed pass. Returns 1 when it reached the 128th sprite. */
static int s122_apply(const s122_res *q) {
    for (uint32_t m = q->mask; m; m &= m - 1u) { const int i = __builtin_ctz(m); F(i) = q->f[i]; }
    psp_cpu.fcr31 = (psp_cpu.fcr31 & ~(PSP_FCR31_C | PSP_FCR31_CAUSE)) | q->fcr;
    if (!q->drawn) return 0;
    sho_sprite122_stats[3]++;
    R(A2) = q->a2; R(A3) = q->a3;
    if (!s122.pend_len) s122.pend_at = R(A1);
    memcpy(s122.pend + s122.pend_len, q->vtx, 40); s122.pend_len += 40;
    R(S2) += 1;
    const int c = R(S2) != R(FP);
    R(A1) += 40;
    return !c;
}

static void sprites2_native(void) {
    struct frame fr;
    const uint32_t sp0 = R(29);
    R(29) = sp0 - 352u;
    fr.sp = R(29); fr.n = 88;
    fsync(&fr);
    R(A2) = psp_read32(R(A0) + 104);
    FSWC(288, F(20)); FSWC(292, F(22)); FSWC(296, F(24)); FSWC(300, F(26)); FSWC(304, F(28)); FSWC(308, F(30));
    FSW(312, R(S0)); FSW(316, R(S1)); FSW(320, R(S2)); FSW(324, R(S3)); FSW(328, R(S4)); FSW(332, R(S5));
    FSW(336, R(S6)); FSW(340, R(S7)); FSW(344, R(FP)); FSW(348, R(31));
    { const int c = R(A2) != 0; R(S3) = R(A0); if (!c) goto done; }
    R(A0) = 0x089F0000u;
    R(S0) = psp_read32(0x089EE8F4u);
    if (R(S0) != 0) {
        R(A0) = psp_read8(R(S0) + 238);
        for (;;) {
            if (R(A0) != 0) break;                      /* found */
            R(S0) = psp_read32(R(S0) + 232);              /* beql delay slot */
            if (R(S0) != 0) { R(A0) = psp_read8(R(S0) + 238); PROBE(0x08864978u); continue; }   /* bnel delay slot */
            R(S0) = 0;
            break;
        }
    } else {
        R(S0) = 0;
    }
    { const int c = R(S0) == 0; R(A0) = 0x08D00000u; if (c) goto done; }
    R(A0) = psp_read32(0x08CF8634u);
    R(A0) = psp_read32(R(A0) + 0);
    R(A2) = psp_read32(R(A0) + 4);
    R(A2) += 16;
    F(12) = RD(R(A2) + 32); F(13) = RD(R(A2) + 36); F(14) = RD(R(A2) + 0); F(15) = RD(R(A2) + 4);
    F(16) = RD(R(A2) + 16); F(17) = RD(R(A2) + 20); F(18) = RD(R(A2) + 48); F(19) = RD(R(A2) + 40); F(0) = RD(R(A2) + 52);
    F(18) = MUL(F(18), F(12), 0x088649D0u);
    F(2) = RD(R(A2) + 8); F(1) = RD(R(A2) + 24);
    F(0) = MUL(F(0), F(13), 0x088649DCu);
    F(3) = RD(R(A2) + 56);
    FSWC(272, F(12)); FSWC(268, F(13));
    F(12) = MUL(F(3), F(19), 0x088649ECu);
    F(13) = ADD(F(18), F(0), 0x088649F0u);
    F(28) = RD(R(A0) + 128);
    FSWC(264, F(19));
    F(20) = BF(0);
    R(A0) = 0x3F000000u;
    F(19) = BF(R(A0));
    F(12) = ADD(F(13), F(12), 0x08864A08u);
    F(18) = RD(R(S3) + 128);
    F(19) = ADD(F(28), F(19), 0x08864A10u);
    R(S0) = psp_read32(R(S0) + 56);
    F(14) = MUL(F(14), F(18), 0x08864A18u);
    F(17) = MUL(F(17), F(18), 0x08864A1Cu);
    F(12) = psp_fneg_cop1(F(12)); TRAP(0x08864A20u);
    FSWC(284, F(12));
    F(13) = MUL(F(16), F(18), 0x08864A28u);
    F(12) = MUL(F(15), F(18), 0x08864A2Cu);
    FSWC(280, F(19)); FSWC(72, F(20));
    F(30) = MUL(F(2), F(18), 0x08864A38u);
    FSWC(76, F(20)); FSWC(80, F(20));
    F(13) = SUB(F(13), F(14), 0x08864A44u);
    R(A2) = psp_read32(R(S3) + 56);
    F(12) = SUB(F(17), F(12), 0x08864A4Cu);
    F(18) = MUL(F(1), F(18), 0x08864A50u);
    R(A0) = psp_read32(R(A1) + 20);
    F(15) = RD(R(A2) + 68);
    FSWC(256, F(13)); FSWC(252, F(12));
    R(S0) += 16;
    F(30) = SUB(F(18), F(30), 0x08864A68u);
    {
        const int c = R(A0) != 0;
        FSWC(276, F(15));                             /* delay slot */
        if (c) {
            R(A0) = psp_read32(R(A0) + 56); R(A0) += 16; R(A0) += 48;
            F(12) = RD(R(A0) + 0); F(13) = RD(R(A0) + 4); R(A1) = FB(F(12)); F(14) = RD(R(A0) + 8); R(A0) = FB(F(13));
            FSW(72, R(A1)); R(A1) = FB(F(14)); FSW(76, R(A0)); FSW(80, R(A1));
        }
    }
    FSWC(192, F(20)); R(A0) = FB(F(20)); FSWC(196, F(20)); R(A1) = FB(F(20)); R(A2) = R(29) + 108; R(A3) = FB(F(20));
    FSWC(200, F(20)); FSW(108, R(A0)); FSW(112, R(A1)); FSW(116, R(A3));
    FSWC(204, F(20)); R(A0) = FB(F(20)); FSWC(208, F(20)); R(A1) = FB(F(20)); R(A2) = R(29) + 144; R(A3) = FB(F(20));
    FSWC(212, F(20)); FSW(144, R(A0)); FSW(148, R(A1)); FSW(152, R(A3));
    FSWC(216, F(20)); R(A0) = FB(F(20)); FSWC(220, F(20)); R(A1) = FB(F(20)); R(A2) = R(29) + 180; R(A3) = FB(F(20));
    FSWC(224, F(20)); FSW(180, R(A0)); FSW(184, R(A1)); FSW(188, R(A3));
    R(A0) = R(29) + 84; R(A1) = 3; R(A2) = 0; R(A3) = 8;
    GCALL2(psp_func_0898B854, 0x08864B40u, 0x08864B3Cu);
    if (R(V0) != 0) {
        R(A0) = 5;
        GCALL2(psp_func_0898BCC0, 0x08864B50u, 0x08864B4Cu);
        GCALL2(psp_func_0898B93C, 0x08864B58u, 0x08864B54u);
    }
    R(S1) = psp_read32(R(S3) + 104);
    R(S2) = 0;
    R(A0) = 0x1400;
    GCALL2(psp_func_08982BC0, 0x08864B68u, 0x08864B64u);
    F(12) = RD(R(S3) + 116); F(13) = RD(R(S3) + 124); R(A2) = psp_read32(R(S3) + 108);
    F(12) = SUB(F(12), F(13), 0x08864B74u);
    R(A0) = R(V0); R(S5) = 0; R(A1) = R(A0);
    R(A2) = SLT(R(S5), R(A2));
    FSWC(260, F(12));                               /* delay slot */
    if (!R(A2)) goto tail;
    F(22) = BF(0x3F800000u); R(S4) = 0x08D90000u; F(26) = BF(0x40000000u); R(S7) = 0x12000000u;
    R(A2) = 0x4F000000u; R(S6) = 0x8000u; F(24) = BF(R(A2)); R(FP) = 0x80u;
    R(S4) += (uint32_t)-19080; R(S7) += 414;
    s122_prepare(&fr);                              /* Claude 122 */
    const uint64_t t122 = sho_pool_us();
    int serial122 = 0;
    for (;;) {
        if (s122.on && R(S5) < s122.n && !s122_out[R(S5)].slow) {
            if (s122_apply(&s122_out[R(S5)])) {
                s122_flush();
                R(T0) = R(A0); R(A2) = R(S2) + R(S2); R(A0) = 6; R(A1) = R(S7); R(A3) = 0;
                GCALL2(psp_func_08982E6C, 0x08864E40u, 0x08864E3Cu);
                R(S2) = 0; R(A0) = 0x1400;
                GCALL2(psp_func_08982BC0, 0x08864E4Cu, 0x08864E48u);
                R(A0) = R(V0); R(A1) = R(A0);
                if (!s122_same(&fr)) { s122.on = 0; sho_sprite122_stats[5]++; }
            }
            goto next;
        }
        if (s122.on && R(S5) < s122.n) sho_sprite122_stats[4]++;
        s122_flush();                               /* the original body follows */
        serial122 = 1;
        F(14) = RD(R(S1) + 4); F(16) = FLWC(276); F(13) = RD(R(S1) + 0);
        F(16) = ADD(F(16), F(14), 0x08864BCCu);
        F(12) = FLWC(272); F(15) = RD(R(S1) + 8); F(17) = FLWC(268);
        F(12) = MUL(F(12), F(13), 0x08864BDCu);
        F(18) = FLWC(264);
        F(17) = MUL(F(17), F(16), 0x08864BE4u);
        F(19) = FLWC(284);
        F(18) = MUL(F(18), F(15), 0x08864BECu);
        F(12) = ADD(F(12), F(17), 0x08864BF0u);
        F(17) = ADD(F(12), F(18), 0x08864BF4u);
        F(17) = ADD(F(17), F(19), 0x08864BF8u);
        CMP(12, F(28), F(17), 0x08864BFCu);
        if (!psp_fpu_cond()) goto next;
        F(12) = RD(R(S0) + 48); F(18) = RD(R(S0) + 52);
        F(12) = SUB(F(13), F(12), 0x08864C14u);
        F(19) = RD(R(S0) + 56);
        F(0) = SUB(F(16), F(18), 0x08864C1Cu);
        F(2) = RD(R(S0) + 32); F(1) = RD(R(S0) + 36);
        F(19) = SUB(F(15), F(19), 0x08864C28u);
        F(3) = RD(R(S0) + 40);
        F(2) = MUL(F(12), F(2), 0x08864C30u);
        F(4) = RD(R(S0) + 0);
        F(1) = MUL(F(0), F(1), 0x08864C38u);
        F(5) = RD(R(S0) + 4);
        F(18) = MUL(F(19), F(3), 0x08864C40u);
        F(6) = RD(R(S0) + 16);
        F(4) = MUL(F(12), F(4), 0x08864C48u);
        F(5) = MUL(F(0), F(5), 0x08864C4Cu);
        F(2) = ADD(F(2), F(1), 0x08864C50u);
        F(12) = MUL(F(12), F(6), 0x08864C54u);
        F(1) = RD(R(S0) + 8);
        F(18) = ADD(F(2), F(18), 0x08864C5Cu);
        F(7) = RD(R(S0) + 20);
        F(3) = ADD(F(4), F(5), 0x08864C64u);
        F(1) = MUL(F(19), F(1), 0x08864C68u);
        F(0) = MUL(F(0), F(7), 0x08864C6Cu);
        F(2) = RD(R(S0) + 24);
        CMP(12, F(18), F(20), 0x08864C74u);
        F(2) = MUL(F(19), F(2), 0x08864C78u);
        F(0) = ADD(F(12), F(0), 0x08864C7Cu);
        F(19) = ADD(F(3), F(1), 0x08864C80u);
        F(12) = RD(R(S3) + 124);
        {
            const int c = psp_fpu_cond();
            F(0) = ADD(F(0), F(2), 0x08864C8Cu);      /* delay slot */
            if (c) {
                F(18) = F(20);                            /* beq delay slot */
            } else {
                R(A2) = 0x3CF5C28Fu;
                F(2) = BF(R(A2));
                F(2) = ADD(F(18), F(2), 0x08864CA4u);
                F(2) = DIV(F(22), F(2), 0x08864CA8u);
                F(1) = RD(R(S3) + 112);
                R(A2) = 0x3F000000u;
                F(18) = DIV(F(18), F(1), 0x08864CB4u);
                F(19) = MUL(F(19), F(2), 0x08864CB8u);
                F(0) = MUL(F(0), F(2), 0x08864CBCu);
                F(19) = MUL(F(19), F(19), 0x08864CC0u);
                F(0) = MUL(F(0), F(0), 0x08864CC4u);
                F(18) = SUB(F(22), F(18), 0x08864CC8u);
                F(1) = BF(R(A2));
                F(19) = ADD(F(19), F(0), 0x08864CD0u);
                CMP(14, F(19), F(1), 0x08864CD4u);
                const int c2 = psp_fpu_cond();
                F(18) = MUL(F(22), F(18), 0x08864CE0u);   /* delay slot */
                if (c2) {
                    F(19) = MUL(F(19), F(26), 0x08864CECu);
                    F(19) = SUB(F(22), F(19), 0x08864CF0u);
                    F(18) = MUL(F(18), F(19), 0x08864CF4u);
                } else {
                    F(18) = F(20);                        /* beq delay slot */
                }
            }
        }
        F(19) = FLWC(280);
        CMP(12, F(17), F(19), 0x08864CFCu);
        if (psp_fpu_cond()) {
            F(17) = SUB(F(17), F(28), 0x08864D0Cu);
            F(17) = MUL(F(17), F(26), 0x08864D10u);
            F(18) = MUL(F(18), F(17), 0x08864D14u);
        }
        CMP(12, F(14), F(12), 0x08864D18u);
        if (psp_fpu_cond()) {
            F(12) = DIV(F(14), F(12), 0x08864D28u);
            F(18) = MUL(F(18), F(12), 0x08864D30u);     /* delay slot */
        } else {
            F(17) = FLWC(260);
            CMP(12, F(17), F(14), 0x08864D38u);
            if (psp_fpu_cond()) {
                F(17) = RD(R(S3) + 116);
                F(14) = SUB(F(17), F(14), 0x08864D4Cu);
                F(12) = DIV(F(14), F(12), 0x08864D50u);
                F(18) = MUL(F(18), F(12), 0x08864D54u);
            }
        }
        CMP(14, F(18), F(20), 0x08864D58u);
        if (psp_fpu_cond()) goto next;
        F(12) = RD(R(S4) + 8); F(14) = RD(R(S4) + 12);
        F(12) = SUB(F(13), F(12), 0x08864D70u);
        F(17) = RD(R(S4) + 16);
        F(14) = SUB(F(16), F(14), 0x08864D78u);
        F(19) = FLWC(256);
        F(15) = SUB(F(15), F(17), 0x08864D80u);
        F(0) = FLWC(252);
        F(2) = SUB(F(12), F(19), 0x08864D88u);
        F(13) = SUB(F(14), F(0), 0x08864D8Cu);
        F(1) = SUB(F(15), F(30), 0x08864D90u);
        F(12) = ADD(F(19), F(12), 0x08864D94u);
        WR(R(A1) + 8, F(2));
        F(14) = ADD(F(0), F(14), 0x08864D9Cu);
        WR(R(A1) + 12, F(13));
        F(13) = ADD(F(30), F(15), 0x08864DA4u);
        WR(R(A1) + 16, F(1)); WR(R(A1) + 28, F(12)); WR(R(A1) + 32, F(14)); WR(R(A1) + 36, F(13));
        psp_write16(R(A1) + 0, 0); psp_write16(R(A1) + 2, 0);
        psp_write16(R(A1) + 20, (uint16_t)R(S6)); psp_write16(R(A1) + 22, (uint16_t)R(S6));
        F(13) = RD(R(S3) + 120);
        F(13) = MUL(F(18), F(13), 0x08864DCCu);
        CMP(12, F(13), F(24), 0x08864DD0u);
        if (psp_fpu_cond()) {
            F(12) = BF(psp_f32_to_i32(F(13), PSP_RM_RZ)); TRAP(0x08864DE0u);
            R(A2) = FB(F(12));                            /* beq delay slot */
        } else {
            F(12) = SUB(F(13), F(24), 0x08864DDCu);       /* bc1fl delay slot */
            R(A2) = 0x80000000u;
            F(12) = BF(psp_f32_to_i32(F(12), PSP_RM_RZ)); TRAP(0x08864DF0u);
            R(A3) = FB(F(12));
            R(A2) = R(A3) + R(A2);
        }
        R(A3) = R(A2) << 8; R(A3) |= R(A2); R(A2) <<= 16; R(A2) = R(A3) | R(A2);
        R(A3) = 0xFF000000u; R(A2) |= R(A3);
        psp_write32(R(A1) + 24, R(A2)); psp_write32(R(A1) + 4, R(A2));
        R(S2) += 1;
        { const int c = R(S2) != R(FP); R(A1) += 40;
          if (!c) {
              R(T0) = R(A0); R(A2) = R(S2) + R(S2); R(A0) = 6; R(A1) = R(S7); R(A3) = 0;
              GCALL2(psp_func_08982E6C, 0x08864E40u, 0x08864E3Cu);
              R(S2) = 0; R(A0) = 0x1400;
              GCALL2(psp_func_08982BC0, 0x08864E4Cu, 0x08864E48u);
              R(A0) = R(V0); R(A1) = R(A0);
          } }
    next:
        /* an original pass that reached the 128th sprite drew and took a
           buffer itself: the invariants are checked after it as well */
        if (serial122 && s122.on && R(S2) == 0 && !s122_same(&fr)) { s122.on = 0; sho_sprite122_stats[5]++; }
        serial122 = 0;
        R(A2) = psp_read32(R(S3) + 108);
        R(S5) += 1;
        R(A2) = SLT(R(S5), R(A2));
        { const int c = R(A2) != 0; R(S1) += 16; if (!c) break; PROBE(0x08864BC0u); }
    }
    s122_flush();
    if (s122.on) sho_sprite122_stats[8] += sho_pool_us() - t122;
    s122.on = 0;
tail:
    if ((int32_t)R(S2) > 0) {
        R(T0) = R(A0); R(A1) = 0x12000000u; R(A2) = R(S2) + R(S2); R(A0) = 6; R(A3) = 0;
        R(A1) += 414;                                   /* delay slot */
        GCALL2(psp_func_08982E6C, 0x08864E8Cu, 0x08864E88u);
    }
done:
    F(20) = FLWC(288); F(22) = FLWC(292); F(24) = FLWC(296); F(26) = FLWC(300); F(28) = FLWC(304); F(30) = FLWC(308);
    R(S0) = FLW(312); R(S1) = FLW(316); R(S2) = FLW(320); R(S3) = FLW(324); R(S4) = FLW(328); R(S5) = FLW(332);
    R(S6) = FLW(336); R(S7) = FLW(340); R(FP) = FLW(344); R(31) = FLW(348);
    R(29) = sp0;
}

void psp_func_0886490C(void) {
    { extern uint64_t sho_ptx_old_calls[16]; sho_ptx_old_calls[10]++; }   /* s1b: 0 while the cloud subsystem runs */
#ifdef SHO_GAME_NATIVE
    sho_game_lit_calls++;
#endif
#ifdef SHO_PARTICLES_NATIVE_AB
    sho_particles_lit_calls++;
#endif
    DEBUG_PARTICLE_OMIT(2);
    if (!sho_leaf_on) { sho_leaf_ref_0886490C(); return; }
    sho_prof_fn = 0x0886490Cu;
    PROBE(0x0886490Cu);
    sho_leaf_calls[4]++;
    const uint64_t started=sho_pool_us();
#ifdef SHO_NATIVE_LIT_PARTICLES
    extern void sho_emit_object_relative_faded_particle_sprites(void);
#ifdef SHO_PARTICLES_NATIVE_AB
    if(sho_particles_native_variant==0) sprites2_native();
    else
#endif
    sho_emit_object_relative_faded_particle_sprites();
#else
    sprites2_native();
#endif
    sprite_entry_us[1]+=sho_pool_us()-started;
}
void sho_sprite_report(unsigned long long frame){
#if SHO_NGX_DEBUG_FAST
    fprintf(stderr,"PERF NGX_PRODUCER frame=%llu particle_updates_omitted=%llu sprite_calls_omitted=%llu attached_calls_omitted=%llu warm_native_only=1 movie_fallback=1\n",frame,
        (unsigned long long)debug_particle_omitted[0],(unsigned long long)debug_particle_omitted[1],(unsigned long long)debug_particle_omitted[2]);
#endif
    static uint64_t previous[2][10],previous_entry[2];
    const uint64_t *stats[2]={sho_sprite121_stats,sho_sprite122_stats};
    for(unsigned site=0;site<2;site++){
        uint64_t d[10];for(unsigned k=0;k<10;k++){d[k]=stats[site][k]-previous[site][k];previous[site][k]=stats[site][k];}
        fprintf(stderr,"PERF SPRITE_KERNEL frame=%llu site=%u calls=%llu parallel=%llu particles=%llu visible=%llu slow=%llu invalidated=%llu prepare_us=%llu pool_us=%llu replay_us=%llu workers=%llu entry_us=%llu native_float=1 exceptional_double_fallback=1 nested_wall=1\n",frame,site,
        (unsigned long long)d[0],(unsigned long long)d[1],(unsigned long long)d[2],(unsigned long long)d[3],(unsigned long long)d[4],(unsigned long long)d[5],
        (unsigned long long)d[6],(unsigned long long)d[7],(unsigned long long)d[8],(unsigned long long)d[9],(unsigned long long)(sprite_entry_us[site]-previous_entry[site]));
        previous_entry[site]=sprite_entry_us[site];
    }
    {   /* P5; fab42: native sprites (fields, sprites, particles) and their game-thread time */
        extern uint64_t sho_flash293_spr_stats[3];
        fprintf(stderr,"PERF FOG_SPRITES frame=%llu mask_calls_skipped=%llu native_fields=%llu native_sprites=%llu native_particles=%llu native_us=%llu\n",frame,(unsigned long long)sprite_mask_skipped,
                (unsigned long long)sho_flash293_spr_stats[0],(unsigned long long)sho_flash293_spr_stats[1],(unsigned long long)sho_flash293_spr_stats[2],(unsigned long long)fog_sprite_us);
    }
}

/* Called with each PERF report (profiler.c): native leaf calls per report. */
void sho_log_report(unsigned long long frame) __attribute__((weak));   /* log126.c */
void sho_leaf_report(unsigned long long frame) {
    if (sho_log_report) sho_log_report(frame);
    sho_pool_report(frame);
    static uint32_t last[5];
    fprintf(stderr, "PERF CLAUDE LEAF frame=%llu mode=%u floor=%u noise=%u field=%u sprites=%u sprites2=%u\n", frame, sho_leaf_on,
            sho_leaf_calls[0] - last[0], sho_leaf_calls[1] - last[1], sho_leaf_calls[2] - last[2], sho_leaf_calls[3] - last[3], sho_leaf_calls[4] - last[4]);
    for (int i = 0; i < 5; i++) last[i] = sho_leaf_calls[i];
    /* Claude 120: the particle loop on three lanes since the last report. */
    static uint64_t prev[9];
    uint64_t d[9];
    for (int i = 0; i < 9; i++) { d[i] = sho_field120_stats[i] - prev[i]; prev[i] = sho_field120_stats[i]; }
    const double par = d[1] ? (double)d[1] : 1.0;
    fprintf(stderr, "PERF FIELD120 frame=%llu on=%u calls=%llu parallel=%llu particles=%llu slow=%llu worker_lanes=%llu"
            " core_masks=%x/%x/%x per_parallel_us prepare=%.1f lanes=%.1f commit=%.1f\n", frame, sho_field120_on,
            (unsigned long long)d[0], (unsigned long long)d[1], (unsigned long long)d[2], (unsigned long long)d[3],
            (unsigned long long)d[7], sho_pool_core_masks[0], sho_pool_core_masks[1], sho_pool_core_masks[2], d[4] / par, d[5] / par, d[6] / par);
    /* Claude 121: the sprite loop on three lanes since the last report. */
    static uint64_t prev121[10];
    uint64_t e[10];
    for (int i = 0; i < 10; i++) { e[i] = sho_sprite121_stats[i] - prev121[i]; prev121[i] = sho_sprite121_stats[i]; }
    const double p121 = e[1] ? (double)e[1] : 1.0;
    fprintf(stderr, "PERF SPRITE121 frame=%llu on=%u calls=%llu parallel=%llu particles=%llu visible=%llu slow=%llu declined_after_call=%llu"
            " worker_lanes=%llu per_parallel_us prepare=%.1f lanes=%.1f loop=%.1f\n", frame, sho_sprite121_on,
            (unsigned long long)e[0], (unsigned long long)e[1], (unsigned long long)e[2], (unsigned long long)e[3],
            (unsigned long long)e[4], (unsigned long long)e[5], (unsigned long long)e[9], e[6] / p121, e[7] / p121, e[8] / p121);
    {   /* Claude 208 */
        static uint64_t prev208[6]; uint64_t d[6];
        for (int i = 0; i < 6; i++) { d[i] = sho_sprite208_stats[i] - prev208[i]; prev208[i] = sho_sprite208_stats[i]; }
        fprintf(stderr, "PERF SPRITE208 frame=%llu calls=%llu records=%llu immediate_batches=%llu visible=%llu cpu0_full_passes=%llu\n", frame,
                (unsigned long long)d[0], (unsigned long long)d[1], (unsigned long long)d[2], (unsigned long long)d[3], (unsigned long long)d[4]);
        sho_defer208_report(frame);
    }
    static uint64_t prev122[10];
    uint64_t g[10];
    for (int i = 0; i < 10; i++) { g[i] = sho_sprite122_stats[i] - prev122[i]; prev122[i] = sho_sprite122_stats[i]; }
    const double p122 = g[1] ? (double)g[1] : 1.0;
    fprintf(stderr, "PERF SPRITE122 frame=%llu on=%u calls=%llu parallel=%llu particles=%llu drawn=%llu slow=%llu declined_after_call=%llu"
            " worker_lanes=%llu per_parallel_us prepare=%.1f lanes=%.1f loop=%.1f\n", frame, sho_sprite122_on,
            (unsigned long long)g[0], (unsigned long long)g[1], (unsigned long long)g[2], (unsigned long long)g[3],
            (unsigned long long)g[4], (unsigned long long)g[5], (unsigned long long)g[9], g[6] / p122, g[7] / p122, g[8] / p122);
}

void sho_particle_report(uint64_t frame){
#if defined(__ARM_NEON) || defined(SHO_PARTICLE_VECTOR_TEST)
 static uint64_t previous_calls,previous_checks,previous_compute,previous_check,previous_commit,previous_commits;
 fprintf(stderr,"PERF PARTICLE_KERNEL frame=%llu calls=%llu checks=%llu compute_us=%llu check_us=%llu commit_us=%llu commits=%llu staged=1 full_checker_retained=1\n",
  (unsigned long long)frame,(unsigned long long)(sho_field90_stats[0]-previous_calls),
  (unsigned long long)(sho_field90_stats[3]-previous_checks),(unsigned long long)(particle_compute_us-previous_compute),
  (unsigned long long)(particle_check_us-previous_check),(unsigned long long)(particle_commit_us-previous_commit),
  (unsigned long long)(particle_commits-previous_commits));
 previous_calls=sho_field90_stats[0];previous_checks=sho_field90_stats[3];previous_compute=particle_compute_us;
 previous_check=particle_check_us;previous_commit=particle_commit_us;previous_commits=particle_commits;
#else
 (void)frame;
#endif
}
