/* Fable A4 (2026-11-02): the skin palette 08951530 and the skin vertex pack
 * 08955BF0 as Vita C (semantic, not a MIPS transcription).
 *
 * fab41 prof.log: 08951530 2.8 % of guest samples (the guest body with the
 * matrix107 loop and the sk2 memo), 08955BF0 1.1 % (the guest body around
 * skin238's checked per-vertex loop; 1 call/frame, ~640 vertices, ~1 ms).
 *
 * 08951530 (atomic a0, geometry a1) -> v0 = 1. BuildSkinMatrixPalette:
 *   hier = *(atomic + *08CF8084), skin = *(*(atomic+0x18) + *08CF8088),
 *   bind = *(skin+0xC) (n inverse bind matrices), out = *08CF808C.
 *   no hier: *(int*)skin identity 3x4 matrices (word 3 |= 0x20003, words
 *     7/11/15 untouched);
 *   flags 0x4000 without 2 (the gameplay branch): L = *(geometry + 0x68 +
 *     *(u16*)(geometry+0x1E) * 0x20); out_i = (L x bind_i) x bone_i,
 *     bone_i = *(hier+8) + 64 i;
 *   otherwise inv = inverse(LTM(*(atomic+4))) into *08CF80DC (guest
 *     08976CA0 + 08991E84), bone_i = *(hier+8) + 64 i, or (flags 2) the LTM
 *     of the frame *(*(hier+0x10) + 16 i + 0xC); tmp = bind_i x bone_i
 *     (left in *08CF80E0), out_i = tmp x inv.
 *   Products are 4x4 with column 3 of both operands taken as (0,0,0,1) (the
 *   VFPU's vidt): rows 0..2 = sum_k<3 l[r][k] R_k, row 3 adds R_3; column 3
 *   of the result is (0,0,0,1). NEON on the Vita.
 *
 * 08955BF0 (atomic a0, instance a1) -> v0. Packs a skinned geometry into the
 *   GE vertex layout. *(inst+0x14) != 0: v0 = 1, nothing else. Otherwise
 *   m = inverse(*(inst+0x38)) in a RenderWare matrix (guest 089921F4,
 *   08991E84, freed by 089921B8; allocation failure: v0 = 0); the bone slot
 *   list of mesh *(inst+0x28)&0xFFFF (089512A8: runs from hier+0x40/0x44);
 *   then for each of *(inst+0x18) vertices (u16 index list *(inst+0x20),
 *   output cursor *(inst+0x1C) advancing by offsets[0], offsets =
 *   *(inst+0x30) bytes stride/weights/uv/colour/normal/position, format word
 *   *(inst+0x2C)):
 *     weights, mode (fmt>>16)&15: 1 = per slot the byte trunc(w*128) of the
 *       vertex's first nonzero weight whose bone byte equals the slot's bone
 *       (else 0); 3 = the same with the float weight;
 *     uv (geometry flags & 0x84), mode (fmt>>12)&15: 1 bytes trunc(v*127),
 *       2 shorts trunc(v*32767), 3 floats (0896CA00);
 *     colour (flags & 8), mode (fmt>>4)&15: 4 565, 5 5551, 6 4444, 7 8888
 *       of the prelit RGBA (0896CABC);
 *     normal (flags & 0x10), mode (fmt>>8)&15: as uv with 3 components;
 *     position, mode fmt&15: p' = p x m (08995EEC through 089962C8), then
 *       1 bytes trunc, 2 shorts trunc, 3 floats (0896C8E4).
 *   Truncations follow the PSP FPU: NaN and >= 2^31 -> 7FFFFFFF, < -2^31 ->
 *   80000000, then the low byte/half.
 *
 * Runs the original body instead (decided before any side effect): an
 * unreadable or overlapping span, more than 15 bone slots, uv on without a
 * uv set, a transform device other than 08995EEC. Guest callees run through
 * their wrappers with sp lowered by the original frame size.
 * Gates: SHO_A4_PALETTE_NATIVE, SHO_A4_PACK_NATIVE (default 1; build env of
 * the same names). Proof: tests/a4_skin_native_test.py (host, against the
 * recompiled bodies). */
#ifdef __clang__
#pragma clang fp contract(off)
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/mem.h>
#if defined(SHO_A4_VECTOR_TEST)
#include "tests/particle_vector_test.h"
#define A4_NEON 1
#elif defined(__ARM_NEON)
#include <arm_neon.h>
#define A4_NEON 1
#endif

