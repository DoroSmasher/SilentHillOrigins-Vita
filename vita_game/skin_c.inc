/* Fable fab34 group C: the skinned-atomic render callback and its state
 * flushes as native C (prepare_skin_c.py, gate SHO_SKIN_C_NATIVE).
 *
 * 0896E108  AllInOne atomic render callback: instance (callback table
 *           T[0..5], 9 arguments), resource LRU relink, T[6] lighting
 *           gate, T[7] lighting (0896E3E0), the frame's LTM pushed on the
 *           matrix stack (0898A1E8 / 0898A92C / 0898A8EC), T[8] render.
 * 0898A534  flush of the dirty matrix-stack tops (view 3F4, projection and
 *           world 99C, texture) plus the debug record at 08CF82C0.
 * 0897E100  render-state dirty flush (08D8B3F8 flags) and its 14 workers:
 *           texture/CLUT/mip, wrap, filter, blend, front face, fog, depth
 *           mask, alpha/stencil func/op, shade model, enable/disable caches.
 * 0896E3E0  per-atomic lighting: world lights (08969EE8: directional via
 *           0896A2C0, ambient sum to 08D8D3F0/3E0), then the sector's
 *           local lights in range (0896A09C -> 0896A2C0 / 0896A1F4),
 *           08969D9C turns off the lights no longer used, 08969E4C the
 *           lighting enable.
 * 0894DF94  MatFX atomic render (per-mesh effect dispatch, the dual pass
 *           with its render-state save/restore).
 * 0898A1E8 / 0898A8EC  matrix stack push / pop.  08950E10 / 08950CD4  the
 *           skin plugin getters.
 *
 * Callees not ported here are called through their guest wrappers
 * (psp_func_X / psp_dispatch) with the EABI arguments, so the libgu leaves
 * keep their ngu hooks and the other groups' ports plug in. Guest memory is
 * used only where a callee takes a pointer (the 9th instance argument, the
 * LTM handed to 0898A92C, light vectors, render-state slots): a small frame
 * below sp. The VFPU registers the original leaves as inputs for the mesh
 * code (0894DF94: v0 = ambient, S403 = 255, S703 = 1/255; the pushed LTM
 * rows in M000) are set the same way. Floats: the same single operations
 * in the same order (ffp-contract off).
 *
 * Shadow (SHO_SKIN_C_SHADOW, tests/skin_c_shadow_lockstep.py): the native
 * version runs, every guest granule it wrote is saved and restored from a
 * mirror of guest memory, the original runs over the same state, and the
 * bytes both wrote (below the entry sp excluded), v0 and the callee-saved
 * registers are compared. Inside a shadowed call the ported functions run
 * native in the native pass and original in the original pass. */
#ifdef __clang__
#pragma clang fp contract(off)   /* the desktop lockstep compiles batches without -ffp-contract=off */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/mem.h>
#pragma GCC diagnostic ignored "-Wunused-function"

/* Fable street-fix, group atomic. 0 = the path before it; the shadow build runs
 * with both 0 (it compares GE words).
 *  SHO_FIX_SCN_DEAD_GE no TexFlush word in the texture flush (reader census:
 *    skin_b.inc, SHO_FIX_SKB_DEAD_GE).
 *  SHO_FIX_SCN_HOST    0897E100 and 0896E108 on host structures: one pointer to
 *    the render-state block 08D8B3F8 and one per object, libgu leaves called
 *    as their ngu entries. The state block keeps every word and dirty bit as
 *    before: the render-state functions and the mesh code read it. */
#ifndef SHO_FIX_SCN_DEAD_GE
#define SHO_FIX_SCN_DEAD_GE 1
#endif
#ifndef SHO_FIX_SCN_HOST
#define SHO_FIX_SCN_HOST 1
#endif

enum { SCN_E108, SCN_A534, SCN_E100, SCN_E3E0, SCN_9EE8, SCN_DF94, SCN_A1E8, SCN_A8EC, SCN_0E10, SCN_0CD4, SCN_A2C0, SCN_N };

/* ---- guest access ---------------------------------------------------- */
static inline uint32_t scn_r32(uint32_t a) { const void *p = psp_mem_read_ptr(a, 4); uint32_t v = 0; if (p) memcpy(&v, p, 4); return v; }
static inline uint32_t scn_r16(uint32_t a) { const void *p = psp_mem_read_ptr(a, 2); uint16_t v = 0; if (p) memcpy(&v, p, 2); return v; }
static inline uint32_t scn_r8(uint32_t a) { const uint8_t *p = (const uint8_t *)psp_mem_read_ptr(a, 1); return p ? *p : 0u; }
static inline float scn_rf(uint32_t a) { uint32_t b = scn_r32(a); float f; memcpy(&f, &b, 4); return f; }
static inline void scn_w32(uint32_t a, uint32_t v) { void *p = psp_mem_ptr(a, 4); if (p) { memcpy(p, &v, 4); psp_mem_mark_write(a, 4); } }
static inline void scn_w16(uint32_t a, uint32_t v) { void *p = psp_mem_ptr(a, 2); if (p) { uint16_t h = (uint16_t)v; memcpy(p, &h, 2); psp_mem_mark_write(a, 2); } }
static inline void scn_wf(uint32_t a, float f) { uint32_t b; memcpy(&b, &f, 4); scn_w32(a, b); }
static inline uint32_t scn_fbits(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }
static inline float scn_bitsf(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
static void scn_read16w(uint32_t a, uint32_t w[16]) {
 const void *p = psp_mem_read_ptr(a, 64);
 if (p) memcpy(w, p, 64); else for (unsigned i = 0; i < 16; i++) w[i] = scn_r32(a + 4u * i);
}
static void scn_write_block(uint32_t a, const void *src, uint32_t n) {
 void *p = psp_mem_ptr(a, n);
 if (p) { memcpy(p, src, n); psp_mem_mark_write(a, n); return; }
 const uint8_t *s = (const uint8_t *)src;
 for (uint32_t i = 0; i < n; i += 4) { uint32_t v; memcpy(&v, s + i, 4); scn_w32(a + i, v); }
}

/* ---- calls into guest code (EABI: a0..a3, t0..t3, f12..) -------------- */
/* Fable A3: profiler tags. A guest callee publishes itself in sho_prof_fn and
 * does not take it back; the native caller does (SCN_TAGS, default on), and
 * each native body publishes its own address (SCN_WRAP). Without this the
 * ~1 kHz sampler charged the lighting of 0896E3E0 to 0896C14C (T[6], the
 * last guest call before it) and its light loop to 0895AB4C (fab41 prof.log:
 * 2.1% and 1.1% of guest samples), and no skin C function ever appeared. */
#ifndef SCN_TAGS
#define SCN_TAGS 1
#endif
#if SCN_TAGS
extern volatile uint32_t sho_prof_fn;
#define SCN_TAG_SAVE() const uint32_t scn_tag_owner = sho_prof_fn
#define SCN_TAG_BACK() (sho_prof_fn = scn_tag_owner)
#else
#define SCN_TAG_SAVE() ((void)0)
#define SCN_TAG_BACK() ((void)0)
#endif
#define SCN_CALL(fn, ret) do { SCN_TAG_SAVE(); r_ra = (ret); psp_func_##fn(); SCN_TAG_BACK(); } while (0)
static inline void scn_jalr(uint32_t target, uint32_t ret) { SCN_TAG_SAVE(); r_ra = ret; psp_dispatch(target); SCN_TAG_BACK(); }

/* ---- globals ----------------------------------------------------------- */
#define SCN_GS        0x08D8B3F8u   /* render-state block, word 0 = dirty flags */
#define SCN_GE_LIST   0x08D8BA7Cu
#define SCN_MS_INDEX  0x08D8D494u
#define SCN_MS_TOP    0x08D8D498u   /* 4 stack tops: projection, view, world(2), texture(3)... */
#define SCN_MS_DIRTY  0x08D8D4A8u
#define SCN_RECORD    0x08CF82C0u
#define SCN_RW        0x08CF8634u
#define SCN_RW_OFF    0x08D8D470u
#define SCN_FLAGS298  0x08CF8298u
#define SCN_AMB       0x08D8D3F0u   /* ambient r g b w (floats) */
#define SCN_AMB_RGBA  0x08D8D3E0u
#define SCN_AMB_ON    0x08D8D47Cu
#define SCN_L_PLUGIN  0x08D856B0u
#define SCN_L_MAX     0x08D856B4u
#define SCN_L_COUNT   0x08D856BCu
#define SCN_L_USED    0x08D856C0u
#define SCN_L_PREV    0x08D856C4u
#define SCN_CAM       0x08D8B580u   /* camera origin, subtracted from world positions */
static inline uint32_t scn_gs(uint32_t off) { return scn_r32(SCN_GS + off); }
static inline void scn_gs_w(uint32_t off, uint32_t v) { scn_w32(SCN_GS + off, v); }
static inline void scn_gs_clear(uint32_t mask) { scn_gs_w(0, scn_gs(0) & ~mask); }
static inline void scn_ge_words(const uint32_t w[4]) {
 const uint32_t at = scn_r32(SCN_GE_LIST);
 scn_w32(SCN_GE_LIST, at + 16u);
 scn_write_block(at, w, 16);
}

/* ---- shared state (one definition, in the batch of 0898A534) ----------- */
#if defined(SHO_SKIN_C_SHADOW)
#ifdef SCN_OWNER
#define SCN_GLOBAL
#else
#define SCN_GLOBAL extern
#endif
SCN_GLOBAL int scn_pass;   /* 0 top level, 1 native pass of a shadow, 2 original pass */
SCN_GLOBAL uint32_t scn_vdiff[SCN_N][4];   /* union of differing VFPU registers (bit per v[i]) */
SCN_GLOBAL unsigned long long scn_stat[SCN_N][6];   /* checked, mismatched, native in pass, vfpu differs, bytes, stale granules */
void scn_shadow(int idx, int (*native)(void), void (*original)(void), int value);
#ifndef SCN_SHADOW_SKIP
#define SCN_SHADOW_SKIP 0u   /* bit per function: run the original at top level (coverage of the callees inside it) */
#endif
#define SCN_WRAP(idx, native, original, value) do { \
  if (scn_pass == 2) { original(); return; } \
  if (scn_pass == 1) { scn_stat[idx][2]++; if (!native()) original(); return; } \
  if (SCN_SHADOW_SKIP & (1u << (idx))) { original(); return; } \
  scn_shadow(idx, native, original, value); } while (0)
