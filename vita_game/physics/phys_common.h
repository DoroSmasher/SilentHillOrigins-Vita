/* Fable PX (2026-11-01): common ground for the game's physics engine as Vita C
 * (the subtree of 0889DD80; vita_game/physics/README.md).
 *
 * A ported function is plain C on native data: guest structures are reached
 * through host pointers, vectors are float locals, calls between ported
 * functions are C calls with C arguments. The arithmetic is the PSP's, lane by
 * lane (the rules of repo/src/vfpu.c and recomp_rt.h), because the physics is
 * chaotic: one flipped low bit becomes a different contact a few frames on,
 * and the shadow proof (tests/phys_shadow_lockstep.py) compares memory bit for
 * bit. That costs nothing measurable; the guest overheads (checked accessors,
 * register file in memory, helper calls per instruction, ABI) are what go.
 *
 * Entry points: PHYS_ENTRY(0899B8F4) { ... } defines the guest-ABI entry of
 * that address (psp_func_0899B8F4 on the Vita, phys_native_0899B8F4 in shadow
 * builds, where the transform wraps it). build.py and the shadow transform find
 * the ported addresses by scanning the physics sources for PHYS_ENTRY(. */
#ifndef PHYS_COMMON_H
#define PHYS_COMMON_H
/* street-fix switches of the physics group: 0 restores the path before the fix.
 * Two more live in their own files: SHO_FIX_PHYS_PART_MATRIX (g2_s_motion.c),
 * SHO_FIX_PHYS_DIRECT_CALLS (g2_q_pairs.c).
 *  PAGE_DELTA     one table lookup and one check per guest word (phys_fast_word)
 *  FAST_CONST     PHYS_FAST() is the constant 1; physfast.txt and physcheck.txt
 *                 are not read. SHO_PHYS_DIAG 1 brings both back (diagnostic
 *                 build: set it here, this header rebuilds only the physics)
 *  PRIVATE_MARKS  a source file with PHYS_TU_PRIVATE stamps no writes
 *  STAGES         stage timers and counters on the PERF PHYS line */
#define SHO_FIX_PHYS_PAGE_DELTA 1
#define SHO_FIX_PHYS_FAST_CONST 1
#define SHO_FIX_PHYS_PRIVATE_MARKS 1
#define SHO_FIX_PHYS_STAGES 1
#ifndef SHO_PHYS_DIAG
#define SHO_PHYS_DIAG 0
#endif
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/vfpu.h>
#include <psprecomp/recomp_rt.h>
#include <psprecomp/dispatch.h>
#include <stdint.h>
#include <string.h>
/* Not vita_game/mem_inline.h: it predates 00.39 and reads the module image
 * (.data/.bss, e.g. the engine pools near 08D8xxxx) from psp_mem.ram instead of
 * g_module -- zeros on the device (fab22/fab22b boot fault). phys_map/psp_read*
 * are the runtime's, which know the module mapping. */

#ifdef PHYS_SHADOW
#define PHYS_ENTRY(addr) void phys_native_##addr(void)
#else
#define PHYS_ENTRY(addr) void psp_func_##addr(void)
#endif
/* A guest-ABI entry of another address, ported or not (it resolves to the
 * native entry when one exists). */
#define PHYS_GUEST(addr) psp_func_##addr
void psp_unimplemented(uint32_t at, const char *what);

/* ---- registers of the guest ABI (EABI: a0-a3, t0-t3; f12-f19) ------------- */
#define PR(n) psp_cpu.r[n]
#define PA0 psp_cpu.r[4]
#define PA1 psp_cpu.r[5]
#define PA2 psp_cpu.r[6]
#define PA3 psp_cpu.r[7]
#define PT0 psp_cpu.r[8]
#define PT1 psp_cpu.r[9]
#define PT2 psp_cpu.r[10]
#define PT3 psp_cpu.r[11]
#define PV0 psp_cpu.r[2]
#define PV1 psp_cpu.r[3]
#define PSP_ psp_cpu.r[29]
#define PF(n) psp_cpu.f[n]

/* ---- guest memory -------------------------------------------------------
 * Map a structure once (phys_map), then read and write through the pointer.
 * After writes through a pointer, phys_dirty(addr, bytes) once (the texture
 * and vertex caches key on write stamps). phys_map returns NULL for unmapped
 * or straddling spans: take the guest path (call the reference) or fail
 * loudly with psp_unimplemented, never guess. */