#ifndef SHO_A4_PALETTE_NATIVE
#define SHO_A4_PALETTE_NATIVE 1
#endif
#ifndef SHO_A4_PACK_NATIVE
#define SHO_A4_PACK_NATIVE 1
#endif
/* street-fix bones.
 * SHO_FIX_A4_PALETTE_NEON: the gameplay loop straight from the sources to the
 * output in NEON registers, the same sums in the same order as a4_mul. The old
 * loop went NEON -> stack -> ARM -> vdup for every coefficient.
 * SHO_FIX_A4_PALETTE_MEMO: repeats of one palette in a frame take the output
 * from a host copy. Nothing but the palette is restored: A4 leaves the VFPU
 * banks alone, unlike the sk2 memo. The key is the bones and bind addresses and
 * count, their write generations (every store to guest RAM stamps them) and
 * the bytes of the local matrix; every 64th hit is recomputed and compared, a
 * difference turns the memo off for the session (memo_bad in PERF SKIN_A4).
 * Host test builds pass -DSHO_FIX_A4_PALETTE_MEMO=0: they restore memory
 * without marking it. */
#define SHO_FIX_A4_PALETTE_NEON 1
#ifndef SHO_FIX_A4_PALETTE_MEMO
#define SHO_FIX_A4_PALETTE_MEMO 1
#endif

#if defined(SHO_PROBE) || defined(PSPRECOMP_VITA_NATIVE_SYNC)
/* in the lean batch prelude (SHO_PROBE): the profiler tag and probe budget
 * of a generated entry, so samples keep the guest function's name */
#define A4_ENTER(a) PSP_ENTER(a)
#define A4_BACK(a) (sho_prof_fn = (a))
#else
#define A4_ENTER(a) ((void)0)
#define A4_BACK(a) ((void)0)
#endif
/* a guest callee through its wrapper; ret = the original return address */
#define A4_CALL(fn, ret, self) do { r_ra = (ret); psp_func_##fn(); A4_BACK(self); } while (0)

enum { A4_PAL, A4_PAL_LOCAL, A4_PAL_FRAME, A4_PAL_GUEST, A4_PACK, A4_PACK_SKIP, A4_PACK_GUEST, A4_PACK_VERTS, A4_MEMO_HIT, A4_MEMO_CHECK, A4_MEMO_BAD, A4_N };
static __attribute__((unused)) unsigned long long a4_stat[A4_N];
static __attribute__((unused)) void a4_report(void) {
 fprintf(stderr, "PERF SKIN_A4 palette=%llu local=%llu frame=%llu palette_guest=%llu pack=%llu pack_skip=%llu pack_guest=%llu vertices=%llu memo_hits=%llu memo_checks=%llu memo_bad=%llu\n",
  a4_stat[0], a4_stat[1], a4_stat[2], a4_stat[3], a4_stat[4], a4_stat[5], a4_stat[6], a4_stat[7], a4_stat[8], a4_stat[9], a4_stat[10]);
}
static __attribute__((unused)) void a4_count(unsigned k) {
 static int reg; if (!reg) { reg = 1; atexit(a4_report); }
 if (!(++a4_stat[k] & 0x3FFFu) && (k == A4_PAL || k == A4_PACK)) a4_report();
}

static inline uint32_t a4_w(uint32_t a) {
 const uint8_t *p = (const uint8_t *)psp_mem_read_ptr(a, 4);
 if (p) { uint32_t v; memcpy(&v, p, 4); return v; }
 return psp_read32(a);
}
static inline uint32_t a4_b(uint32_t a) {
 const uint8_t *p = (const uint8_t *)psp_mem_read_ptr(a, 1);
 return p ? *p : psp_read8(a);
}
static inline int a4_apart(uint32_t a, uint64_t an, uint32_t b, uint64_t bn) {
 a &= PSP_ADDR_MASK; b &= PSP_ADDR_MASK;
 return (uint64_t)a + an <= b || (uint64_t)b + bn <= a;
}
static inline const uint8_t *a4_in(uint32_t a, uint64_t n) {
 if (n > 0x01000000u) return NULL;
 return n ? (const uint8_t *)psp_mem_read_ptr(a, (uint32_t)n) : (const uint8_t *)psp_mem_read_ptr(a, 1);
}
static inline float a4_f(const uint8_t *p) { float f; memcpy(&f, p, 4); return f; }