#elif SCN_TAGS
static const uint32_t scn_tag[SCN_N] = { 0x0896E108u, 0x0898A534u, 0x0897E100u, 0x0896E3E0u, 0x08969EE8u, 0x0894DF94u,
 0x0898A1E8u, 0x0898A8ECu, 0x08950E10u, 0x08950CD4u, 0x0896A2C0u };   /* SCN_E108..SCN_A2C0 order */
#define SCN_WRAP(idx, native, original, value) do { SCN_TAG_SAVE(); sho_prof_fn = scn_tag[idx]; if (!native()) original(); SCN_TAG_BACK(); } while (0)
#else
#define SCN_WRAP(idx, native, original, value) do { if (!native()) original(); } while (0)
#endif

/* 08976CA0: the frame's LTM (frame + 0x50), syncing a dirty hierarchy first. */
static uint32_t scn_ltm(uint32_t frame, uint32_t ret) {
 const uint32_t root = scn_r32(frame + 160u);
 if (scn_r8(root + 3u) & 1u) { r_a0 = root; SCN_CALL(08979EB8, ret); }
 return frame + 80u;
}

/* ======================================================================
 * matrix stack: 0898A1E8 push, 0898A8EC pop, 0898A534 flush
 * ==================================================================== */
static __attribute__((unused)) int scn_0898A1E8(void) {
 const uint32_t slot = SCN_MS_TOP + scn_r32(SCN_MS_INDEX) * 4u;
 const uint32_t top = scn_r32(slot);
 uint32_t m[16];
 scn_w32(slot, top + 64u);
 scn_read16w(top, m);
 scn_write_block(top + 64u, m, 64);
 return 1;
}
static __attribute__((unused)) int scn_0898A8EC(void) {
 const uint32_t index = scn_r32(SCN_MS_INDEX), slot = SCN_MS_TOP + index * 4u;
 const uint32_t dirty = scn_r32(SCN_MS_DIRTY);
 scn_w32(slot, scn_r32(slot) - 64u);
 scn_w32(SCN_MS_DIRTY, dirty | (1u << (index & 31u)));
 return 1;
}
/* The debug record: 80-byte entries, kind then the 64-byte matrix at +16. */
static void scn_record(uint32_t kind, uint32_t matrix) {
 uint32_t at = scn_r32(SCN_RECORD);
 if (!at) return;
 at += 80u;
 scn_w32(SCN_RECORD, at);
 scn_w32(at, kind);
 uint32_t m[16];
 scn_read16w(matrix, m);
 scn_write_block(at + 16u, m, 64);
}
static __attribute__((unused)) int scn_0898A534(void) {
 const uint32_t ra = r_ra;
 if (scn_r32(SCN_MS_DIRTY) & 4u) {   /* world: camera-relative */
  r_a0 = 2; r_a1 = scn_r32(SCN_MS_TOP + 8u); SCN_CALL(0898A3F4, 0x0898A56Cu);
  scn_record(1, scn_r32(SCN_MS_TOP + 8u));
 }
 if (scn_r32(SCN_MS_DIRTY) & 2u) {   /* view */
  r_a0 = 1; r_a1 = scn_r32(SCN_MS_TOP + 4u); SCN_CALL(0898A99C, 0x0898A638u);
  scn_record(2, scn_r32(SCN_MS_TOP + 4u));
 }
 if (scn_r32(SCN_MS_DIRTY) & 1u) {   /* projection */
  r_a0 = 0; r_a1 = scn_r32(SCN_MS_TOP); SCN_CALL(0898A99C, 0x0898A6D4u);
  scn_record(3, scn_r32(SCN_MS_TOP));
 }
 if (scn_r32(SCN_MS_DIRTY) & 8u) {   /* texture */
  r_a0 = 3; r_a1 = scn_r32(SCN_MS_TOP + 12u); SCN_CALL(0898A99C, 0x0898A7CCu);
 }
 scn_w32(SCN_MS_DIRTY, 0);
 r_ra = ra;
 return 1;
}

/* ======================================================================
 * 0897E100: render-state dirty flush
 * ==================================================================== */
/* sceGuEnable/Disable(state) through the cached on flag at `on`. */
static void scn_gu_state(uint32_t state, uint32_t on, int want, uint32_t ret) {
 if (want) { if (!scn_gs(on)) { r_a0 = scn_gs(state); SCN_CALL(0898255C, ret); scn_gs_w(on, 1); } }
 else if (scn_gs(on)) { r_a0 = scn_gs(state); SCN_CALL(08982578, ret); scn_gs_w(on, 0); }
}
/* 089801DC: texture image(s) per mip level, CLUT, texture mode, flush. */
static void scn_texture(void) {
 const uint32_t tex = scn_gs(4);
 if (!tex) {
  r_a0 = scn_gs(188); SCN_CALL(08982578, 0x0898040Cu); scn_gs_w(192, 0);
  scn_gs_clear(1);
  return;
 }
 const uint32_t raster = tex + scn_r32(0x08D8CBC0u);
 const uint32_t bits = (scn_r8(tex + 35u) & 0xFFu) << 8;
 uint32_t levels = 1;
 if (bits & 0x8000u) {
  const uint32_t size = scn_r32(tex + 12u);
  levels = size == 0x200u ? 6u : size == 0x100u ? 5u : size == 0x80u ? 4u : size == 0x40u ? 3u : size == 0x20u ? 2u : 1u;
 }
 for (uint32_t i = 0; i < levels; i++) {
  const uint32_t w = scn_r32(raster + 8u * i);
  r_a0 = i; r_a1 = w & 0x3FFu; r_a2 = (w >> 10) & 0x3FFu; r_a3 = (w >> 20) & 0x3FFu; r_t0 = scn_r32(raster + 8u * i + 4u);
  SCN_CALL(08982D04, 0x08980374u);
 }
 const uint32_t clut = bits & 0x6000u;
 if (clut) {
  uint32_t a = (clut >> 13) & 0xFFFFu;
  a = (a | ((a & 1u) << 5)) & 0x22u;
  r_a0 = a; r_a1 = scn_r32(tex + 8u); SCN_CALL(08982DA0, 0x089803C8u);
 }
 r_a0 = scn_r32(raster + 80u); r_a1 = levels - 1u; r_a2 = 0; r_a3 = scn_r32(raster + 84u); SCN_CALL(08982E10, 0x089803DCu);
#if !SHO_FIX_SCN_DEAD_GE
 SCN_CALL(08982E48, 0x089803E4u);
#endif
 r_a0 = scn_gs(188); SCN_CALL(0898255C, 0x089803ECu); scn_gs_w(192, 1);
 scn_gs_clear(1);
}
static inline uint32_t scn_wrap_bit(uint32_t v) { return (((v >> 1) & v) | (v >> 2)) & 1u; }
#if SHO_FIX_SCN_HOST
#include "ngu_calls.h"
#define SCN_GS_BYTES 380u
static const uint8_t scn_zero[128] __attribute__((aligned(4)));
static inline uint32_t scn_ld(const void *p, uint32_t o) { uint32_t v; memcpy(&v, (const uint8_t *)p + o, 4); return v; }
static inline uint32_t scn_ld16(const void *p, uint32_t o) { uint16_t v; memcpy(&v, (const uint8_t *)p + o, 2); return v; }
static inline void scn_st(void *p, uint32_t o, uint32_t v) { memcpy((uint8_t *)p + o, &v, 4); }
/* a guest object for reading, n = the end of the last field used (<= 128): unmapped reads as zero, as scn_r32 */
static inline const uint8_t *scn_obj(uint32_t a, uint32_t n) { const uint8_t *p = (const uint8_t *)psp_mem_read_ptr(a, n); return p ? p : scn_zero; }
static inline void scn_done(uint8_t *gs, uint32_t mask) { scn_st(gs, 0u, scn_ld(gs, 0u) & ~mask); }
/* sceGuEnable/Disable: state n is ngu_set_enable(n) except 2, 20, 21 (skin_b.inc skb_gu_native) */
static inline void scn_gu_enable(uint32_t state, int on, uint32_t ret) {
 if (state < 20u && state != 2u) { ngu_set_enable((int)state, on); return; }
 r_a0 = state;
 if (on) SCN_CALL(0898255C, ret); else SCN_CALL(08982578, ret);
}
/* the cached on flag at `on` against `want`; state number at `state` */
static inline void scn_gu_flag(uint8_t *gs, uint32_t state, uint32_t on, int want, uint32_t ret) {
 if (want) { if (!scn_ld(gs, on)) { scn_gu_enable(scn_ld(gs, state), 1, ret); scn_st(gs, on, 1u); } }
 else if (scn_ld(gs, on)) { scn_gu_enable(scn_ld(gs, state), 0, ret); scn_st(gs, on, 0u); }
}
/* 089801DC: raster at gs+4 into the texture state */
static void scn_flush_texture(uint8_t *gs) {
 const uint32_t raster = scn_ld(gs, 4u);
 if (!raster) {
  scn_gu_enable(scn_ld(gs, 188u), 0, 0x0898040Cu); scn_st(gs, 192u, 0u);
  scn_done(gs, 1u);
  return;
 }
 const uint8_t *r = scn_obj(raster, 36u), *pv = scn_obj(raster + scn_r32(0x08D8CBC0u), 88u);
 const uint32_t bits = (uint32_t)r[35] << 8;
 uint32_t levels = 1;
 if (bits & 0x8000u) {
  const uint32_t size = scn_ld(r, 12u);
  levels = size == 0x200u ? 6u : size == 0x100u ? 5u : size == 0x80u ? 4u : size == 0x40u ? 3u : size == 0x20u ? 2u : 1u;
 }
 for (uint32_t i = 0; i < levels; i++) {
  const uint32_t w = scn_ld(pv, 8u * i);
  ngu_tex_image((int)i, (int)(w & 0x3FFu), (int)((w >> 10) & 0x3FFu), (w >> 20) & 0x3FFu, scn_ld(pv, 8u * i + 4u));
 }
 const uint32_t clut = bits & 0x6000u;
 if (clut) {
  const uint32_t a = (clut >> 13) & 0xFFFFu;
  ngu_clut_load((int)((a | ((a & 1u) << 5)) & 0x22u), scn_ld(r, 8u));
 }
 ngu_tex_mode((int)scn_ld(pv, 80u), (int)(levels - 1u), 0, (int)scn_ld(pv, 84u));
 scn_gu_enable(scn_ld(gs, 188u), 1, 0x089803ECu); scn_st(gs, 192u, 1u);
 scn_done(gs, 1u);
}
/* 0897E100 from the dirty flags f: each group sends its state to ngu and
 * clears its bits; the same groups in the same order as the guest function */