/* ---- fab54 physf: the Vita path (physfast.txt, default on) ---------------
 * PHYS_FAST() is true when the physics runs as plain Vita C: float
 * arithmetic is the Vita's own (VFP, IEEE single, round to nearest), with no
 * PSP rounding/denormal/NaN emulation, and guest memory is reached through a
 * table of host pointers per 4 KB page instead of the runtime's checked
 * accessors. physfast.txt "0" (or a desktop / shadow build) keeps the
 * PSP-exact path that the shadow proof checks bit for bit. phys_fast.c owns
 * the switch, the page table, the PERF PHYS timer and the physcheck mode. */
#if defined(__vita__) && !defined(PHYS_SHADOW)
#define PHYS_FAST_BUILD 1
#if SHO_FIX_PHYS_FAST_CONST && !SHO_PHYS_DIAG
/* The exact arithmetic and its checks are compiled out of the physics. Maps
 * that fail still reach the runtime's accessors and physics_reference_X. */
#define PHYS_FAST_FIXED 1
#define PHYS_FAST() 1
#else
#define PHYS_FAST_FIXED 0
extern uint8_t phys_fast_on;
#define PHYS_FAST() __builtin_expect(phys_fast_on, 1)
#endif
#if SHO_FIX_PHYS_PAGE_DELTA
/* Per 4 KB page of 08000000..0A000000 the value that turns an offset from
 * 08000000 into a host address, 0 when the page takes the runtime's path.
 * phys_fast.c fills the whole table before the first use and again when the
 * module region changes. An entry is nonzero only when the NEXT page continues
 * the same host block, which is the guarantee behind the short path: any span
 * of up to 4096 bytes that starts in such a page is plain memory, aligned or
 * not. No caller has to promise alignment, and the pages that lose out (the
 * last ones before a change of backing) simply go through the runtime. */
extern uintptr_t phys_page_delta[0x2000];
void *phys_fast_span(uint32_t addr, uint32_t n);   /* any length; NULL when not one block */
uint32_t phys_r32_cold(uint32_t a);
float phys_rf_cold(uint32_t a);
uint16_t phys_r16_cold(uint32_t a);
uint8_t phys_r8_cold(uint32_t a);
#else
#define phys_r32_cold psp_read32
#define phys_rf_cold psp_read_f32
#define phys_r16_cold psp_read16
#define phys_r8_cold psp_read8
/* host base of each 4 KB page of 08000000..0A000000: NULL not looked up yet,
 * (uint8_t *)1 not one plain backing (the page holds the module image's
 * edge, or is unmapped); filled by phys_page_fill, cleared when the module
 * region changes. Writes stay marked (psp_mem_mark_write): the texture and
 * vertex caches key on write stamps. */
extern uint8_t *phys_page[0x2000];
uint8_t *phys_page_fill(uint32_t idx);
#endif
/* the physics step (g2_run_three_updates), timed and checked by phys_fast.c */
void phys_fast_run(uint32_t sim, float dt, void (*body)(uint32_t, float));
#if PHYS_FAST_FIXED
#define PHYS_CHECK_NOTE(m, v) ((void)0)
#else
/* physcheck: the bodies the integrator moved (pose M, velocity V) */
extern uint8_t phys_check_rec;
void phys_check_note(uint32_t m, uint32_t v);
#define PHYS_CHECK_NOTE(m, v) do { if (__builtin_expect(phys_check_rec, 0)) phys_check_note((m), (v)); } while (0)
#endif
#if SHO_FIX_PHYS_PAGE_DELTA
/* Host pointer of a word (1 to 4 bytes) at addr, NULL for the runtime's path.
 * The cache mirrors (addr above 0x40000000) are not unmasked here: the physics
 * does not use them and the misses below handle them correctly. */