/* ---- 08951530 ---- */
/* d = l x r, column 3 of l and r taken as (0,0,0,1); d may alias neither. */
static inline void a4_mul(float *__restrict__ d, const float *l, const float *r) {
#ifdef A4_NEON
 const float32x4_t r0 = vld1q_f32(r), r1 = vld1q_f32(r + 4), r2 = vld1q_f32(r + 8), r3 = vld1q_f32(r + 12);
 for (unsigned i = 0; i < 4; i++) {
  float32x4_t x = vmulq_f32(r0, vdupq_n_f32(l[4 * i]));
  x = vaddq_f32(x, vmulq_f32(r1, vdupq_n_f32(l[4 * i + 1])));
  x = vaddq_f32(x, vmulq_f32(r2, vdupq_n_f32(l[4 * i + 2])));
  if (i == 3) x = vaddq_f32(x, r3);
  vst1q_f32(d + 4 * i, x);
 }
#else
 for (unsigned i = 0; i < 4; i++)
  for (unsigned c = 0; c < 3; c++) {
   float x = (l[4 * i] * r[c] + l[4 * i + 1] * r[4 + c]) + l[4 * i + 2] * r[8 + c];
   d[4 * i + c] = i == 3 ? x + r[12 + c] : x;
  }
#endif
 d[3] = d[7] = d[11] = 0.0f; d[15] = 1.0f;
}
static inline void a4_get(float *m, uint32_t a) {
 const uint8_t *p = (const uint8_t *)psp_mem_read_ptr(a, 64);
 if (p) memcpy(m, p, 64); else psp_mem_read_block(m, a, 64);
}
static inline void a4_put(uint32_t a, const float *m) {
 uint8_t *p = (uint8_t *)psp_mem_ptr(a & PSP_ADDR_MASK, 64);
 if (p) { memcpy(p, m, 64); psp_mem_mark_write(a & PSP_ADDR_MASK, 64); }
 else psp_mem_write_block(a, m, 64);
}
/* 08976CA0 (frame LTM) through the guest: the returned matrix address */
static inline uint32_t a4_ltm(uint32_t frame, uint32_t ret) {
 r_a0 = frame; A4_CALL(08976CA0, ret, 0x08951530u); return r_v0;
}

#if SHO_FIX_A4_PALETTE_NEON && defined(A4_NEON)
#ifdef SHO_A4_VECTOR_TEST
#define A4_LANE_MUL(v, d, lane) vmulq_f32((v), vdupq_n_f32((d)[lane]))
#else
#define A4_LANE_MUL(v, d, lane) vmulq_lane_f32((v), (d), (lane))
#endif
/* ((l0 x0 + l1 x1) + l2 x2) for the row l of the left operand. */
#define A4_ROW(l, x0, x1, x2) \
 vmlaq_lane_f32(vmlaq_lane_f32(A4_LANE_MUL((x0), vget_low_f32(l), 0), (x1), vget_low_f32(l), 1), (x2), vget_high_f32(l), 0)
/* out_i = (L x bind_i) x bone_i, column 3 of every operand taken as (0,0,0,1):
 * lane 3 of a row never reaches lanes 0..2, so it is set once, on the way out.
 * The output is apart from both sources (checked by the caller). */
static inline void a4_palette_bones(uint8_t *o, const uint8_t *bp, const uint8_t *mp, const float *L, int32_t n) {
 const float32x4_t l0 = vld1q_f32(L), l1 = vld1q_f32(L + 4), l2 = vld1q_f32(L + 8), l3 = vld1q_f32(L + 12);
 const uint32x4_t lanes = vsetq_lane_u32(0u, vdupq_n_u32(~0u), 3);
 const float32x4_t one = vreinterpretq_f32_u32(vsetq_lane_u32(0x3F800000u, vdupq_n_u32(0u), 3));
 for (int32_t i = 0; i < n; i++, bp += 64, mp += 64, o += 64) {
  __builtin_prefetch(bp + 256); __builtin_prefetch(bp + 288);
  __builtin_prefetch(mp + 256); __builtin_prefetch(mp + 288);
  const float *b = (const float *)bp, *m = (const float *)mp;
  float *d = (float *)o;
  const float32x4_t b0 = vld1q_f32(b), b1 = vld1q_f32(b + 4), b2 = vld1q_f32(b + 8), b3 = vld1q_f32(b + 12);
  const float32x4_t m0 = vld1q_f32(m), m1 = vld1q_f32(m + 4), m2 = vld1q_f32(m + 8), m3 = vld1q_f32(m + 12);
  const float32x4_t f0 = A4_ROW(l0, b0, b1, b2), f1 = A4_ROW(l1, b0, b1, b2), f2 = A4_ROW(l2, b0, b1, b2);
  const float32x4_t f3 = vaddq_f32(A4_ROW(l3, b0, b1, b2), b3);
  const float32x4_t d0 = A4_ROW(f0, m0, m1, m2), d1 = A4_ROW(f1, m0, m1, m2), d2 = A4_ROW(f2, m0, m1, m2);
  const float32x4_t d3 = vaddq_f32(A4_ROW(f3, m0, m1, m2), m3);
  vst1q_f32(d, vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(d0), lanes)));
  vst1q_f32(d + 4, vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(d1), lanes)));
  vst1q_f32(d + 8, vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(d2), lanes)));
  vst1q_f32(d + 12, vbslq_f32(lanes, d3, one));
 }
}
#else
static inline void a4_palette_bones(uint8_t *o, const uint8_t *bp, const uint8_t *mp, const float *L, int32_t n) {
 for (int32_t i = 0; i < n; i++, bp += 64, mp += 64, o += 64) {
  float b[16], m[16], first[16], d[16];
  memcpy(b, bp, 64); memcpy(m, mp, 64);
  a4_mul(first, L, b);
  a4_mul(d, first, m);
  memcpy(o, d, 64);
 }
}
#endif