static void scn_flush(uint8_t *gs, uint32_t f) {
 if (f & 1u) scn_flush_texture(gs);
 if (f & 0xEu) {
  const uint32_t u = scn_wrap_bit(scn_ld(gs, 12u)), v = scn_wrap_bit(scn_ld(gs, 16u));
  ngu_tex_wrap((int)u, (int)v);
  scn_st(gs, 304u, u); scn_st(gs, 308u, v); scn_done(gs, 0xEu);
 }
 if (f & 0x100u) {
  const uint32_t mode = scn_ld(gs, 36u);
  const uint32_t a = mode < 3u ? mode - 1u : mode + 1u, b = ~mode & 1u;
  ngu_tex_filter((int)a, (int)b);
  scn_st(gs, 312u, a); scn_st(gs, 316u, b); scn_done(gs, 0x100u);
 }
 if (!scn_ld(gs, 0u)) return;
 if (f & 0x600u) {
  if (scn_ld(gs, 0u) & 0x200u) {
   const uint32_t i = scn_ld(gs, 40u) * 4u, fix = scn_r32(0x089ECBD0u + i), fn = scn_r32(0x089ECBA0u + i);
   scn_st(gs, 344u, fix); scn_st(gs, 336u, fn);
   ngu_blend_fix(0, fix);
  }
  if (scn_ld(gs, 0u) & 0x400u) {
   const uint32_t i = scn_ld(gs, 44u) * 4u, fix = scn_r32(0x089ECBD0u + i), fn = scn_r32(0x089ECBA0u + i);
   scn_st(gs, 348u, fix); scn_st(gs, 340u, fn);
   ngu_blend_fix(1, fix);
  }
  ngu_blend_func((int)scn_ld(gs, 332u), (int)scn_ld(gs, 336u), (int)scn_ld(gs, 340u));
  scn_done(gs, 0x600u);
 }
 if (f & 0x20000u) {
  const int32_t mode = (int32_t)scn_ld(gs, 72u);
  if (mode == 1) scn_gu_flag(gs, 156u, 160u, 0, 0x0897E7C8u);
  else if (mode == 2 || mode == 3) { ngu_front_face(mode - 2); scn_gu_flag(gs, 156u, 160u, 1, 0x0897E7F4u); }
  scn_done(gs, 0x20000u);
 }
 if (f & 0x1E000u) {
  if (scn_ld(gs, 56u)) {
   const uint32_t c = scn_ld(gs, 60u), src = scn_r32(0x08D8D480u);
   ngu_fog(scn_rf(src + 136u), scn_rf(src + 132u), (c & 0xFF00FF00u) | ((c & 0xFF0000u) >> 16) | ((c & 0xFFu) << 16));
   scn_gu_flag(gs, 172u, 176u, 1, 0x0897E700u);
  } else scn_gu_flag(gs, 172u, 176u, 0, 0x0897E728u);
  scn_done(gs, 0x1E000u);
 }
 if (f & 0x20u) { scn_gu_flag(gs, 124u, 128u, scn_ld(gs, 24u) != 0u, 0x0897E3A0u); scn_done(gs, 0x20u); }
 if (f & 0x80u) { ngu_depth_mask(scn_ld(gs, 32u) ? 0 : 0xFFFF); scn_done(gs, 0x80u); }
 if (f & 0x800u) { scn_gu_flag(gs, 148u, 152u, scn_ld(gs, 48u) != 0u, 0x0897E64Cu); scn_done(gs, 0x800u); }
 if (f & 0xC000000u) {
  ngu_alpha_func((int)scn_r32(0x089ECC48u + scn_ld(gs, 108u) * 4u), (int)scn_ld(gs, 112u), 0xFF);
  scn_done(gs, 0xC000000u);
 }
 if (f & 0x40000u) { scn_gu_flag(gs, 140u, 144u, scn_ld(gs, 76u) != 0u, 0x0897E890u); scn_done(gs, 0x40000u); }
 if (f & 0x1C00000u) {
  const uint32_t g = scn_ld(gs, 0u);
  if (g & 0x400000u) scn_st(gs, 352u, scn_r32(0x089ECC24u + scn_ld(gs, 92u) * 4u));
  if (g & 0x800000u) scn_st(gs, 356u, scn_ld(gs, 96u) & 0xFFu);
  if (g & 0x1000000u) scn_st(gs, 360u, scn_ld(gs, 100u) & 0xFFu);
  ngu_stencil_func((int)scn_ld(gs, 352u), (int)scn_ld(gs, 356u), (int)scn_ld(gs, 360u));
  scn_done(gs, 0x1C00000u);
 }
 if (f & 0x380000u) {
  const uint32_t g = scn_ld(gs, 0u);
  if (g & 0x80000u) scn_st(gs, 364u, scn_r32(0x089ECC00u + scn_ld(gs, 80u) * 4u));
  if (g & 0x100000u) scn_st(gs, 368u, scn_r32(0x089ECC00u + scn_ld(gs, 84u) * 4u));
  if (g & 0x200000u) scn_st(gs, 372u, scn_r32(0x089ECC00u + scn_ld(gs, 88u) * 4u));
  ngu_stencil_op((int)scn_ld(gs, 364u), (int)scn_ld(gs, 368u), (int)scn_ld(gs, 372u));
  scn_done(gs, 0x380000u);
 }
 if (f & 0x2000000u) scn_done(gs, 0x2000000u);
 if (f & 0x40u) {
  const int32_t mode = (int32_t)scn_ld(gs, 28u);
  if (mode == 1 || mode == 2) ngu_shade_model(mode - 1);
  scn_done(gs, 0x40u);
 }
 if (f & 0x10u) scn_done(gs, 0x10u);
 if (f & 0x1000u) scn_done(gs, 0x1000u);
}
#endif
static __attribute__((unused)) int scn_0897E100(void) {
#if SHO_FIX_SCN_HOST
 {
  uint8_t *gs = (uint8_t *)psp_mem_ptr(SCN_GS, SCN_GS_BYTES);
  if (gs) {
   const uint32_t dirty = scn_ld(gs, 0u);
   if (dirty) {
    const uint32_t keep_ra = r_ra;
    scn_flush(gs, dirty);
    psp_mem_mark_write(SCN_GS, SCN_GS_BYTES);
    r_ra = keep_ra;
   }
   return 1;
  }
 }
#endif
 const uint32_t ra = r_ra;
 const uint32_t f = scn_gs(0);
 if (!f) return 1;
 if (f & 1u) scn_texture();
 if (f & 0xEu) {   /* 0897E2E0 texture wrap */
  const uint32_t u = scn_wrap_bit(scn_gs(12)), v = scn_wrap_bit(scn_gs(16));
  r_a0 = u; r_a1 = v; SCN_CALL(08982CA8, 0x0897E330u);
  scn_gs_w(304, u); scn_gs_w(308, v); scn_gs_clear(0xEu);
 }
 if (f & 0x100u) {   /* 0897E4BC texture filter */
  const uint32_t mode = scn_gs(36);
  const uint32_t a = mode < 3u ? mode - 1u : mode + 1u, b = ~mode & 1u;
  r_a0 = a; r_a1 = b; SCN_CALL(08982CD4, 0x0897E508u);
  scn_gs_w(312, a); scn_gs_w(316, b); scn_gs_clear(0x100u);
 }
 if (!scn_gs(0)) { r_ra = ra; return 1; }
 if (f & 0x600u) {   /* 0897E540 blend */
  if (scn_gs(0) & 0x200u) {
   const uint32_t i = scn_gs(40) * 4u, fix = scn_r32(0x089ECBD0u + i), fn = scn_r32(0x089ECBA0u + i);
   scn_gs_w(344, fix); scn_gs_w(336, fn);
   r_a0 = fix; SCN_CALL(08981D60, 0x0897E59Cu);
  }
  if (scn_gs(0) & 0x400u) {
   const uint32_t i = scn_gs(44) * 4u, fix = scn_r32(0x089ECBD0u + i), fn = scn_r32(0x089ECBA0u + i);
   scn_gs_w(348, fix); scn_gs_w(340, fn);
   r_a0 = fix; SCN_CALL(08981D88, 0x0897E5E4u);
  }
  r_a0 = scn_gs(332); r_a1 = scn_gs(336); r_a2 = scn_gs(340); SCN_CALL(08981D30, 0x0897E5F0u);
  scn_gs_clear(0x600u);
 }
 if (f & 0x20000u) {   /* 0897E758 cull: front face + enable */
  const int32_t mode = (int32_t)scn_gs(72);
  if (mode == 1) scn_gu_state(156, 160, 0, 0x0897E7C8u);
  else if (mode == 2 || mode == 3) {
   r_a0 = (uint32_t)(mode - 2); SCN_CALL(08982968, mode == 2 ? 0x0897E7E0u : 0x0897E810u);
   scn_gu_state(156, 160, 1, 0x0897E7F4u);
  }
  scn_gs_clear(0x20000u);
 }
 if (f & 0x1E000u) {   /* 0897E690 fog */
  if (scn_gs(56)) {
   const uint32_t c = scn_gs(60), src = scn_r32(0x08D8D480u);
   r_a0 = (c & 0xFF00FF00u) | ((c & 0xFF0000u) >> 16) | ((c & 0xFFu) << 16);
   psp_cpu.f[12] = scn_rf(src + 136u); psp_cpu.f[13] = scn_rf(src + 132u);
   SCN_CALL(089826E0, 0x0897E6F0u);
   scn_gu_state(172, 176, 1, 0x0897E700u);
  } else scn_gu_state(172, 176, 0, 0x0897E728u);
  scn_gs_clear(0x1E000u);
 }
 if (f & 0x20u) { scn_gu_state(124, 128, scn_gs(24) != 0, 0x0897E3A0u); scn_gs_clear(0x20u); }   /* 0897E370 */
 if (f & 0x80u) {   /* 0897E470 depth mask */
  r_a0 = scn_gs(32) ? 0u : 0xFFFFu; SCN_CALL(08983C10, 0x0897E49Cu);
  scn_gs_clear(0x80u);
 }
 if (f & 0x800u) { scn_gu_state(148, 152, scn_gs(48) != 0, 0x0897E64Cu); scn_gs_clear(0x800u); }   /* 0897E618 */
 if (f & 0xC000000u) {   /* 0897EA50 alpha func */
  r_a0 = scn_r32(0x089ECC48u + scn_gs(108) * 4u); r_a1 = scn_gs(112); r_a2 = 0xFF;
  SCN_CALL(08981DB0, 0x0897EA88u);
  scn_gs_clear(0xC000000u);
 }
 if (f & 0x40000u) { scn_gu_state(140, 144, scn_gs(76) != 0, 0x0897E890u); scn_gs_clear(0x40000u); }   /* 0897E85C */
 if (f & 0x1C00000u) {   /* 0897E8D8 stencil func */
  const uint32_t g = scn_gs(0);
  if (g & 0x400000u) scn_gs_w(352, scn_r32(0x089ECC24u + scn_gs(92) * 4u));
  if (g & 0x800000u) scn_gs_w(356, scn_gs(96) & 0xFFu);
  if (g & 0x1000000u) scn_gs_w(360, scn_gs(100) & 0xFFu);
  r_a0 = scn_gs(352); r_a1 = scn_gs(356); r_a2 = scn_gs(360); SCN_CALL(08983A10, 0x0897E95Cu);
  scn_gs_clear(0x1C00000u);
 }
 if (f & 0x380000u) {   /* 0897E984 stencil op */
  const uint32_t g = scn_gs(0);
  if (g & 0x80000u) scn_gs_w(364, scn_r32(0x089ECC00u + scn_gs(80) * 4u));
  if (g & 0x100000u) scn_gs_w(368, scn_r32(0x089ECC00u + scn_gs(84) * 4u));
  if (g & 0x200000u) scn_gs_w(372, scn_r32(0x089ECC00u + scn_gs(88) * 4u));
  r_a0 = scn_gs(364); r_a1 = scn_gs(368); r_a2 = scn_gs(372); SCN_CALL(08983A48, 0x0897EA28u);
  scn_gs_clear(0x380000u);
 }
 if (f & 0x2000000u) scn_gs_clear(0x2000000u);
 if (f & 0x40u) {   /* 0897E3EC shade model */
  const int32_t mode = (int32_t)scn_gs(28);
  if (mode == 1 || mode == 2) { r_a0 = (uint32_t)(mode - 1); SCN_CALL(08983A80, mode == 1 ? 0x0897E428u : 0x0897E448u); }
  scn_gs_clear(0x40u);
 }
 if (f & 0x10u) scn_gs_clear(0x10u);
 if (f & 0x1000u) scn_gs_clear(0x1000u);
 r_ra = ra;
 return 1;
}