static inline __attribute__((always_inline)) void *phys_fast_word(uint32_t addr) {
    const uint32_t off = addr - 0x08000000u;
    if (__builtin_expect(off >= 0x02000000u, 0)) return NULL;
    const uintptr_t d = phys_page_delta[off >> 12];
    if (__builtin_expect(d == 0, 0)) return NULL;
    void *p = (void *)(d + off);
    if (!p) __builtin_unreachable();   /* so that the caller's NULL test folds away */
    return p;
}
/* host pointer of [addr, addr+n) when it is plain memory in one backing, else NULL */
static inline __attribute__((always_inline)) void *phys_fast_ptr(uint32_t addr, uint32_t n) {
    if (__builtin_expect(n - 1u >= 0x1000u, 0)) return phys_fast_span(addr, n);
    void *p = phys_fast_word(addr);
    return __builtin_expect(p != NULL, 1) ? p : phys_fast_span(addr, n);
}
#define PHYS_WORD_PTR(a, T) phys_fast_word(a)
#else
static inline __attribute__((always_inline)) uint8_t *phys_page_of(uint32_t idx) {
    uint8_t *b = phys_page[idx];
    return __builtin_expect(b != NULL, 1) ? b : phys_page_fill(idx);
}
/* host pointer of [addr, addr+n) when it is plain memory in one backing, else NULL */
static inline __attribute__((always_inline)) void *phys_fast_ptr(uint32_t addr, uint32_t n) {
    const uint32_t off = (addr & PSP_ADDR_MASK) - 0x08000000u;
    if (__builtin_expect(off >= 0x02000000u || !n || n > 0x02000000u - off, 0)) return NULL;
    const uint32_t i0 = off >> 12, i1 = (off + n - 1u) >> 12;
    uint8_t *b0 = phys_page_of(i0);
    if (__builtin_expect((uintptr_t)b0 <= 1u, 0)) return NULL;
    if (__builtin_expect(i1 != i0, 0)) {
        /* every page of the span must continue the same host block */
        for (uint32_t i = i0 + 1u; i <= i1; i++) if (phys_page_of(i) != b0 + ((i - i0) << 12)) return NULL;
    }
    return b0 + (off & 0xFFFu);
}
#define PHYS_WORD_PTR(a, T) phys_fast_ptr((a), sizeof(T))
#endif
#else
#define PHYS_FAST() 0
#define PHYS_FAST_FIXED 0
#define PHYS_CHECK_NOTE(m, v) ((void)0)
static inline void *phys_fast_ptr(uint32_t addr, uint32_t n) { (void)addr; (void)n; return NULL; }
#define PHYS_WORD_PTR(a, T) phys_fast_ptr((a), sizeof(T))
#define phys_r32_cold psp_read32
#define phys_rf_cold psp_read_f32
#define phys_r16_cold psp_read16
#define phys_r8_cold psp_read8
#endif

/* Write stamps. The readers of the stamps are the render side only: texture,
 * palette, vertex and index caches, render target rows, animation keys, the
 * sprite arrays of claude_leaf.c, and the global serial their proofs compare.
 * None is ever handed the solver's working data: rows, pairs, contacts,
 * islands, bit sets, the broadphase tree, guest stack frames. A source file
 * that writes only such data defines PHYS_TU_PRIVATE before its first include
 * and its stores go unstamped. All its guest entries must be called from the
 * physics alone. Files
 * that reach game data keep their stamps: g1_*, g2_pipeline, g2_s_motion,
 * g6_integrate, g6_misc, g6_narrow, g6_skin, g6_world. The checked accessors
 * always stamp. Shadow and desktop builds keep every stamp. */
#if SHO_FIX_PHYS_PRIVATE_MARKS && defined(PHYS_TU_PRIVATE) && defined(PHYS_FAST_BUILD)
#define PHYS_MARK(a, n) ((void)0)
#else
#define PHYS_MARK(a, n) psp_mem_mark_write((a), (n))
#endif

static inline void *phys_map(uint32_t addr, uint32_t bytes) {
    if (PHYS_FAST()) { void *p = phys_fast_ptr(addr, bytes); if (p) return p; }
    return psp_mem_ptr(addr, bytes);
}
static inline void phys_dirty(uint32_t addr, uint32_t bytes) { (void)addr; (void)bytes; PHYS_MARK(addr, bytes); }
static inline uint32_t phys_ld32(const void *p, uint32_t off) { uint32_t v; memcpy(&v, (const uint8_t *)p + off, 4); return v; }
static inline int32_t phys_lds32(const void *p, uint32_t off) { return (int32_t)phys_ld32(p, off); }
static inline uint16_t phys_ld16(const void *p, uint32_t off) { uint16_t v; memcpy(&v, (const uint8_t *)p + off, 2); return v; }
static inline uint8_t phys_ld8(const void *p, uint32_t off) { return ((const uint8_t *)p)[off]; }
static inline float phys_ldf(const void *p, uint32_t off) { float v; memcpy(&v, (const uint8_t *)p + off, 4); return v; }
static inline void phys_st32(void *p, uint32_t off, uint32_t v) { memcpy((uint8_t *)p + off, &v, 4); }
static inline void phys_st16(void *p, uint32_t off, uint16_t v) { memcpy((uint8_t *)p + off, &v, 2); }
static inline void phys_st8(void *p, uint32_t off, uint8_t v) { ((uint8_t *)p)[off] = v; }
static inline void phys_stf(void *p, uint32_t off, float v) { memcpy((uint8_t *)p + off, &v, 4); }
/* Single accesses, for scattered words (a global, a pointer chase): through
 * the page table on the Vita path, the runtime's checked accessors otherwise
 * (and for anything that is not plain memory). */