#if SHO_FIX_A4_PALETTE_MEMO
#define A4M_SLOTS 16u
#define A4M_MAX_BONES 64u
typedef struct {
 uint32_t bones, bind, n;
 uint64_t gen_bones, gen_bind;
 float local[16];
 uint8_t *palette;   /* n * 64, NULL until the slot is first used */
} a4m_entry;
static a4m_entry a4m_table[A4M_SLOTS];
static unsigned a4m_next;
static int a4m_off;
/* The entry with this exact result, or NULL. *slot: where to keep a new one: the
 * outdated entry of these bones (a new pose), else the next slot in turn. */
static inline a4m_entry *a4m_find(uint32_t bones, uint32_t bind, uint32_t n, uint64_t gen_bones, uint64_t gen_bind, const float *L, a4m_entry **slot) {
 a4m_entry *outdated = NULL;
 for (unsigned i = 0; i < A4M_SLOTS; i++) {
  a4m_entry *e = &a4m_table[i];
  if (e->bones != bones || e->bind != bind || e->n != n) continue;
  if (e->gen_bones != gen_bones || e->gen_bind != gen_bind) { if (!outdated) outdated = e; continue; }
  if (!memcmp(e->local, L, 64)) return e;
 }
 if (!outdated) { outdated = &a4m_table[a4m_next]; a4m_next = (a4m_next + 1u) % A4M_SLOTS; }
 *slot = outdated;
 return NULL;
}
#endif