/* 08950E10 / 08950CD4: skin plugin data of a geometry, the plugin's global. */
static __attribute__((unused)) int scn_08950E10(void) { r_v0 = scn_r32(r_a0 + scn_r32(0x08CF8088u)); return 1; }
static __attribute__((unused)) int scn_08950CD4(void) { r_v0 = scn_r32(0x08CF808Cu); return 1; }

/* ======================================================================
 * lighting: 0896E3E0, 08969EE8, 0896A2C0 and the small helpers
 * ==================================================================== */
/* trunc.w.s */
static inline uint32_t scn_trunc(float v) {
 if (v != v || v >= 2147483648.0f) return 0x7FFFFFFFu;
 if (v < -2147483648.0f) return 0x80000000u;
 return (uint32_t)(int32_t)v;
}
/* 0896A2C0: one light into GE light slot `slot`; v0 = 1. Vectors for the
 * callees: position (camera relative) at sp+0, direction at sp+12. */
static __attribute__((unused)) int scn_0896A2C0(void) {
 const uint32_t light = r_a0, slot = r_a1, ra = r_ra;
 uint32_t ltm = 0;
 float pos[3] = { 0.0f, 0.0f, 0.0f };
 if (scn_r32(light + 4u)) {
  r_a0 = scn_r32(light + 4u);
  ltm = scn_ltm(r_a0, 0x0896A308u);
  pos[0] = scn_rf(ltm + 48u); pos[1] = scn_rf(ltm + 52u); pos[2] = scn_rf(ltm + 56u);
 }
 const float k = 255.0f;
 const uint32_t r = scn_trunc(scn_rf(light + 24u) * k), g = scn_trunc(scn_rf(light + 28u) * k);
 const uint32_t b = scn_trunc(scn_rf(light + 32u) * k), a = scn_trunc(scn_rf(light + 36u) * k);
 const uint32_t color = ((g & 0xFFu) << 8 | (r & 0xFFu)) | ((a & 0xFFu) << 24 | (b & 0xFFu) << 16);
 const uint32_t type = scn_r8(light + 1u);
 uint32_t ambient = 0, diffuse = color;
 float scale;
 if (type == 2u) { scn_w32(SCN_AMB_ON, 0); ambient = color; diffuse = 0; scale = 0.0f; }
 else if (type == 1u) scale = 0.0f;
 else scale = 1.0f / scn_rf(light + 20u);
 pos[0] = pos[0] - scn_rf(SCN_CAM); pos[1] = pos[1] - scn_rf(SCN_CAM + 4u); pos[2] = pos[2] - scn_rf(SCN_CAM + 8u);
 const uint32_t plugin = light + scn_r32(SCN_L_PLUGIN);
 const float att1 = scn_rf(plugin + 8u) * scale, att2 = (scn_rf(plugin + 12u) * scale) * scale, att0 = scn_rf(plugin + 4u);
 const uint32_t sp = r_sp, frame = sp - 32u;
 r_sp = frame;
 scn_wf(frame, pos[0]); scn_wf(frame + 4u, pos[1]); scn_wf(frame + 8u, pos[2]);
 r_a0 = slot; r_a1 = ambient; SCN_CALL(08982990, 0x0896A470u);
 r_a0 = slot; r_a1 = diffuse; SCN_CALL(089829C4, 0x0896A47Cu);
 r_a0 = slot; psp_cpu.f[12] = att0; psp_cpu.f[13] = att1; psp_cpu.f[14] = att2; SCN_CALL(08982A2C, 0x0896A490u);
 if (type == 0x80u) {
  r_a0 = slot; r_a1 = 1; r_a2 = 2; r_a3 = frame; SCN_CALL(08982A94, 0x0896A4E0u);
  psp_cpu.f[12] = scn_bitsf(0x40490FDAu); SCN_CALL(088F932C, 0x0896A4F4u);
  r_a0 = slot; psp_cpu.f[13] = psp_cpu.f[0]; psp_cpu.f[12] = 0.0f; r_a1 = frame; SCN_CALL(08982B28, 0x0896A508u);
 } else if (type == 2u) {
  r_a0 = slot; r_a1 = 0; r_a2 = 1; r_a3 = frame; SCN_CALL(08982A94, 0x0896A4C0u);
 } else {
  /* the direction: minus the frame's at vector (0 without a frame: the
   * original reads unmapped low memory, which reads as 0 here as well) */
  scn_wf(frame + 12u, -scn_rf(ltm + 32u)); scn_wf(frame + 16u, -scn_rf(ltm + 36u)); scn_wf(frame + 20u, -scn_rf(ltm + 40u));
  if (type == 1u) { r_a0 = slot; r_a1 = 0; r_a2 = 2; r_a3 = frame + 12u; SCN_CALL(08982A94, 0x0896A550u); }
  else {
   const float exponent = type == 0x82u ? scn_rf(plugin) : 0.0f;
   r_a0 = slot; r_a1 = 2; r_a2 = 2; r_a3 = frame; SCN_CALL(08982A94, 0x0896A584u);
   r_a0 = light; SCN_CALL(0895DAD0, 0x0896A58Cu);
   psp_cpu.f[12] = psp_cpu.f[0]; SCN_CALL(088F932C, 0x0896A594u);
   r_a0 = slot; r_a1 = frame + 12u; psp_cpu.f[12] = exponent; psp_cpu.f[13] = psp_cpu.f[0]; SCN_CALL(08982B28, 0x0896A5A8u);
  }
 }
 r_sp = sp; r_ra = ra; r_v0 = 1;
 return 1;
}
static int scn_light(uint32_t light, uint32_t slot, uint32_t ret) {
 r_a0 = light; r_a1 = slot; r_ra = ret;
 psp_func_0896A2C0();
 return r_v0 != 0;
}
/* 0896A1F4: mark GE light `i` used and enable it. */
static void scn_light_on(uint32_t i, uint32_t ret) {
 scn_w32(SCN_L_USED, scn_r32(SCN_L_USED) | (1u << (i & 31u)));
 const uint32_t at = SCN_GS + i * 8u;
 if (!scn_r32(at + 208u)) { r_a0 = scn_r32(at + 204u); SCN_CALL(0898255C, ret); }
 scn_w32(at + 208u, 1);
}
/* 08969E4C: lighting on when asked and a light or the ambient is in use. */
static void scn_lighting(uint32_t on, uint32_t mask, uint32_t ret) {
 scn_w32(SCN_AMB_ON, scn_r32(SCN_AMB_ON) & mask);
 if (on && (scn_r32(SCN_L_USED) | scn_r32(SCN_AMB_ON))) scn_gu_state(196, 200, 1, ret);
 else scn_gu_state(196, 200, 0, ret);
}
/* 08969EE8: the world's lights matching `mask`: directional ones (type 1)
 * into GE slots, ambient ones (type 2) summed; v0 = any matched (0 when a
 * slot setup failed). */