#define PHYS_FAST_LOAD(T, a, slow, cold) do { if (PHYS_FAST()) { const void *p_ = PHYS_WORD_PTR((a), T); \
    if (__builtin_expect(p_ != NULL, 1)) { T v_; memcpy(&v_, p_, sizeof(T)); return v_; } return cold(a); } return slow(a); } while (0)
#define PHYS_FAST_STORE(T, a, v, slow) do { if (PHYS_FAST()) { void *p_ = PHYS_WORD_PTR((a), T); \
    if (__builtin_expect(p_ != NULL, 1)) { const T v_ = (v); memcpy(p_, &v_, sizeof(T)); PHYS_MARK((a), sizeof(T)); return; } } \
    slow((a), (v)); } while (0)
static inline uint32_t phys_r32(uint32_t a) { PHYS_FAST_LOAD(uint32_t, a, psp_read32, phys_r32_cold); }
static inline float phys_rf(uint32_t a) { PHYS_FAST_LOAD(float, a, psp_read_f32, phys_rf_cold); }
static inline uint16_t phys_r16(uint32_t a) { PHYS_FAST_LOAD(uint16_t, a, psp_read16, phys_r16_cold); }
static inline uint8_t phys_r8(uint32_t a) { PHYS_FAST_LOAD(uint8_t, a, psp_read8, phys_r8_cold); }
static inline void phys_w32(uint32_t a, uint32_t v) { PHYS_FAST_STORE(uint32_t, a, v, psp_write32); }
static inline void phys_wf(uint32_t a, float v) { PHYS_FAST_STORE(float, a, v, psp_write_f32); }
static inline void phys_w16(uint32_t a, uint16_t v) { PHYS_FAST_STORE(uint16_t, a, v, psp_write16); }
static inline void phys_w8(uint32_t a, uint8_t v) { PHYS_FAST_STORE(uint8_t, a, v, psp_write8); }

/* ---- stage timers of the step (PERF PHYS, phys_fast.c) --------------------- */
#if SHO_FIX_PHYS_STAGES && defined(PHYS_FAST_BUILD)
enum { PHYS_ST_PAIRS, PHYS_ST_ISLANDS, PHYS_ST_SELF, PHYS_ST_PREP, PHYS_ST_SOLVE, PHYS_ST_SWEEP, PHYS_ST_SLEEP,
       PHYS_ST_SECOND, PHYS_ST_GROUPS, PHYS_ST_COUNT };
enum { PHYS_CN_OBJECTS, PHYS_CN_AWAKE, PHYS_CN_PAIRS, PHYS_CN_CONTACTS, PHYS_CN_JOINTS, PHYS_CN_ISLANDS, PHYS_CN_SWEEP,
       PHYS_CN_COUNT };
uint64_t phys_stage_now(void);
uint64_t phys_stage_mark(unsigned stage, uint64_t since);   /* charges now - since, returns now */
extern uint32_t phys_stage_count[PHYS_CN_COUNT];            /* this step's */
#define PHYS_STAGE_BEGIN() uint64_t phys_stage_t_ = phys_stage_now()
#define PHYS_STAGE(s) (phys_stage_t_ = phys_stage_mark((s), phys_stage_t_))
#define PHYS_COUNT(c, v) (phys_stage_count[c] = (v))
#else
#define PHYS_STAGE_BEGIN() ((void)0)
#define PHYS_STAGE(s) ((void)0)
#define PHYS_COUNT(c, v) ((void)0)
#endif

/* ---- bits ---------------------------------------------------------------- */
static inline uint32_t phys_bits(float f) { return psp_f32_to_bits(f); }
static inline float phys_float(uint32_t b) { return psp_bits_to_f32(b); }