/* 1 = handled (v0 set); 0 = nothing done, run the original. */
static __attribute__((unused)) int a4_palette(void) {
 const uint32_t atomic = r_a0, geom = r_a1;
 const uint32_t skin = a4_w(a4_w(atomic + 0x18u) + a4_w(0x08CF8088u));
 const uint32_t hier = a4_w(atomic + a4_w(0x08CF8084u));
 const uint32_t bind = a4_w(skin + 0xCu), out = a4_w(0x08CF808Cu);
 if (!hier) {
  const int32_t n = (int32_t)a4_w(skin);
  if (n > 0) {
   if (n > 0x40000) return 0;
   uint8_t *o = (uint8_t *)psp_mem_ptr(out & PSP_ADDR_MASK, (uint32_t)n * 64u);
   if (!o) return 0;
   A4_ENTER(0x08951530u); a4_count(A4_PAL);
   for (int32_t i = 0; i < n; i++, o += 64) {
    float m[16]; memcpy(m, o, 64);
    m[0] = m[5] = m[10] = 1.0f;
    m[1] = m[2] = m[4] = m[6] = m[8] = m[9] = m[12] = m[13] = m[14] = 0.0f;
    uint32_t w3; memcpy(&w3, &m[3], 4); w3 |= 0x20003u; memcpy(&m[3], &w3, 4);
    memcpy(o, m, 64);
   }
   psp_mem_mark_write(out & PSP_ADDR_MASK, (uint32_t)n * 64u);
  } else { A4_ENTER(0x08951530u); a4_count(A4_PAL); }
  r_v0 = 1; return 1;
 }
 const uint32_t flags = a4_w(hier);
 const int32_t n = (int32_t)a4_w(hier + 4u);
 const uint32_t bones = a4_w(hier + 8u);
 if (n > 0x4000) return 0;
 const uint32_t bytes = n > 0 ? (uint32_t)n * 64u : 0u;
 if (!(flags & 2u) && (flags & 0x4000u)) {
  /* the gameplay branch: no guest calls, one pass over host spans */
  const uint32_t slot = a4_w(geom + 0x1Cu) >> 16;   /* u16 at +0x1E */
  const uint32_t local = a4_w(geom + 0x68u + slot * 0x20u);
  const uint8_t *lp = a4_in(local, 64);
  if (!lp) return 0;
  if (!bytes) { A4_ENTER(0x08951530u); a4_count(A4_PAL); a4_count(A4_PAL_LOCAL); r_v0 = 1; return 1; }
  const uint8_t *bp = a4_in(bind, bytes), *mp = a4_in(bones, bytes);
  uint8_t *o = (uint8_t *)psp_mem_ptr(out & PSP_ADDR_MASK, bytes);
  if (!bp || !mp || !o || !a4_apart(out, bytes, local, 64) || !a4_apart(out, bytes, bind, bytes) || !a4_apart(out, bytes, bones, bytes))
   return 0;
  A4_ENTER(0x08951530u); a4_count(A4_PAL); a4_count(A4_PAL_LOCAL);
  float L[16]; memcpy(L, lp, 64);
#if SHO_FIX_A4_PALETTE_MEMO
  /* after A4_ENTER: no guest thread runs between these reads and the stores */
  a4m_entry *fill = NULL, *verify = NULL;
  uint64_t gen_bones = 0, gen_bind = 0;
  if (!a4m_off && (uint32_t)n <= A4M_MAX_BONES) {
   gen_bones = psp_mem_range_generation(bones & PSP_ADDR_MASK, bytes);
   gen_bind = psp_mem_range_generation(bind & PSP_ADDR_MASK, bytes);
   a4m_entry *hit = a4m_find(bones, bind, (uint32_t)n, gen_bones, gen_bind, L, &fill);
   if (hit) {
    if (++a4_stat[A4_MEMO_HIT] & 63u) {
     memcpy(o, hit->palette, bytes);
     psp_mem_mark_write(out & PSP_ADDR_MASK, bytes);
     r_v0 = 1; return 1;
    }
    verify = hit;
   }
  }
#endif
  a4_palette_bones(o, bp, mp, L, n);
#if SHO_FIX_A4_PALETTE_MEMO
  if (verify) {
   a4_stat[A4_MEMO_CHECK]++;
   if (memcmp(o, verify->palette, bytes)) {
    a4_stat[A4_MEMO_BAD]++; a4m_off = 1;
    fprintf(stderr, "PERF SKIN_A4 memo mismatch bones=%08X bind=%08X n=%d: memo off\n", (unsigned)bones, (unsigned)bind, (int)n);
   }
  } else if (fill) {
   if (!fill->palette) fill->palette = malloc(A4M_MAX_BONES * 64u);
   if (fill->palette) {
    fill->bones = bones; fill->bind = bind; fill->n = (uint32_t)n;
    fill->gen_bones = gen_bones; fill->gen_bind = gen_bind;
    memcpy(fill->local, L, 64);
    memcpy(fill->palette, o, bytes);
   } else fill->n = 0;
  }
#endif
  psp_mem_mark_write(out & PSP_ADDR_MASK, bytes);
  r_v0 = 1; return 1;
 }
 /* frame branches (cold): world inverse through the guest */
 const uint32_t inv = a4_w(0x08CF80DCu), tmp = a4_w(0x08CF80E0u);
 if (bytes && (!a4_in(bind, bytes) || !psp_mem_ptr(out & PSP_ADDR_MASK, bytes))) return 0;
 if (bytes && !(flags & 2u) && !a4_in(bones, bytes)) return 0;
 A4_ENTER(0x08951530u); a4_count(A4_PAL); a4_count(A4_PAL_FRAME);
 const uint32_t ra = r_ra, sp = r_sp; r_sp = sp - 32u;
 const int by_frame = (flags & 2u) != 0;   /* return addresses of the two original call sites */
 const uint32_t ltm = a4_ltm(a4_w(atomic + 4u), by_frame ? 0x0895164Cu : 0x089517E4u);
 r_a0 = inv; r_a1 = ltm; A4_CALL(08991E84, by_frame ? 0x08951658u : 0x089517F0u, 0x08951530u);
 float I[16]; a4_get(I, inv);
 float t[16];
 for (int32_t i = 0; i < n; i++) {
  float b[16], m[16], d[16];
  a4_get(b, bind + (uint32_t)i * 64u);
  if (by_frame) a4_get(m, a4_ltm(a4_w(a4_w(hier + 0x10u) + (uint32_t)i * 16u + 0xCu), 0x08951690u));
  else a4_get(m, bones + (uint32_t)i * 64u);
  a4_mul(t, b, m);
  a4_mul(d, t, I);
  a4_put(out + (uint32_t)i * 64u, d);
 }
 if (n > 0) a4_put(tmp, t);
 r_sp = sp; r_ra = ra;
 r_v0 = 1; return 1;
}