static int scn_world_lights(uint32_t mask, uint32_t ret) {
 const uint32_t world = scn_r32(scn_r32(SCN_RW) + 4u), head = world + 60u;
 scn_wf(SCN_AMB + 8u, 0.0f); scn_wf(SCN_AMB + 4u, 0.0f); scn_wf(SCN_AMB, 0.0f); scn_wf(SCN_AMB + 12u, 1.0f);
 scn_w32(SCN_AMB_RGBA, 0); scn_w32(SCN_AMB_ON, 0); scn_w32(SCN_L_COUNT, 0); scn_w32(SCN_L_USED, 0);
 int any = 0;
 for (uint32_t link = scn_r32(head); link != head; link = scn_r32(link)) {
  const uint32_t light = link - 52u;
  if (!light || !(scn_r8(light + 2u) & mask)) continue;
  const uint32_t type = scn_r8(light + 1u);
  if (type == 1u) {
   if (!scn_light(light, scn_r32(SCN_L_COUNT), ret)) return 0;
   const uint32_t slot = scn_r32(SCN_L_COUNT);
   scn_w32(SCN_L_COUNT, slot + 1u);
   scn_light_on(slot, 0x08969FD4u);
  } else if (type == 2u) {
   scn_wf(SCN_AMB, scn_rf(SCN_AMB) + scn_rf(light + 24u));
   scn_wf(SCN_AMB + 4u, scn_rf(SCN_AMB + 4u) + scn_rf(light + 28u));
   scn_w32(SCN_AMB_ON, 1);
   scn_wf(SCN_AMB + 8u, scn_rf(SCN_AMB + 8u) + scn_rf(light + 32u));
  }
  any = 1;
 }
 if (scn_r32(SCN_AMB_ON)) {
  /* clamp to 1 (vmin.t), store, scale by 255 and pack to bytes (vscl.q,
   * vf2iz.q 23, vi2uc.q). Numbers other than zero and normal ones take the
   * VFPU sequence itself. */
  uint32_t in[4], packed = 0;
  int plain = 1;
  for (unsigned i = 0; i < 4; i++) { in[i] = scn_r32(SCN_AMB + 4u * i); const uint32_t e = in[i] & 0x7F800000u; plain &= e != 0x7F800000u && (e || !(in[i] & 0x7FFFFFFFu)); }
  plain &= psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS] == 0xE4u && psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT] == 0xE4u && psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD] == 0u;
  if (plain) {
   float c[4];
   uint32_t q[4];
   for (unsigned i = 0; i < 4; i++) c[i] = scn_bitsf(in[i]);
   for (unsigned i = 0; i < 3; i++) if (!(c[i] < 1.0f)) c[i] = 1.0f;
   for (unsigned i = 0; i < 3; i++) scn_wf(SCN_AMB + 4u * i, c[i]);
   for (unsigned i = 0; i < 4; i++) {
    const float s = c[i] * 255.0f;   /* normal or zero: no flush */
    const double t = (double)s * 8388608.0;   /* vf2iz 23: to zero, saturating */
    q[i] = t > 2147483647.0 ? 0x7FFFFFFFu : t <= -2147483648.0 ? 0x80000000u : (uint32_t)(int32_t)t;
    const int32_t v = (int32_t)q[i] < 0 ? 0 : (int32_t)q[i];   /* vi2uc */
    packed |= ((uint32_t)(v >> 23) & 0xFFu) << (8u * i);
   }
   /* the registers the sequence leaves: C000 = the integers, S100 = packed,
    * S110/S120 = 1 (vone.t), S200 = 255 */
   for (unsigned i = 0; i < 4; i++) memcpy(&psp_cpu.v[i], &q[i], 4);
   memcpy(&psp_cpu.v[4], &packed, 4);
   psp_cpu.v[5] = 1.0f; psp_cpu.v[6] = 1.0f; psp_cpu.v[8] = 255.0f;
  } else {
   psp_lv_q(0, SCN_AMB); psp_vunary(PSP_VU_ONE, 4, 0, 3); psp_vimm(8, 255.0f); psp_vmin(0, 4, 0, 3);
   psp_sv_q(0, SCN_AMB); psp_vscl(0, 0, 8, 4); psp_vf2i(0, 0, 1, 23, 4); psp_vi2x(4, 0, 0, 4);
   packed = psp_mfv(4);
  }
  scn_w32(SCN_AMB_RGBA, packed);
 }
 return any;
}
static __attribute__((unused)) int scn_08969EE8(void) {
 const uint32_t ra = r_ra;
 r_v0 = (uint32_t)scn_world_lights(r_a0 & 0xFFu, 0x08969FB4u);
 r_ra = ra;
 return 1;
}
static __attribute__((unused)) int scn_0896E3E0(void) {
 const uint32_t atomic = r_a0, ra = r_ra;
 if (scn_r32(SCN_FLAGS298) & 1u) { scn_gu_state(196, 200, 0, 0x0896E440u); r_ra = ra; return 1; }
 const uint32_t geometry = scn_r32(atomic + 24u);
 if (!(scn_r32(geometry + 8u) & 0x20u) || !scn_r32(scn_r32(SCN_RW) + 4u)) { scn_lighting(0, 1, 0x0896E5CCu); r_ra = ra; return 1; }
 scn_w32(SCN_L_PREV, 0xFFFFFFFFu);   /* 08969ED8 */
 const uint32_t mask = scn_r16(atomic + 98u) & 0xFFu;
 r_a0 = mask; SCN_CALL(08969EE8, 0x0896E480u);
 uint32_t used = r_v0;
 {
  const uint32_t rw = scn_r32(SCN_RW);
  scn_w16(rw + 10u, scn_r16(rw + 10u) + 1u);
 }
 const uint32_t sectors = atomic + 100u;
 for (uint32_t s = scn_r32(sectors); s != sectors; s = scn_r32(s)) {
  const uint32_t sector = scn_r32(s + 8u), lights = sector + 64u;
  for (uint32_t n = scn_r32(lights); n != lights; n = scn_r32(n)) {
   const uint32_t light = scn_r32(n + 8u);
   if (!light) continue;
   const uint32_t stamp = scn_r16(scn_r32(SCN_RW) + 10u);
   if (scn_r16(light + 60u) == stamp) continue;
   if (!((scn_r16(atomic + 98u) & 0xFFu) & scn_r8(light + 2u))) continue;
   scn_w16(light + 60u, stamp);
   r_a0 = scn_r32(scn_r32(n + 8u) + 4u);
   const uint32_t at = scn_ltm(r_a0, 0x0896E50Cu) + 48u;
   r_a0 = atomic; SCN_CALL(0895AB4C, 0x0896E518u);
   const uint32_t sphere = r_v0;
   const float dx = scn_rf(sphere) - scn_rf(at), dy = scn_rf(sphere + 4u) - scn_rf(at + 4u), dz = scn_rf(sphere + 8u) - scn_rf(at + 8u);
   const float d2 = (dx * dx + dy * dy) + dz * dz;
   const uint32_t l = scn_r32(n + 8u);
   const float reach = scn_rf(sphere + 12u) + scn_rf(l + 20u);
   if (!(d2 < reach * reach)) continue;
   /* 0896A09C: a free GE slot and a non-zero radius */
   uint32_t ok = 1;
   const uint32_t slot = scn_r32(SCN_L_COUNT);
   if (slot < scn_r32(SCN_L_MAX) && !(scn_rf(l + 20u) == 0.0f)) {
    if (!scn_light(l, slot, 0x0896A0E4u)) ok = 0;
    else { const uint32_t c = scn_r32(SCN_L_COUNT); scn_w32(SCN_L_COUNT, c + 1u); scn_light_on(c, 0x0896A0FCu); }
   }
   used |= ok;
  }
 }
 {   /* 08969D9C: lights used last time and not now go off */
  const uint32_t off = ~scn_r32(SCN_L_USED) & scn_r32(SCN_L_PREV);
  if (off) for (uint32_t i = 0; i < scn_r32(SCN_L_MAX); i++) if ((1u << (i & 31u)) & off) { r_a0 = i; SCN_CALL(0896A25C, 0x08969E0Cu); }
  scn_w32(SCN_L_PREV, scn_r32(SCN_L_USED));
 }
 scn_lighting(used, 1, 0x08969EC8u);
 r_ra = ra;
 return 1;
}