/* ---- COP1 (single-precision FPU), as the generated code does it ---------- */
#ifdef __vita__
#include "../fpu_fast68.h"
#define phys_fadd_exact sho_fadd68
#define phys_fsub_exact sho_fsub68
#define phys_fmul_exact sho_fmul68
#define phys_fdiv_exact sho_fdiv68
#else
#define phys_fadd_exact psp_fadd
#define phys_fsub_exact psp_fsub
#define phys_fmul_exact psp_fmul
#define phys_fdiv_exact psp_fdiv
#endif
/* Vita path: one VFP instruction each (no fused forms: the build has
 * -ffp-contract=off, and the A9's VFPv3 has no FMA anyway). */
static inline __attribute__((always_inline)) float phys_fadd(float a, float b) { return PHYS_FAST() ? a + b : phys_fadd_exact(a, b); }
static inline __attribute__((always_inline)) float phys_fsub(float a, float b) { return PHYS_FAST() ? a - b : phys_fsub_exact(a, b); }
static inline __attribute__((always_inline)) float phys_fmul(float a, float b) { return PHYS_FAST() ? a * b : phys_fmul_exact(a, b); }
static inline __attribute__((always_inline)) float phys_fdiv(float a, float b) { return PHYS_FAST() ? a / b : phys_fdiv_exact(a, b); }
static inline __attribute__((always_inline)) float phys_fsqrt(float v) { return PHYS_FAST() ? __builtin_sqrtf(v) : psp_fsqrt_cop1(v); }
static inline __attribute__((always_inline)) float phys_fneg(float v) { return PHYS_FAST() ? -v : psp_fneg_cop1(v); }
static inline __attribute__((always_inline)) float phys_fabs(float v) { return PHYS_FAST() ? __builtin_fabsf(v) : psp_fabs_cop1(v); }
/* c.cond.s: psp_fcmp(cond, a, b) with the generated code's cond numbers;
 * plain C <, <=, == are the ordered compares (false on NaN) and are fine
 * for c.olt/c.ole/c.eq (cond 2/6/4 in the generated code: check it). */
/* cvt.w.s / trunc / round / floor / ceil: psp_f32_to_i32(v, rm), cvt.s.w:
 * psp_cvt_s_w(w), as in the generated code. */

/* ---- VFPU lanes, by vfpu.c's rules ----------------------------------------
 * An operand whose exponent is 0 is a signed zero; a result below 2^-126 is
 * a signed zero; a NaN result is 7F800001 with the operation's sign
 * (vadd/vsub +, vmul/vdiv/vscl sign(a)^sign(b)). vmov/vneg/vabs/vmin/vmax
 * move bits. */
static inline float phys_vin(float f) {
    const uint32_t b = psp_f32_to_bits(f);
    return (b & 0x7F800000u) ? f : psp_bits_to_f32(b & 0x80000000u);
}
static inline float phys_vout(float r, uint32_t nan_sign) {
    const uint32_t b = psp_f32_to_bits(r), e = b & 0x7F800000u;
    if (e == 0x7F800000u) return (b & 0x007FFFFFu) ? psp_bits_to_f32(0x7F800001u | nan_sign) : r;
    return e ? r : psp_bits_to_f32(b & 0x80000000u);
}
static inline uint32_t phys_sign(float f) { return psp_f32_to_bits(f) & 0x80000000u; }
static inline float phys_vadd(float a, float b) { return PHYS_FAST() ? a + b : phys_vout(phys_vin(a) + phys_vin(b), 0); }
static inline float phys_vsub(float a, float b) { return PHYS_FAST() ? a - b : phys_vout(phys_vin(a) - phys_vin(b), 0); }
static inline float phys_vmul(float a, float b) { return PHYS_FAST() ? a * b : phys_vout(phys_vin(a) * phys_vin(b), phys_sign(a) ^ phys_sign(b)); }
static inline float phys_vdiv(float a, float b) { return PHYS_FAST() ? a / b : phys_vout(phys_vin(a) / phys_vin(b), phys_sign(a) ^ phys_sign(b)); }
static inline float phys_vneg(float a) { return psp_bits_to_f32(psp_f32_to_bits(a) ^ 0x80000000u); }
static inline float phys_vabs(float a) { return psp_bits_to_f32(psp_f32_to_bits(a) & 0x7FFFFFFFu); }
/* vmin/vmax order: sign-magnitude bits, exponent 0 as zero; a tie gives t. */
static inline int32_t phys_vkey(float f) {
    const uint32_t b = psp_f32_to_bits(f);
    if (!(b & 0x7F800000u)) return 0;
    const int32_t m = (int32_t)(b & 0x7FFFFFFFu);
    return (b >> 31) ? -m : m;
}
static inline float phys_vmin(float s, float t) { return PHYS_FAST() ? (s < t ? s : t) : (phys_vkey(s) < phys_vkey(t) ? s : t); }
static inline float phys_vmax(float s, float t) { return PHYS_FAST() ? (s > t ? s : t) : (phys_vkey(s) > phys_vkey(t) ? s : t); }
/* The dot-product unit (vdot, vhdp, the rows of vmmul/vtfm/vdet use it; check
 * vfpu.c for which op uses what): psp_vfpu_dot, exactly. A double sum rounded
 * once differs from it by 1-2 ulp on ~15% of vectors with cancellation (G6,
 * 089CE744), so the exact path has no fast form; the Vita path (PHYS_FAST)
 * sums plainly and accepts those ulps. */