/* ---- 08955BF0 ---- */
static inline uint32_t a4_trunc(float v) {   /* trunc.w.s */
 if (v != v || v >= 2147483648.0f) return 0x7FFFFFFFu;
 if (v < -2147483648.0f) return 0x80000000u;
 return (uint32_t)(int32_t)v;
}
static inline void a4_h(uint8_t *o, uint32_t v) { const uint16_t h = (uint16_t)v; memcpy(o, &h, 2); }
/* uv (n 2) / normal (n 3) packer: 1 bytes x127, 2 shorts x32767, 3 floats */
static inline void a4_vec(uint8_t *o, const uint8_t *s, unsigned n, unsigned mode) {
 if (mode == 1) for (unsigned c = 0; c < n; c++) o[c] = (uint8_t)a4_trunc(a4_f(s + 4 * c) * 127.0f);
 else if (mode == 2) for (unsigned c = 0; c < n; c++) a4_h(o + 2 * c, a4_trunc(a4_f(s + 4 * c) * 32767.0f));
 else if (mode == 3) memcpy(o, s, 4u * n);
}
static inline void a4_colour(uint8_t *o, const uint8_t *s, unsigned mode) {
 const uint32_t r = s[0], g = s[1], b = s[2], a = s[3];
 if (mode == 4) a4_h(o, (b & 0xF8u) << 8 | (g & 0xFCu) << 3 | r >> 3);
 else if (mode == 5) a4_h(o, (a & 0x80u) << 8 | (b & 0xF8u) << 7 | (g & 0xF8u) << 2 | r >> 3);
 else if (mode == 6) a4_h(o, (a & 0xF0u) << 8 | (b & 0xF0u) << 4 | (g & 0xF0u) | r >> 4);
 else if (mode == 7) memcpy(o, s, 4);
}
static inline unsigned a4_vec_bytes(unsigned n, unsigned mode) { return mode == 1 ? n : mode == 2 ? 2u * n : mode == 3 ? 4u * n : 0u; }