/* ======================================================================
 * the frame's LTM onto the world matrix stack (0896E108, 0894DF94):
 * push, then top *= LTM with the right column (0, 0, 0, 1). The LTM rows
 * stay in M000 rows as the original's lv.q/vidt leave them.
 * ==================================================================== */
static void scn_push_ltm(uint32_t ltm, uint32_t at, uint32_t ret_push, uint32_t ret_mul) {
 SCN_CALL(0898A1E8, ret_push);
 uint32_t m[16];
 scn_read16w(ltm, m);
 m[3] = m[7] = m[11] = 0; m[15] = 0x3F800000u;
 for (unsigned row = 0; row < 4; row++) for (unsigned i = 0; i < 4; i++) memcpy(&psp_cpu.v[row * 32u + i], &m[row * 4u + i], 4);
 scn_write_block(at, m, 64);
 r_a0 = at; SCN_CALL(0898A92C, ret_mul);
}

/* ======================================================================
 * 0896E108: AllInOne atomic render callback (a0 node, a1 params)
 * ==================================================================== */
#if SHO_FIX_SCN_HOST
/* The callback on host structures: atomic, geometry, resource header, pipeline
 * table and instance entry mapped once. T[0..8] are the pipeline's guest
 * callbacks, called explicitly; they may change the geometry's flags and
 * instance slot, so those are read live after them. The frame below sp exists
 * for the 9th argument of T[0] and the LTM 0898A92C takes by address. 0 = the
 * geometry does not map, before any side effect. */
static int scn_callback_host(void) {
 const uint32_t node = r_a0, ra = r_ra, sp = r_sp;
 const uint32_t atomic = scn_r32(r_a1);
 const uint8_t *object = scn_obj(atomic, 28u);
 const uint32_t geometry = scn_ld(object, 24u);
 uint8_t *geo = (uint8_t *)psp_mem_ptr(geometry, 92u);
 if (!geo) return 0;
 if ((int32_t)scn_ld(geo, 20u) <= 0) { r_v0 = 1; return 1; }
 const uint32_t header = scn_ld(geo, 84u);
 const uint8_t *head = scn_obj(header, 8u);
 if (!scn_ld16(head, 4u)) { r_v0 = 1; return 1; }
 uint32_t entry = scn_ld(geo, 88u);
 if (entry && !(scn_ld(geo, 8u) & 0x1000000u) && scn_ld16(scn_obj(entry, 30u), 28u) != scn_ld16(head, 6u)) {
  r_a0 = entry; SCN_CALL(089941AC, 0x0896E1A0u);   /* serial changed: free the instance */
  entry = 0;
 }
 const uint32_t table_at = scn_r32(node + 20u), frame = sp - 80u;
 const uint8_t *table = scn_obj(table_at, 36u);
 r_sp = frame;
#define SCN_INSTANCE(ret) do { \
  r_a0 = atomic; r_a1 = geometry; r_a2 = geometry + 88u; r_a3 = header; \
  r_t0 = scn_ld(table, 4u); r_t1 = scn_ld(table, 8u); r_t2 = scn_ld(table, 12u); r_t3 = scn_ld(table, 16u); \
  scn_w32(frame, scn_ld(table, 20u)); scn_jalr(scn_ld(table, 0u), ret); } while (0)
 if (!entry) {
  SCN_INSTANCE(0x0896E1DCu);
  entry = r_v0;
  if (!entry) { r_sp = sp; r_ra = ra; r_v0 = 0; return 1; }
  uint16_t zero = 0; memcpy(geo + 12u, &zero, 2); psp_mem_mark_write(geometry + 12u, 2u);
 } else {
  if (scn_ld(geo, 8u) & 0x10000u) {   /* reinstance */
   scn_st(geo, 8u, scn_ld(geo, 8u) & 0xFFFEFFFFu); psp_mem_mark_write(geometry + 8u, 4u);
   SCN_INSTANCE(0x0896E250u);
   entry = r_v0;
  }
  const uint32_t next = scn_r32(entry);
  if (next) {   /* to the front of the resource LRU list */
   const uint32_t lru = scn_r32(SCN_RW) + scn_r32(SCN_RW_OFF) + 36u;
   scn_w32(scn_r32(entry + 4u), next);
   scn_w32(next + 4u, scn_r32(entry + 4u));
   scn_w32(entry, scn_r32(scn_r32(lru)));
   scn_w32(entry + 4u, scn_r32(lru));
   scn_w32(scn_r32(scn_r32(lru)) + 4u, entry);
   scn_w32(scn_r32(lru), entry);
  }
 }
#undef SCN_INSTANCE
 if (scn_ld(table, 24u)) {   /* T[6]: may the atomic be lit */
  r_a0 = atomic; r_a1 = entry; r_a2 = header; scn_jalr(scn_ld(table, 24u), 0x0896E2F4u);
  if (!r_v0) { r_a0 = entry; SCN_CALL(089941AC, 0x0896E318u); r_sp = sp; r_ra = ra; r_v0 = 0; return 1; }
 }
 if (scn_ld(table, 28u)) { r_a0 = atomic; scn_jalr(scn_ld(table, 28u), 0x0896E32Cu); }   /* T[7] lighting */
 r_a0 = scn_ld(object, 4u);
 const uint32_t ltm = scn_ltm(r_a0, 0x0896E334u);
 const uint32_t keep = scn_r32(ltm + 12u) & 0x20000u;
 if (!keep) scn_push_ltm(ltm, frame + 16u, 0x0896E354u, 0x0896E384u);
 if (scn_ld(table, 32u)) {   /* T[8] render */
  r_a0 = entry; r_a1 = atomic; r_a2 = 1; r_a3 = scn_ld(geo, 8u); scn_jalr(scn_ld(table, 32u), 0x0896E3A8u);
 }
 if (!keep) SCN_CALL(0898A8EC, 0x0896E3B8u);
 r_sp = sp; r_ra = ra; r_v0 = 1;
 return 1;
}
#endif
static __attribute__((unused)) int scn_0896E108(void) {
#if SHO_FIX_SCN_HOST
 if (scn_callback_host()) return 1;
#endif
 const uint32_t node = r_a0, atomic = scn_r32(r_a1), ra = r_ra, sp = r_sp;
 const uint32_t geometry = scn_r32(atomic + 24u);
 if ((int32_t)scn_r32(geometry + 20u) <= 0) { r_v0 = 1; return 1; }
 const uint32_t header = scn_r32(geometry + 84u);
 if (!scn_r16(header + 4u)) { r_v0 = 1; return 1; }
 uint32_t entry = scn_r32(geometry + 88u);
 if (entry && !(scn_r32(geometry + 8u) & 0x1000000u) && scn_r16(entry + 28u) != scn_r16(header + 6u)) {
  r_a0 = entry; SCN_CALL(089941AC, 0x0896E1A0u);   /* serial changed: free the instance */
  entry = 0;
 }
 const uint32_t table = scn_r32(node + 20u), frame = sp - 80u;
 r_sp = frame;
#define SCN_INSTANCE(ret) do { \
  r_a0 = atomic; r_a1 = geometry; r_a2 = geometry + 88u; r_a3 = header; \
  r_t0 = scn_r32(table + 4u); r_t1 = scn_r32(table + 8u); r_t2 = scn_r32(table + 12u); r_t3 = scn_r32(table + 16u); \
  scn_w32(frame, scn_r32(table + 20u)); scn_jalr(scn_r32(table), ret); } while (0)
 if (!entry) {
  SCN_INSTANCE(0x0896E1DCu);
  entry = r_v0;
  if (!entry) { r_sp = sp; r_ra = ra; r_v0 = 0; return 1; }
  scn_w16(geometry + 12u, 0);
 } else {
  if (scn_r32(geometry + 8u) & 0x10000u) {   /* reinstance */
   scn_w32(geometry + 8u, scn_r32(geometry + 8u) & 0xFFFEFFFFu);
   SCN_INSTANCE(0x0896E250u);
   entry = r_v0;
  }
  if (scn_r32(entry)) {   /* to the front of the resource LRU list */
   const uint32_t next = scn_r32(entry);
   scn_w32(scn_r32(entry + 4u), next);
   scn_w32(next + 4u, scn_r32(entry + 4u));
#define SCN_LRU (scn_r32(SCN_RW) + scn_r32(SCN_RW_OFF) + 36u)
   scn_w32(entry, scn_r32(scn_r32(SCN_LRU)));
   scn_w32(entry + 4u, scn_r32(SCN_LRU));
   scn_w32(scn_r32(scn_r32(SCN_LRU)) + 4u, entry);
   scn_w32(scn_r32(SCN_LRU), entry);
#undef SCN_LRU
  }
 }