float psp_vfpu_dot(const float a[4], const float b[4]);
/* Vita path: a plain sum of products in lane order. */
static inline float phys_vdot4(const float a[4], const float b[4]) {
    if (PHYS_FAST()) return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
    return psp_vfpu_dot(a, b);
}
static inline float phys_vdot(const float *s, const float *t, int n) {
    if (PHYS_FAST()) { float r = 0.0f; for (int i = 0; i < n; i++) r += s[i] * t[i]; return r; }
    float a[4] = { 0, 0, 0, 0 }, b[4] = { 0, 0, 0, 0 };
    for (int i = 0; i < n; i++) { a[i] = s[i]; b[i] = t[i]; }
    return psp_vfpu_dot(a, b);
}
/* The table ops (vrcp, vrsq, vsqrt, vsin, vcos, vasin, vexp2, vlog2, vnrcp,
 * vnsin, vrexp2), exactly, through vfpu.c on one scratch lane that is saved
 * and restored (the VFPU registers are guest state). op: PSP_VU_RCP etc. */
static inline float phys_vunary(int op, float x) {
    int r[4]; psp_vfpu_regs(0x7F, 1, r);   /* one single-lane register of M7 */
    const float keep = psp_cpu.v[r[0]];
    const uint32_t ps = psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS], pd = psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD];
    psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS] = 0xE4u; psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD] = 0u;
    psp_cpu.v[r[0]] = x;
    psp_vunary(op, 0x7F, 0x7F, 1);
    const float out = psp_cpu.v[r[0]];
    psp_cpu.v[r[0]] = keep;
    psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS] = ps; psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD] = pd;
    return out;
}
/* Register numbering for the rare function that must leave values in VFPU
 * registers for its callers: psp_vfpu_regs(vreg, size, lanes) gives the
 * psp_cpu.v indices of a guest register name as the generated code numbers
 * it (lv.q v2 is vreg 2). */

/* ---- calls into guest code (not ported, or indirect) ---------------------
 * Set the argument registers, then phys_call(target, return_pc): return_pc is
 * the original call site's return address (the instruction after the delay
 * slot), so a guest callee sees the ra it always saw. A pointer to memory the
 * callee writes must be guest memory: take it from the guest stack with
 * phys_stack_push(bytes) / phys_stack_pop(bytes) around the call. */
#ifdef PHYS_FAST_BUILD
/* g1 (round G): the sampler (profiler.c) charges a sample to the last writer
 * of sho_prof_fn. A guest callee sets it on entry and nothing set it back, so
 * the native physics after a callback was charged to that callback. Restore
 * the caller's tag, as the generated code does after each jal. */
extern volatile uint32_t sho_prof_fn;
#define PHYS_PROF_SAVE() const uint32_t prof_owner_ = sho_prof_fn
#define PHYS_PROF_BACK() (sho_prof_fn = prof_owner_)
#else
#define PHYS_PROF_SAVE() ((void)0)
#define PHYS_PROF_BACK() ((void)0)
#endif
static inline void phys_call(uint32_t target, uint32_t return_pc) {
    const uint32_t ra = psp_cpu.r[31], pc = psp_cpu.pc;
    PHYS_PROF_SAVE();
    psp_cpu.r[31] = return_pc; psp_cpu.pc = return_pc - 4u;
    psp_dispatch(target);
    psp_cpu.r[31] = ra; psp_cpu.pc = pc;
    PHYS_PROF_BACK();
}
static inline uint32_t phys_stack_push(uint32_t bytes) { psp_cpu.r[29] -= (bytes + 15u) & ~15u; return psp_cpu.r[29]; }
static inline void phys_stack_pop(uint32_t bytes) { psp_cpu.r[29] += (bytes + 15u) & ~15u; }
#endif