static __attribute__((unused)) int a4_pack(void) {
 const uint32_t atomic = r_a0, inst = r_a1;
 if (a4_w(inst + 0x14u)) { A4_ENTER(0x08955BF0u); a4_count(A4_PACK_SKIP); r_v0 = 1; return 1; }
 const uint32_t obj = a4_w(atomic + 0x18u);
 const uint32_t hier = a4_w(obj + a4_w(0x08CF8088u));
 /* 089512A8: the bone of each palette slot of this mesh */
 uint8_t slot[16]; unsigned nslot = 0;
 if (a4_w(hier + 0x34u)) {
  const uint32_t mesh = a4_w(inst + 0x28u) & 0xFFFFu;
  const uint32_t ranges = a4_w(hier + 0x40u), runs = a4_w(hier + 0x44u);
  const uint32_t first = a4_b(ranges + 2u * mesh) & 0x7Fu, nrun = a4_b(ranges + 2u * mesh + 1u);
  for (uint32_t j = 0; j < nrun; j++) {
   const uint32_t at = runs + 2u * first + 2u * j, base = a4_b(at), len = a4_b(at + 1u);
   for (uint32_t k = 0; k < len; k++) { if (nslot >= 15u) return 0; slot[nslot++] = (uint8_t)(base + k); }
  }
 }
 const uint32_t count = a4_w(inst + 0x18u), out = a4_w(inst + 0x1Cu), list = a4_w(inst + 0x20u);
 const uint32_t fmt = a4_w(inst + 0x2Cu), offs_a = a4_w(inst + 0x30u);
 const uint8_t *offs = a4_in(offs_a, 6);
 if (!offs || count > 0x100000u) return 0;
 const unsigned stride = offs[0], o_w = offs[1], o_uv = offs[2], o_col = offs[3], o_nrm = offs[4], o_pos = offs[5];
 const uint32_t gflags = a4_w(obj + 8u);
 const int uv_on = (gflags & 0x84u) != 0, col_on = (gflags & 8u) != 0, nrm_on = (gflags & 0x10u) != 0;
 if (uv_on && (int32_t)a4_w(obj + 0x1Cu) <= 0) return 0;   /* the original reads an unset stack word */
 const unsigned wmode = (fmt >> 16) & 15u, umode = (fmt >> 12) & 15u, nmode = (fmt >> 8) & 15u, cmode = (fmt >> 4) & 15u, pmode = fmt & 15u;
 const uint32_t target = a4_w(obj + 0x5Cu);
 const uint32_t pos_a = a4_w(target + 0x14u), nrm_a = a4_w(target + 0x18u), col_a = a4_w(obj + 0x30u);
 const uint32_t uv_a = uv_on ? a4_w(obj + 0x34u) : 0u, bone_a = a4_w(hier + 0x14u), wts_a = a4_w(hier + 0x18u);
 if (a4_w(a4_w(0x08CF8634u) + a4_w(0x08D8AC0Cu) + 8u) != 0x08995EECu) return 0;
 /* spans */
 const uint8_t *idx = count ? a4_in(list, 2ull * count) : NULL;
 if (count && !idx) return 0;
 uint32_t hi = 0;
 for (uint32_t i = 0; i < count; i++) { uint16_t v; memcpy(&v, idx + 2u * i, 2); if (v > hi) hi = v; }
 const uint64_t cnt = (uint64_t)hi + 1u;
 const int w_on = wmode == 1u || wmode == 3u;
 const unsigned w_bytes = wmode == 1u ? nslot : wmode == 3u ? 4u * nslot : 0u;
 unsigned extent = 0;
#define A4_EXT(on, off, n) do { if (on) { const unsigned e_ = (off) + (n); if (e_ > extent) extent = e_; } } while (0)
 A4_EXT(w_on && w_bytes, o_w, w_bytes);
 A4_EXT(uv_on && a4_vec_bytes(2, umode), o_uv, a4_vec_bytes(2, umode));
 A4_EXT(col_on && cmode >= 4u && cmode <= 7u, o_col, cmode == 7u ? 4u : 2u);
 A4_EXT(nrm_on && a4_vec_bytes(3, nmode), o_nrm, a4_vec_bytes(3, nmode));
 A4_EXT(1, o_pos, a4_vec_bytes(3, pmode));
#undef A4_EXT
 const uint64_t out_bytes = count ? (uint64_t)stride * (count - 1u) + extent : 0u;
 const uint8_t *bone = NULL, *wts = NULL, *uv = NULL, *col = NULL, *nrm = NULL, *pos = NULL;
 uint8_t *o = NULL;
 if (count) {
  if (w_on && !(bone = a4_in(bone_a, 4u * cnt))) return 0;
  if (w_on && !(wts = a4_in(wts_a, 16u * cnt))) return 0;
  if (uv_on && a4_vec_bytes(2, umode) && !(uv = a4_in(uv_a, 8u * cnt))) return 0;
  if (col_on && cmode >= 4u && cmode <= 7u && !(col = a4_in(col_a, 4u * cnt))) return 0;
  if (nrm_on && a4_vec_bytes(3, nmode) && !(nrm = a4_in(nrm_a, 12u * cnt))) return 0;
  if (!(pos = a4_in(pos_a, 12u * cnt))) return 0;
  if (out_bytes) {
   if (out_bytes > 0x01000000u || !(o = (uint8_t *)psp_mem_ptr(out & PSP_ADDR_MASK, (uint32_t)out_bytes))) return 0;
   /* nothing the loop reads may be written by it */
   if (!a4_apart(out, out_bytes, list, 2ull * count) || !a4_apart(out, out_bytes, offs_a, 6) ||
       !a4_apart(out, out_bytes, pos_a, 12u * cnt) || (bone && !a4_apart(out, out_bytes, bone_a, 4u * cnt)) ||
       (wts && !a4_apart(out, out_bytes, wts_a, 16u * cnt)) || (uv && !a4_apart(out, out_bytes, uv_a, 8u * cnt)) ||
       (col && !a4_apart(out, out_bytes, col_a, 4u * cnt)) || (nrm && !a4_apart(out, out_bytes, nrm_a, 12u * cnt)) ||
       !a4_apart(out, out_bytes, inst, 0x3Cu)) return 0;
  }
 }
 A4_ENTER(0x08955BF0u); a4_count(A4_PACK);
 const uint32_t ra = r_ra, sp = r_sp; r_sp = sp - 176u;
 A4_CALL(089921F4, 0x08955C48u, 0x08955BF0u);
 const uint32_t mtx = r_v0;
 if (!mtx) { r_sp = sp; r_ra = ra; r_v0 = 0; return 1; }
 r_a0 = mtx; r_a1 = a4_w(inst + 0x38u); A4_CALL(08991E84, 0x08955C60u, 0x08955BF0u);
 float M[16]; a4_get(M, mtx);
#ifdef A4_NEON
 const float32x4_t m0 = vld1q_f32(M), m1 = vld1q_f32(M + 4), m2 = vld1q_f32(M + 8), m3 = vld1q_f32(M + 12);
#endif
 for (uint32_t i = 0; i < count; i++, o += stride) {
  uint16_t ix; memcpy(&ix, idx + 2u * i, 2);
  if (wmode == 1u) {
   const uint8_t *bb = bone + 4u * ix, *ww = wts + 16u * ix;
   uint8_t w[4];
   for (unsigned c = 0; c < 4; c++) w[c] = (uint8_t)a4_trunc(a4_f(ww + 4 * c) * 128.0f);
   for (unsigned s = 0; s < nslot; s++) {
    uint8_t v = 0;
    for (unsigned c = 0; c < 4; c++) if (w[c] && bb[c] == slot[s]) { v = w[c]; break; }
    o[o_w + s] = v;
   }
  } else if (wmode == 3u) {
   const uint8_t *bb = bone + 4u * ix, *ww = wts + 16u * ix;
   for (unsigned s = 0; s < nslot; s++) {
    float v = 0.0f;
    for (unsigned c = 0; c < 4; c++) { const float x = a4_f(ww + 4 * c); if (x != 0.0f && bb[c] == slot[s]) { v = x; break; } }
    memcpy(o + o_w + 4u * s, &v, 4);
   }
  }
  if (uv) a4_vec(o + o_uv, uv + 8u * ix, 2, umode);
  if (col) a4_colour(o + o_col, col + 4u * ix, cmode);
  if (nrm) a4_vec(o + o_nrm, nrm + 12u * ix, 3, nmode);
  const uint8_t *pp = pos + 12u * ix;
  float p[4];
#ifdef A4_NEON
  float32x4_t x = vmulq_f32(m0, vdupq_n_f32(a4_f(pp)));
  x = vaddq_f32(x, vmulq_f32(m1, vdupq_n_f32(a4_f(pp + 4))));
  x = vaddq_f32(x, vmulq_f32(m2, vdupq_n_f32(a4_f(pp + 8))));
  vst1q_f32(p, vaddq_f32(x, m3));
#else
  {
   const float px = a4_f(pp), py = a4_f(pp + 4), pz = a4_f(pp + 8);
   for (unsigned c = 0; c < 3; c++) p[c] = ((px * M[c] + py * M[4 + c]) + pz * M[8 + c]) + M[12 + c];
  }
#endif
  if (pmode == 1u) for (unsigned c = 0; c < 3; c++) o[o_pos + c] = (uint8_t)a4_trunc(p[c]);
  else if (pmode == 2u) for (unsigned c = 0; c < 3; c++) a4_h(o + o_pos + 2u * c, a4_trunc(p[c]));
  else if (pmode == 3u) memcpy(o + o_pos, p, 12);
 }
 if (out_bytes) psp_mem_mark_write(out & PSP_ADDR_MASK, (uint32_t)out_bytes);
 a4_stat[A4_PACK_VERTS] += count;
 r_a0 = mtx; A4_CALL(089921B8, 0x089560F4u, 0x08955BF0u);
 r_sp = sp; r_ra = ra; r_v0 = 1;
 return 1;
}

/* ---- wrapper entries: guest ABI in, 1 = handled ---- */
static __attribute__((unused)) int a4_08951530(void) {
 if (!SHO_A4_PALETTE_NATIVE) return 0;
 if (a4_palette()) return 1;
 a4_count(A4_PAL_GUEST); return 0;
}
static __attribute__((unused)) int a4_08955BF0(void) {
 if (!SHO_A4_PACK_NATIVE) return 0;
 if (a4_pack()) return 1;
 a4_count(A4_PACK_GUEST); return 0;
}