#undef SCN_INSTANCE
 if (scn_r32(table + 24u)) {   /* T[6]: may the atomic be lit */
  r_a0 = atomic; r_a1 = entry; r_a2 = header; scn_jalr(scn_r32(table + 24u), 0x0896E2F4u);
  if (!r_v0) { r_a0 = entry; SCN_CALL(089941AC, 0x0896E318u); r_sp = sp; r_ra = ra; r_v0 = 0; return 1; }
 }
 if (scn_r32(table + 28u)) { r_a0 = atomic; scn_jalr(scn_r32(table + 28u), 0x0896E32Cu); }   /* T[7] lighting */
 r_a0 = scn_r32(atomic + 4u);
 const uint32_t ltm = scn_ltm(r_a0, 0x0896E334u);
 const uint32_t keep = scn_r32(ltm + 12u) & 0x20000u;
 if (!keep) scn_push_ltm(ltm, frame + 16u, 0x0896E354u, 0x0896E384u);
 if (scn_r32(table + 32u)) {   /* T[8] render */
  r_a0 = entry; r_a1 = atomic; r_a2 = 1; r_a3 = scn_r32(geometry + 8u); scn_jalr(scn_r32(table + 32u), 0x0896E3A8u);
 }
 if (!keep) SCN_CALL(0898A8EC, 0x0896E3B8u);
 r_sp = sp; r_ra = ra; r_v0 = 1;
 return 1;
}

/* ======================================================================
 * 0894DF94: MatFX atomic render (a0 mesh list header, a1 atomic, a2 light
 * mode, a3 flags). Mesh entries of 32 bytes from header+32, per mesh the
 * MatFX data at material + [08CF7FF8], effect type at data+0x60.
 * ==================================================================== */
static __attribute__((unused)) int scn_0894DF94(void) {
 const uint32_t header = r_a0, atomic = r_a1, mode = r_a2 & 0xFFu, flags = r_a3, ra = r_ra, sp = r_sp;
 const uint32_t count = scn_r16(header + 30u), meshes = header + 32u, end = meshes + count * 32u;
 const uint32_t keep = scn_r32(scn_r32(end + 72u) + 12u) & 0x20000u;
 const uint32_t frame = sp - 96u;   /* render-state slots at +0..+20, the LTM at +32 */
 r_sp = frame;
 if (!keep) scn_push_ltm(scn_r32(end + 72u), frame + 32u, 0x0894E020u, 0x0894E054u);
 SCN_CALL(0898A534, 0x0894E05Cu);
 SCN_CALL(0897E100, 0x0894E064u);
 if (!scn_r32(meshes)) {
  const uint32_t w[4] = { 0x55000000u, 0x5CFFFFFFu, 0x57000000u, 0x53000000u | ((flags >> 3) & 1u) };
  scn_ge_words(w);
  psp_lv_q(0, SCN_AMB); psp_vimm(67, 255.0f); psp_mtv(99, 0x3B808081u);
 }
 const uint32_t fx = 0x08CF7FF8u;
 scn_w32(0x08CF802Cu, 0xFFFFFFFFu);
 uint32_t first = count + 1u;   /* the first mesh of the dual pass */
 int dual = 0;
 for (uint32_t i = 0; (int32_t)i < (int32_t)count; i++) {
  const uint32_t e = meshes + i * 32u, material = scn_r32(e + 4u);
  if (!scn_r32(e)) { r_a0 = material; r_a1 = flags; SCN_CALL(089675A4, 0x0894E120u); }
  const uint32_t data = scn_r32(material + scn_r32(fx));
  const uint32_t kind = (data ? scn_r32(data + 96u) : 0u) - 2u;
  if (kind == 3u) { r_a0 = e; r_a1 = flags; r_a2 = scn_r32(material + scn_r32(fx)); scn_jalr(scn_r32(0x08CF8028u), 0x0894E1A8u); }
  else if (kind == 2u || kind == 4u) {
   uint32_t a3 = 0, a2;
   if (kind == 4u) { a3 = scn_r32(material + scn_r32(fx)); a2 = a3 ? a3 + 48u : scn_r32(material + scn_r32(fx)); }
   else a2 = scn_r32(material + scn_r32(fx));
   r_a0 = e; r_a1 = flags; r_a2 = a2; r_a3 = a3; scn_jalr(scn_r32(0x08CF8024u), 0x0894E1E8u);
  } else {
   if (kind < 2u) { if ((int32_t)i < (int32_t)first) first = i; dual = 1; }
   r_a0 = e; r_a1 = flags; SCN_CALL(0894D7FC, 0x0894E184u);
  }
 }
 if (scn_r32(SCN_FLAGS298) & 2u) dual = 0;
 if (scn_r32(end)) {
  r_a0 = scn_r32(end); SCN_CALL(08982C74, 0x0894E230u);
  const uint32_t state = scn_r32(end + count * 64u - 40u);
  if (scn_r32(state)) {   /* the texture state the display list left */
   scn_gs_w(4, scn_r32(state)); scn_gs_w(8, 0); scn_gs_w(12, scn_r32(state + 4u)); scn_gs_w(16, scn_r32(state + 8u));
   scn_gs_w(36, scn_r32(state + 12u)); scn_gs_w(304, scn_r32(state + 16u)); scn_gs_w(308, scn_r32(state + 20u));
   scn_gs_w(312, scn_r32(state + 24u)); scn_gs_w(316, scn_r32(state + 28u));
  }
 }
 if (dual) {
  const uint32_t env = mode == 1u ? (r_a0 = scn_r32(atomic + 4u), scn_ltm(r_a0, 0x0894E2DCu)) : 0x089EC950u;
#define SCN_GET(s, at, ret) do { r_a0 = (s); r_a1 = (at); scn_jalr(scn_r32(scn_r32(SCN_RW) + 36u), ret); } while (0)
#define SCN_SET(s, v, ret) do { r_a0 = (s); r_a1 = (v); scn_jalr(scn_r32(scn_r32(SCN_RW) + 32u), ret); } while (0)
  SCN_GET(10, frame, 0x0894E300u); SCN_SET(10, 5, 0x0894E314u);
  SCN_GET(11, frame + 4u, 0x0894E328u); SCN_SET(11, 2, 0x0894E33Cu);
  SCN_GET(8, frame + 8u, 0x0894E350u); SCN_SET(8, 0, 0x0894E364u);
  SCN_GET(12, frame + 12u, 0x0894E378u); SCN_SET(12, 1, 0x0894E38Cu);
  SCN_GET(14, frame + 16u, 0x0894E3A0u);
  if (scn_r32(frame + 16u)) { SCN_GET(15, frame + 20u, 0x0894E3C0u); SCN_SET(15, 0, 0x0894E3D4u); }
  SCN_CALL(0897E100, 0x0894E3E0u);
  const uint32_t w[4] = { 0x5D0000FFu, 0x55000000u, 0x56000000u, 0x53000000u };
  scn_ge_words(w);
  for (uint32_t i = first; (int32_t)i < (int32_t)count; i++) {
   const uint32_t e = meshes + i * 32u, material = scn_r32(e + 4u), data = scn_r32(material + scn_r32(fx));
   if (!data) continue;
   const uint32_t type = scn_r32(data + 96u);
   if (type != 2u && type != 3u) continue;
   const uint32_t arg = type == 2u ? scn_r32(material + scn_r32(fx)) : scn_r32(material + scn_r32(fx)) + 48u;
   r_a0 = env; r_a1 = e; r_a2 = flags; r_a3 = arg; scn_jalr(scn_r32(0x08CF8020u), 0x0894E4B0u);
  }
  SCN_CALL(0894DCB0, 0x0894E4D0u);
  SCN_SET(10, scn_r32(frame), 0x0894E4E4u); SCN_SET(11, scn_r32(frame + 4u), 0x0894E4F8u);
  SCN_SET(8, scn_r32(frame + 8u), 0x0894E50Cu); SCN_SET(12, scn_r32(frame + 12u), 0x0894E520u);
  if (scn_r32(frame + 16u)) SCN_SET(15, scn_r32(frame + 20u), 0x0894E540u);
#undef SCN_GET
#undef SCN_SET
 }
 SCN_CALL(089676A0, 0x0894E2ACu);
 if (!keep) SCN_CALL(0898A8EC, 0x0894E2BCu);
 r_sp = sp; r_ra = ra;
 return 1;
}

/* ======================================================================
 * shadow proof (desktop lockstep)
 * ==================================================================== */
#if defined(SHO_SKIN_C_SHADOW) && defined(SCN_OWNER)
static const char *const scn_name[SCN_N] = { "0896E108", "0898A534", "0897E100", "0896E3E0", "08969EE8", "0894DF94", "0898A1E8", "0898A8EC", "08950E10", "08950CD4", "0896A2C0" };
int scn_pass;
unsigned long long scn_stat[SCN_N][6];
uint32_t scn_vdiff[SCN_N][4];
typedef struct { uint32_t base, size; uint8_t *mirror; } scn_seg;
static scn_seg scn_segs[8]; static int scn_nseg;
static uint64_t scn_synced;
static unsigned long long scn_calls, scn_verify_stale, scn_verifies;
typedef struct { uint32_t addr, size, off; } scn_piece;
static scn_piece *scn_d1; static size_t scn_n1, scn_cap1;
static uint8_t *scn_buf; static size_t scn_nbuf, scn_capbuf;
static void scn_report(void) {
 for (int i = 0; i < SCN_N; i++)
  fprintf(stderr, "PERF SKIN_C_SHADOW fn=%s checked=%llu mismatched=%llu native_in_pass=%llu vfpu_differs=%llu kb=%llu\n", scn_name[i],
   scn_stat[i][0], scn_stat[i][1], scn_stat[i][2], scn_stat[i][3], scn_stat[i][4] >> 10);
 for (int i = 0; i < SCN_N; i++) if (scn_stat[i][3]) {
  fprintf(stderr, "SKIN_C_SHADOW vfpu fn=%s registers:", scn_name[i]);
  for (unsigned r = 0; r < 128; r++) if (scn_vdiff[i][r >> 5] >> (r & 31u) & 1u) fprintf(stderr, " v[%u]", r);
  fputc('\n', stderr);
 }
 fprintf(stderr, "PERF SKIN_C_SHADOW_MIRROR verifies=%llu stale_granules=%llu shadows=%llu\n", scn_verifies, scn_verify_stale, scn_calls);
}
static void scn_add_seg(uint32_t base, uint32_t end) {
 if (end <= base) return;
 if (!psp_mem_read_ptr(base, end - base)) return;
 scn_seg *s = &scn_segs[scn_nseg++];
 s->base = base; s->size = end - base; s->mirror = malloc(s->size);
 memcpy(s->mirror, psp_mem_read_ptr(base, s->size), s->size);
}
static void scn_init(void) {
 uint32_t mb = 0, ms = 0;
 psp_mem_module_region(&mb, &ms);
 scn_add_seg(PSP_SCRATCH_BASE, PSP_SCRATCH_BASE + PSP_SCRATCH_SIZE);
 scn_add_seg(PSP_VRAM_BASE, PSP_VRAM_BASE + PSP_VRAM_SIZE);
 if (ms && mb >= PSP_RAM_BASE && mb + ms <= PSP_RAM_BASE + PSP_RAM_SIZE) {
  scn_add_seg(PSP_RAM_BASE, mb); scn_add_seg(mb, mb + ms); scn_add_seg(mb + ms, PSP_RAM_BASE + PSP_RAM_SIZE);
 } else {
  scn_add_seg(PSP_RAM_BASE, PSP_RAM_BASE + PSP_RAM_SIZE);
  if (ms) scn_add_seg(mb, mb + ms);
 }
 scn_synced = psp_mem_write_serial();
 atexit(scn_report);
}
/* Every piece (256-byte granule clipped to its segment) written after `since`. */
typedef void (*scn_visit)(scn_seg *s, uint32_t addr, uint32_t size);
static void scn_dirty(uint64_t since, scn_visit visit) {
 for (int k = 0; k < scn_nseg; k++) {
  scn_seg *s = &scn_segs[k];
  const uint32_t end = s->base + s->size;
  for (uint32_t block = s->base; block < end;) {
   uint32_t bend = (block & ~0xFFFFu) + 0x10000u; if (bend > end) bend = end;
   if (psp_mem_range_generation(block, bend - block) > since)
    for (uint32_t g = block; g < bend;) {
     uint32_t gend = (g & ~0xFFu) + 0x100u; if (gend > bend) gend = bend;
     if (psp_mem_range_generation(g, gend - g) > since) visit(s, g, gend - g);
     g = gend;
    }
   block = bend;
  }
 }
}
static void scn_sync_piece(scn_seg *s, uint32_t a, uint32_t n) { memcpy(s->mirror + (a - s->base), psp_mem_read_ptr(a, n), n); }
static void scn_save_piece(scn_seg *s, uint32_t a, uint32_t n) {
 if (scn_n1 == scn_cap1) { scn_cap1 = scn_cap1 ? scn_cap1 * 2 : 1024; scn_d1 = realloc(scn_d1, scn_cap1 * sizeof *scn_d1); }
 if (scn_nbuf + n > scn_capbuf) { scn_capbuf = (scn_nbuf + n) * 2; scn_buf = realloc(scn_buf, scn_capbuf); }
 memcpy(scn_buf + scn_nbuf, psp_mem_read_ptr(a, n), n);
 scn_d1[scn_n1++] = (scn_piece){ a, n, (uint32_t)scn_nbuf }; scn_nbuf += n;
 /* back to the state before the native pass */
 memcpy(psp_mem_ptr(a, n), s->mirror + (a - s->base), n); psp_mem_mark_write(a, n);
}
static int scn_cur, scn_bad; static uint32_t scn_stack_lo, scn_stack_hi, scn_ra;
static void scn_mismatch(uint32_t a, const uint8_t *orig, const uint8_t *mine, uint32_t n) {
 scn_bad = 1;
 if (scn_stat[scn_cur][1] >= 8) return;
 for (uint32_t i = 0; i < n; i++) if (orig[i] != mine[i]) {
  uint32_t o = 0, m = 0; const uint32_t w = i & ~3u;
  memcpy(&o, orig + w, n - w >= 4 ? 4 : n - w); memcpy(&m, mine + w, n - w >= 4 ? 4 : n - w);
  fprintf(stderr, "SKIN_C_SHADOW mismatch fn=%s ra=%08X addr=%08X original=%08X native=%08X\n", scn_name[scn_cur], scn_ra, a + w, o, m);
  return;
 }
}
static int scn_in_d1(uint32_t a) {
 size_t lo = 0, hi = scn_n1;
 while (lo < hi) { const size_t mid = (lo + hi) / 2; if (scn_d1[mid].addr < a) lo = mid + 1; else hi = mid; }
 return lo < scn_n1 && scn_d1[lo].addr == a;
}
static void scn_check_piece(scn_seg *s, uint32_t a, uint32_t n) {
 if (scn_in_d1(a)) return;   /* compared from the native copy */
 if (a < scn_stack_hi && a + n > scn_stack_lo) return;
 const uint8_t *now = psp_mem_read_ptr(a, n), *before = s->mirror + (a - s->base);
 if (memcmp(now, before, n)) scn_mismatch(a, now, before, n);
}
static void scn_verify(void) {
 /* granules whose bytes changed without a write generation (unmarked writes) */
 scn_verifies++;
 for (int k = 0; k < scn_nseg; k++) {
  scn_seg *s = &scn_segs[k];
  const uint8_t *now = psp_mem_read_ptr(s->base, s->size);
  for (uint32_t o = 0; o < s->size; o += 256u) {
   const uint32_t n = s->size - o < 256u ? s->size - o : 256u;
   if (memcmp(now + o, s->mirror + o, n)) { scn_verify_stale++; scn_stat[scn_cur][5]++; }
  }
  memcpy(s->mirror, now, s->size);
 }
}
void scn_shadow(int idx, int (*native)(void), void (*original)(void), int value) {
 if (!scn_nseg) scn_init();
 scn_cur = idx; scn_ra = r_ra;
 scn_dirty(scn_synced, scn_sync_piece);
 if (!(scn_calls++ & 63u)) scn_verify();
 scn_synced = psp_mem_write_serial();
 static psp_cpu_state entry, mine;
 entry = psp_cpu;
 const uint64_t s0 = psp_mem_write_serial();
 scn_pass = 1; const int ok = native(); scn_pass = 0;
 mine = psp_cpu;
 scn_n1 = 0; scn_nbuf = 0;
 scn_dirty(s0, scn_save_piece);
 psp_cpu = entry;
 if (!ok) { scn_pass = 2; original(); scn_pass = 0; if (scn_n1) { scn_stat[idx][1]++; fprintf(stderr, "SKIN_C_SHADOW declined after writing fn=%s\n", scn_name[idx]); } return; }
 const uint64_t s1 = psp_mem_write_serial();
 scn_pass = 2; original(); scn_pass = 0;
 scn_cur = idx; scn_bad = 0;
 scn_stack_hi = entry.r[29]; scn_stack_lo = entry.r[29] - 0x10000u;
 for (size_t i = 0; i < scn_n1; i++) {
  const scn_piece *p = &scn_d1[i];
  if (p->addr < scn_stack_hi && p->addr + p->size > scn_stack_lo) continue;
  const uint8_t *now = psp_mem_read_ptr(p->addr, p->size);
  if (memcmp(now, scn_buf + p->off, p->size)) scn_mismatch(p->addr, now, scn_buf + p->off, p->size);
  scn_stat[idx][4] += p->size;
 }
 scn_dirty(s1, scn_check_piece);
 static const int saved[] = { 16, 17, 18, 19, 20, 21, 22, 23, 28, 29, 30, 31 };
 for (unsigned i = 0; i < sizeof saved / sizeof saved[0]; i++) if (mine.r[saved[i]] != psp_cpu.r[saved[i]]) {
  if (!scn_bad && scn_stat[idx][1] < 8) fprintf(stderr, "SKIN_C_SHADOW register mismatch fn=%s ra=%08X r%d original=%08X native=%08X\n", scn_name[idx], scn_ra, saved[i], psp_cpu.r[saved[i]], mine.r[saved[i]]);
  scn_bad = 1;
 }
 for (unsigned i = 20; i < 32; i++) if (memcmp(&mine.f[i], &psp_cpu.f[i], 4)) scn_bad = 1;
 if (value && mine.r[2] != psp_cpu.r[2]) {
  if (!scn_bad && scn_stat[idx][1] < 8) fprintf(stderr, "SKIN_C_SHADOW v0 mismatch fn=%s ra=%08X original=%08X native=%08X\n", scn_name[idx], scn_ra, psp_cpu.r[2], mine.r[2]);
  scn_bad = 1;
 }
 if (memcmp(mine.v, psp_cpu.v, sizeof mine.v)) { scn_stat[idx][3]++; for (unsigned i = 0; i < 128; i++) if (memcmp(&mine.v[i], &psp_cpu.v[i], 4)) scn_vdiff[idx][i >> 5] |= 1u << (i & 31u); }
 scn_stat[idx][0]++;
 if (scn_bad) scn_stat[idx][1]++;
}
#endif
