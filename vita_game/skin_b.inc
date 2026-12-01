/* Fable fab34 group B: native MatFX skinned-atomic render body.
 *
 * 08951FFC(ctx, atomic, mode, flags): bit 29 of *(obj + *08D8D450)
 *   (obj = *(atomic+0x18)) picks 08952074 (MatFX skinned atomic), else
 *   0894DF94 (the plain MatFX atomic, guest).
 * 08952074: per mesh entry (ctx+0x20 + i*0x20, i < *(u16*)(ctx+0x1E)) the
 *   bone matrices of the mesh (geometry tables at hier+0x40/0x44) go to
 *   089827B0, the material is bound (089675A4), and the MatFX effect type
 *   (*(*(mat + *08CF7FF8) + 0x60)) chooses: 4/6 -> *08CF8024, 5 ->
 *   *08CF8028, otherwise 0894D7FC; types 2/3 also mark the mesh for a
 *   second pass. The second pass saves five render states through the
 *   RwRenderState table (*08CF8634 +0x24 get, +0x20 set), sets them, draws
 *   every marked mesh again through *08CF8020 (= 0894E588, environment map)
 *   and restores them.
 * 0894E588(matrix, mesh, flags, effect): the environment-map TGEN matrix of
 *   (frame LTM inverse x matrix) scaled by -1/2, the two coefficients
 *   (effect+8, +0x10) x 255 as packed colours, then 0894D6C0.
 * 0894D7FC(mesh, flags): material colour words (ambient 08D8D3E0, colour
 *   scale 08D8D3F0, the material's diffuse/ambient floats and RGBA), then
 *   0894D6C0; *mesh == 0 skips straight to it.
 * 0894D6C0(mesh, material, flags): texture bind (08967684 + 089675C0 into the
 *   texture state at 08D8B3F8, only when the raster changed), texture enable
 *   via 0898255C/08982578 when it flips, then the draw 08982E6C.
 * 089675A4 -> 089671D0 (material colour words, prelit or lit/VFPU);
 * 08967684 -> 08967398 (raster: 088DE724, TBP/TBW/TSIZE per mip level, CLUT,
 *   TFLUSH, TMODE/TPSM); 089675C0 (sampler words, returns the packed bits);
 * 08982578 -> 089823C4(x, 0).
 *
 * Native = semantic C over guest memory; the floats are the same single
 * precision operations in the same order (COP1 through the runtime's own
 * psp_fmul/psp_f32_to_i32, VFPU lanes with the VFPU's zero/NaN rules), and
 * the VFPU registers the originals leave behind are written back. Every
 * other function (GE word writers, RenderWare, the render-state table, the
 * MatFX callbacks) is called through its guest wrapper psp_func_X or
 * psp_dispatch, so other transforms on those wrappers (ngu, r2, ...) still
 * apply; the functions of this file call each other through their wrappers
 * too. Guest callees run with sp lowered by the original frame sizes.
 * Fallback: 089671D0's lit path with a pending VFPU T/D prefix runs the
 * original. SHO_SKIN_B_SHADOW (desktop proof) runs native and original over
 * the same state (write generations + a RAM mirror undo the native writes)
 * and compares every written byte, the callee-saved/VFPU registers and the
 * GE stall-address updates. */
#ifdef __clang__
#pragma clang fp contract(off)   /* the desktop lockstep compiles batches without -ffp-contract=off */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/mem.h>

/* Fable street-fix, group atomic. Each part is one macro, 0 = the path before
 * it. The desktop proofs (shadow, tests/a4_skin_native_test) build with all of
 * them 0: they compare GE words, which these fixes stop writing.
 *  SHO_FIX_SKB_TAGS    profiler tags in the batches (no probe: scheduling as before).
 *  SHO_FIX_SKB_DEAD_GE no state words in the list where nothing reads them.
 *    Reader census: since ngu no libgu draw reaches the list (08982E6C is
 *    NATIVE_ONLY), so the GE walk (repo/src/hle/ge.c) meets no PRIM and uses
 *    the words 0x17-0x1E, 0x40/41, 0x53-0x5D, 0xC0, 0xCB only to fill g_ge/g_tl,
 *    which only a PRIM consumes; ngu, ngx and the renderer do not read g_ge,
 *    g_tl or the list. Control words stay: BASE+CALL of a prebuilt list
 *    (0894D7FC with *mesh != 0), Clear, CopyImage, Finish, Signal, Jump.
 *    Same reasoning as P76 (SHO_NGU_NO_SHADOW).
 *  SHO_FIX_SKB_HOST    material, raster, sampler and the mesh draw on one host
 *    pointer per object, libgu leaves called as the ngu entries their
 *    wrappers are (prepare_ngu.py), TexFlush dropped. Needs DEAD_GE.
 *  SHO_FIX_SKB_ATOMIC  08952074 and 0894DF94 as one native path, 0894E588
 *    without its matrix work: the inverse and the product fed only the TGEN
 *    words. Needs HOST. */
#ifndef SHO_FIX_SKB_TAGS
#define SHO_FIX_SKB_TAGS 1
#endif
#ifndef SHO_FIX_SKB_DEAD_GE
#define SHO_FIX_SKB_DEAD_GE 1
#endif
#ifndef SHO_FIX_SKB_HOST
#define SHO_FIX_SKB_HOST 1
#endif
#ifndef SHO_FIX_SKB_ATOMIC
#define SHO_FIX_SKB_ATOMIC 1
#endif
#if !SHO_FIX_SKB_DEAD_GE
#undef SHO_FIX_SKB_HOST
#define SHO_FIX_SKB_HOST 0
#endif
#if !SHO_FIX_SKB_HOST
#undef SHO_FIX_SKB_ATOMIC
#define SHO_FIX_SKB_ATOMIC 0
#endif

#define SKB_DL         0x08D8BA7Cu   /* libgu list cursor (context 08D8BA38 + 0x44) */
#define SKB_FLAGS      0x08CF8298u
#define SKB_STATE      0x08D8B3F8u
#define SKB_MATFX_OFF  0x08CF7FF8u
#define SKB_FN_ENV     0x08CF8020u
#define SKB_FN_DUAL    0x08CF8024u
#define SKB_FN_UV      0x08CF8028u
#define SKB_LAST_RAS   0x08CF802Cu
#define SKB_RS_TABLE   0x08CF8634u
#define SKB_HIER_OFF   0x08CF8088u
#define SKB_PALETTE    0x08CF808Cu
#define SKB_FLAG_OFF   0x08D8D450u
#define SKB_AMBIENT    0x08D8D3E0u
#define SKB_COLOR_Q    0x08D8D3F0u
#define SKB_RASTER_OFF 0x08D8CBC0u
#define SKB_IDENTITY   0x089EC990u
#define SKB_ENV_INV    0x08D7A4F0u
#define SKB_ENV_MUL    0x08D7A530u

/* ---- profiler tags (Vita): as the lean bodies do ---- */
#if SHO_FIX_SKB_TAGS
/* Batches never get PSPRECOMP_VITA_NATIVE_SYNC, so these were empty on the
 * Vita: the time of this file went to the last guest function it called
 * (08982E48, 08969D50). A plain store, not PSP_ENTER: no new probe. The
 * wrapper entries give the caller its tag back (SKB_SCOPE). */
extern volatile uint32_t sho_prof_fn;
#define SKB_ENTER(a) (sho_prof_fn = (a))
#define SKB_BACK(a) (sho_prof_fn = (a))
#define SKB_SCOPE(stmt) do { const uint32_t skb_tag_owner = sho_prof_fn; stmt; sho_prof_fn = skb_tag_owner; } while (0)
#elif defined(PSPRECOMP_VITA_NATIVE_SYNC)
#define SKB_ENTER(a) PSP_ENTER(a)
#define SKB_BACK(a) (sho_prof_fn = (a))
#define SKB_SCOPE(stmt) do { stmt; } while (0)
#else
#define SKB_ENTER(a) ((void)0)
#define SKB_BACK(a) ((void)0)
#define SKB_SCOPE(stmt) do { stmt; } while (0)
#endif

/* ---- coverage counters (per translation unit) ---- */
enum {
 SKB_C_FFC_SKIN, SKB_C_FFC_PLAIN, SKB_C_074, SKB_C_074_NOFX, SKB_C_074_T4, SKB_C_074_T5, SKB_C_074_T6,
 SKB_C_074_T23, SKB_C_074_OTHER, SKB_C_074_PASS2, SKB_C_074_ENV, SKB_C_7FC_ZERO, SKB_C_7FC_PLAIN,
 SKB_C_7FC_8, SKB_C_7FC_40, SKB_C_7FC_48, SKB_C_7FC_TAIL, SKB_C_6C0, SKB_C_6C0_BIND, SKB_C_6C0_ON,
 SKB_C_6C0_OFF, SKB_C_588, SKB_C_588_EARLY, SKB_C_1D0_PRELIT, SKB_C_1D0_LIT, SKB_C_1D0_LIT40,
 SKB_C_1D0_ORIGINAL, SKB_C_398, SKB_C_398_MIP, SKB_C_398_CLUT, SKB_C_5C0, SKB_C_5A4, SKB_C_684,
 SKB_C_578, SKB_C_UNPROVEN, SKB_C_F_SKIN, SKB_C_F_PLAIN, SKB_C_F_ENV, SKB_C_F_ENV_SKIP, SKB_C_F_LIST, SKB_C_F_CB, SKB_C_N
};
static const char *const skb_cov_name[SKB_C_N] = {
 "ffc_skin", "ffc_plain", "074", "074_nofx", "074_t4", "074_t5", "074_t6", "074_t23", "074_other",
 "074_pass2", "074_env", "7fc_zero", "7fc_plain", "7fc_8", "7fc_40", "7fc_48", "7fc_tail", "6c0",
 "6c0_bind", "6c0_on", "6c0_off", "588", "588_early", "1d0_prelit", "1d0_lit", "1d0_lit40",
 "1d0_original", "398", "398_mip", "398_clut", "5c0", "5a4", "684", "578", "unproven_original",
 "f_skin", "f_plain", "f_env", "f_env_skip", "f_list", "f_callback"
};
static unsigned long long skb_cov[SKB_C_N], skb_cov_total;
static void skb_cov_report(void) {
 char line[1400]; int n = snprintf(line, sizeof line, "PERF SKIN_B tu=%s", SKB_TU);
 for (unsigned i = 0; i < SKB_C_N && n < (int)sizeof line - 40; i++)
  if (skb_cov[i]) n += snprintf(line + n, sizeof line - (size_t)n, " %s=%llu", skb_cov_name[i], skb_cov[i]);
 fprintf(stderr, "%s\n", line);
}
static inline void skb_count(unsigned k) {
 static int reg; if (!reg) { reg = 1; atexit(skb_cov_report); }
 skb_cov[k]++;
 if (!(++skb_cov_total & 0x3FFFFu)) skb_cov_report();
}

/* ---- guest memory ---- */
static inline uint32_t skb_r32(uint32_t a) {
 const uint8_t *p = (const uint8_t *)psp_mem_read_ptr(a, 4);
 if (p) { uint32_t v; memcpy(&v, p, 4); return v; }
 return psp_read32(a);
}
static inline uint32_t skb_r16(uint32_t a) {
 const uint8_t *p = (const uint8_t *)psp_mem_read_ptr(a, 2);
 if (p) { uint16_t v; memcpy(&v, p, 2); return v; }
 return psp_read16(a);
}
static inline uint32_t skb_r8(uint32_t a) {
 const uint8_t *p = (const uint8_t *)psp_mem_read_ptr(a, 1);
 return p ? *p : psp_read8(a);
}
static inline uint32_t skb_fb(float f) { uint32_t b; memcpy(&b, &f, 4); return b; }
static inline float skb_bf(uint32_t b) { float f; memcpy(&f, &b, 4); return f; }
static inline float skb_rf(uint32_t a) { return skb_bf(skb_r32(a)); }
static inline void skb_w32(uint32_t a, uint32_t v) {
 uint8_t *p = (uint8_t *)psp_mem_ptr(a & PSP_ADDR_MASK, 4);
 if (p) { memcpy(p, &v, 4); psp_mem_mark_write(a & PSP_ADDR_MASK, 4); }
 else psp_write32(a, v);
}
static inline void skb_wblock(uint32_t a, const uint32_t *w, unsigned n) {
 uint8_t *p = (uint8_t *)psp_mem_ptr(a & PSP_ADDR_MASK, n * 4u);
 if (p) { memcpy(p, w, n * 4u); psp_mem_mark_write(a & PSP_ADDR_MASK, n * 4u); }
 else for (unsigned i = 0; i < n; i++) psp_write32(a + i * 4u, w[i]);
}
/* n words at the list cursor, cursor += 4n */
static inline void skb_emit(const uint32_t *w, unsigned n) {
 const uint32_t d = skb_r32(SKB_DL);
 skb_wblock(d, w, n);
 skb_w32(SKB_DL, d + n * 4u);
}

/* words nothing reads (SHO_FIX_SKB_DEAD_GE above); skb_emit stays for lists with control words */
#if SHO_FIX_SKB_DEAD_GE
#define skb_emit_state(w, n) ((void)(w), (void)(n))
#else
#define skb_emit_state(w, n) skb_emit((w), (n))
#endif

/* ---- guest calls ---- */
#define SKB_CALL(fn, ret, self) do { r_ra = (ret); psp_func_##fn(); SKB_BACK(self); } while (0)
static inline void skb_jalr(uint32_t target, uint32_t ret, uint32_t self) {
 (void)self; r_ra = ret; psp_dispatch(target); SKB_BACK(self);
}

/* ---- VFPU lanes (vfpu.c: zero/denormal operands are signed zero, results
 * below 2^-126 flush, NaN results are 7F800001 with the op's sign) ---- */
static inline float skb_vin(float f) { const uint32_t b = skb_fb(f); return (b & 0x7F800000u) ? f : skb_bf(b & 0x80000000u); }
static inline float skb_vout(float r, uint32_t ns) {
 const uint32_t b = skb_fb(r), e = b & 0x7F800000u;
 if (e == 0x7F800000u) return (b & 0x007FFFFFu) ? skb_bf(0x7F800001u | ns) : r;
 return e ? r : skb_bf(b & 0x80000000u);
}
static inline float skb_vmul(float a, float b) { return skb_vout(skb_vin(a) * skb_vin(b), (skb_fb(a) ^ skb_fb(b)) & 0x80000000u); }
/* vf2iz with scale 23 */
static inline int32_t skb_f2iz23(float x) {
 const float f = skb_vin(x);
 if (f != f) return 0x7FFFFFFF;
 const double v = (double)f * 8388608.0;
 if (v > 2147483647.0) return 0x7FFFFFFF;
 if (v <= -2147483648.0) return (int32_t)0x80000000u;
 return (int32_t)v;
}
/* vi2uc of a quad */
static inline uint32_t skb_i2uc(const int32_t *i) {
 uint32_t d = 0;
 for (unsigned k = 0; k < 4; k++) { const int32_t v = i[k] < 0 ? 0 : i[k]; d |= ((uint32_t)(v >> 23) & 0xFFu) << (8u * k); }
 return d;
}
static inline void skb_pfx_eaten(void) {
 psp_cpu.vfpu_ctrl[PSP_VFPU_PFXS] = 0xE4u; psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT] = 0xE4u; psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD] = 0u;
}
/* The material colour pair of 089671D0 / 0894D7FC: v1 = (A,A,A,1) (times
 * the colour scale v0 when mulq), v2 = (B,B,B,1) (vmov: the bits), each
 * times the material RGBA/255 when coloured, x v67 (=255), vf2iz 23, vi2uc.
 * A = material+0x0C, B = +0x14 (lv.s into v3/v35). Registers: v0 quad
 * (v[0..3]), v67 (v[98]), v99 (v[99]) as they are now. */
static void skb_colour_pair(uint32_t m, int mulq, int coloured, uint32_t rgba, uint32_t *w1, uint32_t *w2) {
 float *v = psp_cpu.v;
 const float A = skb_rf((m + 12u) & ~3u), B = skb_rf((m + 20u) & ~3u);
 v[96] = A; v[97] = B;
 float a[4] = { A, A, A, 1.0f }, b[4] = { B, B, B, 1.0f };
 if (mulq) for (unsigned i = 0; i < 4; i++) a[i] = skb_vmul(a[i], v[i]);
 if (coloured) {
  for (unsigned i = 0; i < 4; i++) {
   const float k = v[99];
   const float x = (float)(int32_t)((rgba >> (8u * i)) & 0xFFu);
   const float c = skb_vout(skb_vin(x) * skb_vin(k), (skb_fb(x) ^ skb_fb(k)) & 0x80000000u);
   v[4 + i] = c;
   a[i] = skb_vmul(c, a[i]); b[i] = skb_vmul(c, b[i]);
  }
 }
 int32_t ia[4], ib[4];
 for (unsigned i = 0; i < 4; i++) {
  const float k = v[98];
  ia[i] = skb_f2iz23(skb_vout(skb_vin(a[i]) * skb_vin(k), (skb_fb(a[i]) ^ skb_fb(k)) & 0x80000000u));
  ib[i] = skb_f2iz23(skb_vout(skb_vin(b[i]) * skb_vin(k), (skb_fb(b[i]) ^ skb_fb(k)) & 0x80000000u));
 }
 for (unsigned i = 0; i < 4; i++) { v[32 + i] = skb_bf((uint32_t)ia[i]); v[64 + i] = skb_bf((uint32_t)ib[i]); }
 *w1 = skb_i2uc(ia); *w2 = skb_i2uc(ib);
 v[4] = skb_bf(*w1); v[5] = skb_bf(*w2);
 skb_pfx_eaten();
}
/* lv.q v0 <- the colour scale; viim v67 = 255 (consumes the prefixes) */
static inline void skb_load_scale(void) {
 for (unsigned i = 0; i < 4; i++) psp_cpu.v[i] = skb_rf(SKB_COLOR_Q + 4u * i);
}

/* ---- 08982578: 089823C4(x, 0) ---- */
static void skb_n_08982578(uint32_t x) {
 SKB_ENTER(0x08982578u);
 skb_count(SKB_C_578);
 const uint32_t ra = r_ra; r_sp -= 16u;
 r_a0 = x; r_a1 = 0; SKB_CALL(089823C4, 0x08982588u, 0x08982578u);
 r_sp += 16u; r_ra = ra;
}

/* ---- 089675A4: 089671D0(material, flags) ---- */
static void skb_n_089675A4(uint32_t m, uint32_t flags) {
 SKB_ENTER(0x089675A4u);
 skb_count(SKB_C_5A4);
 const uint32_t ra = r_ra; r_sp -= 16u;
 r_a0 = m; r_a1 = flags; SKB_CALL(089671D0, 0x089675B4u, 0x089675A4u);
 r_sp += 16u; r_ra = ra;
}

/* ---- 08967684: 08967398(raster) ---- */
static void skb_n_08967684(uint32_t raster) {
 SKB_ENTER(0x08967684u);
 skb_count(SKB_C_684);
 const uint32_t ra = r_ra; r_sp -= 16u;
 r_a0 = raster; SKB_CALL(08967398, 0x08967694u, 0x08967684u);
 r_sp += 16u; r_ra = ra;
}

/* ---- 089671D0: material colour words. 0 = not handled (lit path with a
 * pending VFPU T/D prefix), before any side effect. ---- */
static int skb_n_089671D0(uint32_t m, uint32_t flags) {
 SKB_ENTER(0x089671D0u);
 const uint32_t lit = skb_r32(SKB_STATE + 200u);
#if SHO_FIX_SKB_DEAD_GE
 /* The lit branch makes three colour words and nothing else; ngu_rw_material
  * has the colours. */
 if (lit) { skb_count((flags & 0x40u) ? SKB_C_1D0_LIT40 : SKB_C_1D0_LIT); return 1; }
#else
 if (lit && (psp_cpu.vfpu_ctrl[PSP_VFPU_PFXT] != 0xE4u || psp_cpu.vfpu_ctrl[PSP_VFPU_PFXD] != 0u)) {
  skb_count(SKB_C_1D0_ORIGINAL); return 0;
 }
#endif
 const uint32_t ra = r_ra; r_sp -= 16u;
 if (!lit) {
  skb_count(SKB_C_1D0_PRELIT);
  const uint32_t c = skb_r32(m + 4u);   /* four lbu: a little-endian word at any alignment */
  uint32_t w[10];
  w[0] = 0x5C000000u | (c & 0xFFFFFFu);
  w[1] = 0x5D000000u | (c >> 24);
  w[2] = 0x54000000u | (skb_r32(0x089ECA58u) & 0xFFFFFFu);
  w[3] = 0x55000000u | (skb_r32(0x089ECA60u) & 0xFFFFFFu);
  w[4] = 0x58000000u | (skb_r32(0x089ECA5Cu) >> 24);
  w[5] = 0x17000001u; w[6] = 0x18000000u; w[7] = 0x19000000u; w[8] = 0x1A000000u; w[9] = 0x1B000000u;
  skb_emit_state(w, 10);
  SKB_CALL(08969D50, 0x0896738Cu, 0x089671D0u);
 } else {
  const int coloured = (flags & 0x40u) != 0;
  skb_count(coloured ? SKB_C_1D0_LIT40 : SKB_C_1D0_LIT);
  const uint32_t rgba = coloured ? skb_r32(m + 4u) : 0u;
  uint32_t w1, w2;
  skb_colour_pair(m, 1, coloured, rgba, &w1, &w2);
  const uint32_t w[3] = { 0x54000000u | (w1 & 0xFFFFFFu), 0x56000000u | (w2 & 0xFFFFFFu), 0x5D000000u | (w1 >> 24) };
  skb_emit_state(w, 3);
 }
 r_sp += 16u; r_ra = ra;
 return 1;
}

/* ---- 089675C0: sampler words, v0 = packed wrap/filter bits ---- */
static uint32_t skb_n_089675C0(uint32_t tex) {
 SKB_ENTER(0x089675C0u);
 skb_count(SKB_C_5C0);
 const uint32_t ra = r_ra; r_sp -= 16u;
 const uint32_t f = skb_r32(tex + 80u);
 const uint32_t n1 = (f >> 8) & 0xFu, n2 = (f >> 12) & 0xFu;
 const uint32_t x1 = (((n1 >> 1) & 1u) & (n1 & 1u)) | ((n1 >> 2) & 1u);
 const uint32_t x2 = (((n2 >> 1) & 1u) & (n2 & 1u)) | ((n2 >> 2) & 1u);
 uint32_t bits = (n1 & 7u) | (x1 << 9) | ((n2 & 7u) << 3) | (x2 << 12);
 r_a0 = x1; r_a1 = x2; SKB_CALL(08982CA8, 0x08967630u, 0x089675C0u);
 const uint32_t s = skb_r32(tex + 80u) & 0xFFu;
 bits |= (s & 7u) << 6;
 const uint32_t lo = s < 3u ? s - 1u : s + 1u;
 const uint32_t hi = ~s & 1u;
 bits |= ((lo & 7u) << 15) | (hi << 18);
 r_a0 = lo; r_a1 = hi; SKB_CALL(08982CD4, 0x0896766Cu, 0x089675C0u);
 r_sp += 16u; r_ra = ra;
 return bits;
}

/* ---- 08967398: raster words ---- */
static void skb_n_08967398(uint32_t r) {
 static const uint32_t ret_level[6] = { 0x08967440u, 0x08967468u, 0x08967494u, 0x089674C0u, 0x089674ECu, 0x08967518u };
 SKB_ENTER(0x08967398u);
 skb_count(SKB_C_398);
 const uint32_t ra = r_ra; r_sp -= 32u;
 r_a0 = r; SKB_CALL(088DE724, 0x089673B8u, 0x08967398u);
 const uint32_t pv = r + skb_r32(SKB_RASTER_OFF);
 const uint32_t s1 = skb_r8(r + 35u) << 8;
 uint32_t last = 0;
 if (!(s1 & 0x8000u)) {
  const uint32_t w = skb_r32(pv), t = skb_r32(pv + 4u);
  r_a0 = 0; r_a1 = w & 0x3FFu; r_a2 = (w >> 10) & 0x3FFu; r_a3 = (w >> 20) & 0x3FFu; r_t0 = t;
  SKB_CALL(08982D04, 0x0896753Cu, 0x08967398u);
 } else {
  skb_count(SKB_C_398_MIP);
  const uint32_t mode = skb_r32(r + 12u);
  const unsigned levels = mode == 0x200u ? 6u : mode == 0x100u ? 5u : mode == 0x80u ? 4u : mode == 0x40u ? 3u : mode == 0x20u ? 2u : 1u;
  for (unsigned i = 0; i < levels; i++) {
   const uint32_t w = skb_r32(pv + 8u * i), t = skb_r32(pv + 8u * i + 4u);
   r_a0 = i; r_a1 = w & 0x3FFu; r_a2 = (w >> 10) & 0x3FFu; r_a3 = (w >> 20) & 0x3FFu; r_t0 = t;
   SKB_CALL(08982D04, ret_level[6u - levels + i], 0x08967398u);
  }
  last = levels - 1u;
 }
 const uint32_t clut = s1 & 0x6000u;
 if (clut) {
  skb_count(SKB_C_398_CLUT);
  const uint32_t v = clut >> 13;
  r_a0 = (v | ((v & 1u) << 5)) & 0x22u; r_a1 = skb_r32(r + 8u);
  SKB_CALL(08982DA0, 0x0896756Cu, 0x08967398u);
 }
#if !SHO_FIX_SKB_DEAD_GE
 SKB_CALL(08982E48, 0x08967574u, 0x08967398u);
#endif
 r_a0 = skb_r32(pv + 80u); r_a3 = skb_r32(pv + 84u); r_a1 = last; r_a2 = 0;
 SKB_CALL(08982E10, 0x08967588u, 0x08967398u);
 r_sp += 32u; r_ra = ra;
}

/* ---- 0894D6C0: texture state, then the draw ---- */
static void skb_n_0894D6C0(uint32_t p, uint32_t tex, uint32_t flags) {
 SKB_ENTER(0x0894D6C0u);
 skb_count(SKB_C_6C0);
 const uint32_t ra = r_ra; r_sp -= 32u;
 uint32_t ras = 0;
 if (tex && (flags & 0x84u)) {
  ras = skb_r32(tex);
  if (skb_r32(SKB_FLAGS) & 2u) ras = 0;
 }
 if (ras) {
  if (ras != skb_r32(SKB_LAST_RAS)) {
   skb_count(SKB_C_6C0_BIND);
   skb_w32(SKB_LAST_RAS, ras);
   r_a0 = ras; SKB_CALL(08967684, 0x0894D730u, 0x0894D6C0u);
   r_a0 = tex; SKB_CALL(089675C0, 0x0894D738u, 0x0894D6C0u);
   const uint32_t v = r_v0;
   skb_w32(SKB_STATE + 4u, ras);
   skb_w32(SKB_STATE + 12u, v & 7u);
   skb_w32(SKB_STATE + 16u, (v >> 3) & 7u);
   skb_w32(SKB_STATE + 36u, (v >> 6) & 7u);
   skb_w32(SKB_STATE + 304u, (v >> 9) & 7u);
   skb_w32(SKB_STATE + 308u, (v >> 12) & 7u);
   skb_w32(SKB_STATE + 312u, (v >> 15) & 7u);
   skb_w32(SKB_STATE + 316u, (v >> 18) & 1u);
  }
  if (!skb_r32(SKB_STATE + 192u)) {
   skb_count(SKB_C_6C0_ON);
   r_a0 = skb_r32(SKB_STATE + 188u); SKB_CALL(0898255C, 0x0894D788u, 0x0894D6C0u);
   skb_w32(SKB_STATE + 192u, 1u);
  }
 } else if (skb_r32(SKB_STATE + 192u)) {
  skb_count(SKB_C_6C0_OFF);
  r_a0 = skb_r32(SKB_STATE + 188u); SKB_CALL(08982578, tex && (flags & 0x84u) ? 0x0894D7A8u : 0x0894D7C4u, 0x0894D6C0u);
  skb_w32(SKB_STATE + 192u, 0u);
 }
 r_a0 = skb_r32(p + 12u); r_a1 = skb_r32(p + 16u); r_a2 = skb_r32(p + 20u); r_a3 = skb_r32(p + 24u); r_t0 = skb_r32(p + 28u);
 SKB_CALL(08982E6C, 0x0894D7E0u, 0x0894D6C0u);
 r_sp += 32u; r_ra = ra;
}

/* ---- 0894D7FC: material colour words, then 0894D6C0 ---- */
static void skb_n_0894D7FC(uint32_t p, uint32_t flags) {
 SKB_ENTER(0x0894D7FCu);
 const uint32_t ra = r_ra; r_sp -= 16u;
 if (!skb_r32(p)) {
  skb_count(SKB_C_7FC_ZERO);
  r_a0 = p; r_a1 = skb_r32(skb_r32(p + 4u)); r_a2 = flags;
  SKB_CALL(0894D6C0, 0x0894D830u, 0x0894D7FCu);
  r_sp += 16u; r_ra = ra;
  return;
 }
 float *v = psp_cpu.v;
 if (!(flags & 0x40u)) {
  if (!(flags & 8u)) {
   skb_count(SKB_C_7FC_PLAIN);
   const uint32_t w[2] = { 0x5C000000u | (skb_r32(SKB_AMBIENT) & 0xFFFFFFu), 0x54000000u };
   skb_emit(w, 2);
   r_a0 = skb_r32(p); r_a1 = 0x54000000u;
   SKB_CALL(08982C74, 0x0894D884u, 0x0894D7FCu);
  } else {
   skb_count(SKB_C_7FC_8);
   const uint32_t m = skb_r32(p + 4u);
   skb_load_scale();
   const float A = skb_rf((m + 12u) & ~3u);
   v[96] = A; v[98] = 255.0f;
   const float a[4] = { A, A, A, 1.0f };
   int32_t ia[4];
   for (unsigned i = 0; i < 4; i++) {
    const float x = skb_vmul(a[i], v[i]), k = v[98];
    ia[i] = skb_f2iz23(skb_vout(skb_vin(x) * skb_vin(k), (skb_fb(x) ^ skb_fb(k)) & 0x80000000u));
    v[32 + i] = skb_bf((uint32_t)ia[i]);
   }
   const uint32_t w1 = skb_i2uc(ia);
   v[4] = skb_bf(w1);
   skb_pfx_eaten();
   const uint32_t base = skb_r32(p);
   const uint32_t w[3] = { 0x54000000u | (w1 & 0xFFFFFFu), 0x10000000u | ((base >> 24) << 16), 0x0A000000u | (base & 0xFFFFFFu) };
   skb_emit(w, 3);
  }
 } else {
  const int mulq = (flags & 8u) != 0;
  skb_count(mulq ? SKB_C_7FC_48 : SKB_C_7FC_40);
  if (!mulq) {
   const uint32_t w[2] = { 0x5C000000u | (skb_r32(SKB_AMBIENT) & 0xFFFFFFu), 0x54000000u };
   skb_emit(w, 2);
  }
  const uint32_t m = skb_r32(p + 4u);
  const uint32_t rgba = skb_r32(m + 4u);
  const uint32_t d = skb_r32(SKB_DL);
  skb_load_scale();
  v[98] = 255.0f; v[99] = skb_bf(0x3B808081u);
  uint32_t w1, w2;
  skb_colour_pair(m, mulq, 1, rgba, &w1, &w2);
  const uint32_t base = skb_r32(p);
  const uint32_t w[5] = { 0x5D000000u | (rgba >> 24), (mulq ? 0x54000000u : 0x55000000u) | (w1 & 0xFFFFFFu),
                          0x56000000u | (w2 & 0xFFFFFFu), 0x10000000u | ((base >> 24) << 16), 0x0A000000u | (base & 0xFFFFFFu) };
  skb_wblock(d, w, 5);
  skb_w32(SKB_DL, d + 20u);
 }
 const uint32_t ext = skb_r32(skb_r32(p + 4u));
 if (ext && skb_r32(ext)) {
  skb_count(SKB_C_7FC_TAIL);
  const uint32_t w[2] = { 0x1E000001u, 0x17000001u };
  skb_emit(w, 2);
 }
 r_sp += 16u; r_ra = ra;
}

/* ---- 0894E588: environment map (TGEN matrix + coefficients), then 0894D6C0 ---- */
static void skb_n_0894E588(uint32_t matrix, uint32_t mesh, uint32_t flags, uint32_t fx) {
 SKB_ENTER(0x0894E588u);
 skb_count(SKB_C_588);
 const uint32_t ra = r_ra; r_sp -= 96u;
 const uint32_t texture = skb_r32(fx + 4u);
 if (!texture) { skb_count(SKB_C_588_EARLY); r_sp += 96u; r_ra = ra; return; }
 const float k255 = skb_bf(0x437F0000u);
 float x = psp_fmul(skb_rf(fx + 8u), k255);
 if (psp_fpu_trap_pending()) psp_unimplemented(0x0894E5D8u, "FPU exception");
 const uint32_t c1 = psp_f32_to_i32(x, (int)(psp_cpu.fcr31 & 3));
 if (psp_fpu_trap_pending()) psp_unimplemented(0x0894E5DCu, "FPU exception");
 x = psp_fmul(skb_rf(fx + 16u), k255);
 if (psp_fpu_trap_pending()) psp_unimplemented(0x0894E5E8u, "FPU exception");
 const uint32_t c2 = psp_f32_to_i32(x, (int)(psp_cpu.fcr31 & 3));
 if (psp_fpu_trap_pending()) psp_unimplemented(0x0894E5ECu, "FPU exception");
 if (c1 + c2 == 0u) { skb_count(SKB_C_588_EARLY); r_sp += 96u; r_ra = ra; return; }
 const uint32_t frame = skb_r32(fx);
 if (frame) { r_a0 = frame; SKB_CALL(08976CA0, 0x0894E614u, 0x0894E588u); }
 else { r_a0 = skb_r32(skb_r32(skb_r32(SKB_RS_TABLE)) + 4u); SKB_CALL(08976CA0, 0x0894E62Cu, 0x0894E588u); }
 const uint32_t ltm = r_v0;
 r_a0 = SKB_ENV_INV; r_a1 = ltm; SKB_CALL(08991E84, 0x0894E644u, 0x0894E588u);
 r_a0 = SKB_ENV_MUL; r_a1 = matrix; r_a2 = SKB_ENV_INV; SKB_CALL(08991D30, 0x0894E65Cu, 0x0894E588u);
 const float h = skb_bf(0xBF000000u);
 const float m0 = skb_rf(SKB_ENV_MUL), m1 = skb_rf(SKB_ENV_MUL + 4u), m4 = skb_rf(SKB_ENV_MUL + 16u);
 const float m5 = skb_rf(SKB_ENV_MUL + 20u), m8 = skb_rf(SKB_ENV_MUL + 32u), m9 = skb_rf(SKB_ENV_MUL + 36u);
 const float r0 = psp_fmul(m0, h);
 if (psp_fpu_trap_pending()) psp_unimplemented(0x0894E66Cu, "FPU exception");
 const float r1 = psp_fmul(m1, h);
 if (psp_fpu_trap_pending()) psp_unimplemented(0x0894E674u, "FPU exception");
 const float r4 = psp_fmul(m4, h);
 if (psp_fpu_trap_pending()) psp_unimplemented(0x0894E680u, "FPU exception");
 const float r5 = psp_fmul(m5, h);
 if (psp_fpu_trap_pending()) psp_unimplemented(0x0894E694u, "FPU exception");
 const float r8 = psp_fmul(m8, h);
 if (psp_fpu_trap_pending()) psp_unimplemented(0x0894E698u, "FPU exception");
 const float r9 = psp_fmul(m9, h);
 if (psp_fpu_trap_pending()) psp_unimplemented(0x0894E6ACu, "FPU exception");
 const uint32_t t[12] = { skb_fb(r0), skb_fb(r1), 0u, skb_fb(r4), skb_fb(r5), 0u, skb_fb(r8), skb_fb(r9), 0u,
                          0x3F000000u, 0x3F000000u, 0x3F800000u };
 uint32_t w[16];
 w[0] = 0xC0000201u; w[1] = 0x40000000u;
 for (unsigned i = 0; i < 12; i++) w[2 + i] = 0x41000000u | (t[i] >> 8);
 uint32_t a = c1 | (c1 << 8); a |= a << 16;
 uint32_t b = c2 | (c2 << 8); b |= b << 16;
 w[14] = 0x54000000u | (a & 0xFFFFFFu);
 w[15] = 0x56000000u | (b & 0xFFFFFFu);
 skb_emit(w, 16);
 r_a0 = mesh; r_a1 = texture; r_a2 = flags; SKB_CALL(0894D6C0, 0x0894E818u, 0x0894E588u);
 r_sp += 96u; r_ra = ra;
}

/* ---- 08952074: the MatFX skinned atomic ---- */
/* bone matrices of mesh i: 089827B0(n, palette + index*64) */
static void skb_bones(uint32_t geo, uint32_t i, uint32_t palette, uint32_t ret) {
 const uint32_t ranges = skb_r32(geo + 64u), runs = skb_r32(geo + 68u);
 const uint32_t first = (skb_r8(ranges + 2u * i) << 1) & 0xFFu, count = skb_r8(ranges + 2u * i + 1u);
 uint32_t n = 0;
 for (uint32_t j = 0; j < count; j++) {
  const uint32_t at = first + 2u * j;
  const uint32_t len = skb_r8(runs + at + 1u);
  uint32_t mtx = palette + skb_r8(runs + at) * 64u;
  for (uint32_t k = 0; k < len; k++, mtx += 64u) {
   r_a0 = n++; r_a1 = mtx; SKB_CALL(089827B0, ret, 0x08952074u);
  }
 }
}
/* RwRenderState get (+0x24) / set (+0x20) through the engine table */
static inline void skb_rs(uint32_t slot, uint32_t a0, uint32_t a1, uint32_t ret) {
 const uint32_t fn = skb_r32(skb_r32(SKB_RS_TABLE) + slot);
 r_a0 = a0; r_a1 = a1; r_a2 = fn; skb_jalr(fn, ret, 0x08952074u);
}
static void skb_n_08952074(uint32_t ctx, uint32_t atomic, uint32_t mode, uint32_t flags) {
 SKB_ENTER(0x08952074u);
 skb_count(SKB_C_074);
 const uint32_t ra = r_ra; r_sp -= 112u;
 const uint32_t sp = r_sp, list = ctx + 32u;
 const uint32_t geo = skb_r32(skb_r32(atomic + 24u) + skb_r32(SKB_HIER_OFF));   /* 08950E10 */
 const uint32_t palette = skb_r32(SKB_PALETTE);                                /* 08950CD4 */
 uint32_t matrix = SKB_IDENTITY;
 if ((mode & 0xFFu) == 1u) { r_a0 = skb_r32(atomic + 4u); SKB_CALL(08976CA0, 0x089520E0u, 0x08952074u); matrix = r_v0; }
 const uint32_t count = skb_r16(ctx + 30u);
 r_a0 = count; SKB_CALL(0898A534, 0x08952108u, 0x08952074u);
 SKB_CALL(0897E100, 0x08952110u, 0x08952074u);
 int32_t first2 = (int32_t)count + 1;
 int pass2 = 0;
 if (!(skb_r32(SKB_FLAGS) & 4u)) {
  const uint32_t w[4] = { 0x55000000u, 0x5CFFFFFFu, 0x57000000u, 0x53000000u | ((flags >> 3) & 1u) };
  skb_emit_state(w, 4);
  skb_load_scale();
  psp_cpu.v[98] = 255.0f; skb_pfx_eaten();
  psp_cpu.v[99] = skb_bf(0x3B808081u);
 }
 for (uint32_t i = 0; i < count; i++) {
  skb_bones(geo, i, palette, 0x08952230u);
  const uint32_t e = list + 32u * i;
  uint32_t m = 0, fx = 0;
  if (!(skb_r32(SKB_FLAGS) & 4u)) {
   m = skb_r32(e + 4u);
   r_a0 = m; r_a1 = flags; SKB_CALL(089675A4, 0x0895228Cu, 0x08952074u);
   fx = skb_r32(m + skb_r32(SKB_MATFX_OFF));
  } else skb_count(SKB_C_074_NOFX);
  const uint32_t type = fx ? skb_r32(fx + 96u) : 0u;
  const uint32_t u = type - 2u;
  if (u == 2u || u == 4u) {
   skb_count(u == 2u ? SKB_C_074_T4 : SKB_C_074_T6);
   uint32_t p = 0, arg = 0;
   if (u == 4u) { p = skb_r32(m + skb_r32(SKB_MATFX_OFF)); arg = p + 48u; }
   if (!p) arg = skb_r32(m + skb_r32(SKB_MATFX_OFF));
   const uint32_t fn = skb_r32(SKB_FN_DUAL);
   r_a0 = e; r_a1 = flags; r_a2 = arg; r_a3 = p; r_t0 = fn; skb_jalr(fn, 0x08952374u, 0x08952074u);
  } else if (u == 3u) {
   skb_count(SKB_C_074_T5);
   const uint32_t arg = skb_r32(m + skb_r32(SKB_MATFX_OFF)), fn = skb_r32(SKB_FN_UV);
   r_a0 = e; r_a1 = flags; r_a2 = arg; r_a3 = fn; skb_jalr(fn, 0x08952320u, 0x08952074u);
  } else {
   if (u < 2u) { skb_count(SKB_C_074_T23); if ((int32_t)i < first2) first2 = (int32_t)i; pass2 = 1; }
   else skb_count(SKB_C_074_OTHER);
   r_a0 = e; r_a1 = flags; SKB_CALL(0894D7FC, 0x089522F8u, 0x08952074u);
  }
 }
 if (!(skb_r32(SKB_FLAGS) & 4u)) {
  if (!pass2) SKB_CALL(089676A0, 0x089523C4u, 0x08952074u);
  else {
   skb_count(SKB_C_074_PASS2);
   skb_rs(36u, 10u, sp, 0x089523E4u);      skb_rs(32u, 10u, 5u, 0x089523F8u);
   skb_rs(36u, 11u, sp + 4u, 0x0895240Cu); skb_rs(32u, 11u, 2u, 0x08952420u);
   skb_rs(36u, 8u, sp + 8u, 0x08952434u);  skb_rs(32u, 8u, 0u, 0x08952448u);
   skb_rs(36u, 12u, sp + 12u, 0x0895245Cu); skb_rs(32u, 12u, 1u, 0x08952470u);
   skb_rs(36u, 14u, sp + 16u, 0x08952484u);
   if (skb_r32(sp + 16u)) { skb_rs(36u, 15u, sp + 20u, 0x089524A4u); skb_rs(32u, 15u, 0u, 0x089524B8u); }
   SKB_CALL(0897E100, 0x089524C0u, 0x08952074u);
   const uint32_t w[3] = { 0x5D0000FFu, 0x56000000u, 0x53000000u };
   skb_emit_state(w, 3);
   for (int32_t i = first2; i < (int32_t)count; i++) {
    const uint32_t e = list + 32u * (uint32_t)i, m = skb_r32(e + 4u);
    const uint32_t q = skb_r32(m + skb_r32(SKB_MATFX_OFF));
    if (!q) continue;
    const uint32_t type = skb_r32(q + 96u);
    if (type != 2u && type != 3u) continue;
    skb_count(SKB_C_074_ENV);
    uint32_t arg = skb_r32(m + skb_r32(SKB_MATFX_OFF));
    if (type != 2u) arg += 48u;
    skb_bones(geo, (uint32_t)i, palette, 0x08952604u);
    const uint32_t fn = skb_r32(SKB_FN_ENV);
    r_a0 = matrix; r_a1 = e; r_a2 = flags; r_a3 = arg; r_t0 = fn; skb_jalr(fn, 0x08952640u, 0x08952074u);
   }
   SKB_CALL(0894DCB0, 0x08952678u, 0x08952074u);
   skb_rs(32u, 10u, skb_r32(sp), 0x08952690u);
   skb_rs(32u, 11u, skb_r32(sp + 4u), 0x089526A4u);
   skb_rs(32u, 8u, skb_r32(sp + 8u), 0x089526B8u);
   skb_rs(32u, 12u, skb_r32(sp + 12u), 0x089526CCu);
   if (skb_r32(sp + 16u)) skb_rs(32u, 15u, skb_r32(sp + 20u), 0x089526ECu);
   SKB_CALL(089676A0, 0x089526F4u, 0x08952074u);
  }
 }
 r_sp += 112u; r_ra = ra;
}

/* ---- 08951FFC: skinned or plain MatFX atomic ---- */
static void skb_n_08951FFC(uint32_t ctx, uint32_t atomic, uint32_t mode, uint32_t flags) {
 SKB_ENTER(0x08951FFCu);
 const uint32_t ra = r_ra; r_sp -= 16u;
 const uint32_t w = skb_r32(skb_r32(atomic + 24u) + skb_r32(SKB_FLAG_OFF));
 r_a0 = ctx; r_a1 = atomic; r_a2 = mode & 0xFFu; r_a3 = flags;
 if ((w >> 28) & 2u) { skb_count(SKB_C_FFC_SKIN); SKB_CALL(08952074, 0x0895204Cu, 0x08951FFCu); }
 else { skb_count(SKB_C_FFC_PLAIN); SKB_CALL(0894DF94, 0x08952068u, 0x08951FFCu); }
 r_sp += 16u; r_ra = ra;
}

#if SHO_FIX_SKB_HOST
/* ---- native bind and draw (SHO_FIX_SKB_HOST) ----
 * Vita C. Every object is mapped once, read and written through the pointer;
 * unmapped objects read as zero, as psp_read32 did. Guest registers are used
 * only to call guest code. Fields a guest callback may change are read after
 * it, through the same live pointer. The libgu leaves are the ngu entries of
 * their wrappers (prepare_ngu.py: these leaves have no other body with
 * SHO_NGU_NO_SHADOW, and with it off their bodies only write GE words). */
#include "ngu_calls.h"
#define SKB_G_BASE 0x08D856B0u   /* light bookkeeping .. render state .. matrix stack */
#define SKB_G_SIZE 0x7E50u
#define SKB_X_BASE SKB_MATFX_OFF /* MatFX and engine globals, to 08CF8638 */
#define SKB_X_SIZE 0x640u
#define SKB_LIGHTS 0x08D856B4u
#define SKB_DIRTY_STATE 1u
#define SKB_DIRTY_LIGHTS 2u
#define SKB_DIRTY_LAST_RAS 4u
typedef struct { uint8_t *g, *x; unsigned dirty; } skb_host;
#define SKB_GS(h) ((h)->g + (SKB_STATE - SKB_G_BASE))
#define SKB_XW(h, a) skb_ld((h)->x, (a) - SKB_X_BASE)
static const uint8_t skb_zero[1024] __attribute__((aligned(4), unused));
static inline uint32_t skb_ld(const void *p, uint32_t o) { uint32_t v; memcpy(&v, (const uint8_t *)p + o, 4); return v; }
static inline uint32_t skb_ld16(const void *p, uint32_t o) { uint16_t v; memcpy(&v, (const uint8_t *)p + o, 2); return v; }
static inline float skb_ldf(const void *p, uint32_t o) { float v; memcpy(&v, (const uint8_t *)p + o, 4); return v; }
static inline void skb_st(void *p, uint32_t o, uint32_t v) { memcpy((uint8_t *)p + o, &v, 4); }
/* a guest object for reading; n is the end of the last field used, at most 1024 */
static inline const uint8_t *skb_obj(uint32_t a, uint32_t n) {
 const uint8_t *p = (const uint8_t *)psp_mem_read_ptr(a, n);
 return p ? p : skb_zero;
}
static inline int skb_host_open(skb_host *h) {
 h->g = (uint8_t *)psp_mem_ptr(SKB_G_BASE, SKB_G_SIZE);
 h->x = (uint8_t *)psp_mem_ptr(SKB_X_BASE, SKB_X_SIZE);
 h->dirty = 0;
 return h->g && h->x;
}
/* the write stamps of everything written through the pointers, once */
static inline void skb_host_close(const skb_host *h) {
 if (h->dirty & SKB_DIRTY_STATE) psp_mem_mark_write(SKB_STATE, 380u);
 if (h->dirty & SKB_DIRTY_LIGHTS) psp_mem_mark_write(SKB_LIGHTS, 20u);
 if (h->dirty & SKB_DIRTY_LAST_RAS) psp_mem_mark_write(SKB_LAST_RAS, 4u);
}
/* sceGuEnable/sceGuDisable: 089823C4 sends state n to the writer whose ngu
 * entry is ngu_set_enable(n, on), the NGU_ enum being the same list. Not 2
 * (scissor keeps its libgu context) and not 20, 21. */
static inline int skb_gu_native(uint32_t state) { return state < 20u && state != 2u; }
static void skb_gu_enable(uint32_t state, int on, uint32_t self) {
 if (skb_gu_native(state)) { ngu_set_enable((int)state, on); return; }
 r_a0 = state;
 if (on) psp_func_0898255C(); else psp_func_08982578();
 (void)self; SKB_BACK(self);
}

/* 089671D0 after ngu_rw_material: an unlit material forgets the lights (08969D50) */
static inline void skb_f_material_state(skb_host *h, uint32_t flags) {
 uint8_t *gs = SKB_GS(h);
 if (skb_ld(gs, 200u)) { skb_count((flags & 0x40u) ? SKB_C_1D0_LIT40 : SKB_C_1D0_LIT); return; }
 skb_count(SKB_C_1D0_PRELIT);
 uint8_t *lights = h->g + (SKB_LIGHTS - SKB_G_BASE);
 skb_st(lights, 0u, 4u); skb_st(lights, 4u, 0u); skb_st(lights, 12u, 0u); skb_st(lights, 16u, 0u);
 skb_st(gs, 200u, 0u); skb_st(gs, 208u, 0u); skb_st(gs, 216u, 0u); skb_st(gs, 224u, 0u); skb_st(gs, 232u, 0u);
 h->dirty |= SKB_DIRTY_STATE | SKB_DIRTY_LIGHTS;
}

/* 08967398 (and 08967684 around it): raster into the texture state */
static void skb_f_raster(const skb_host *h, uint32_t raster) {
 SKB_ENTER(0x08967398u);
 skb_count(SKB_C_398);
 r_a0 = raster; psp_func_088DE724(); SKB_BACK(0x08967398u);   /* the debug check, empty with SHO_R2_EMPTY */
 const uint8_t *r = skb_obj(raster, 36u);
 const uint8_t *pv = skb_obj(raster + skb_ld(h->g, SKB_RASTER_OFF - SKB_G_BASE), 88u);
 const uint32_t bits = (uint32_t)r[35] << 8;
 uint32_t levels = 1;
 if (bits & 0x8000u) {
  skb_count(SKB_C_398_MIP);
  const uint32_t mode = skb_ld(r, 12u);
  levels = mode == 0x200u ? 6u : mode == 0x100u ? 5u : mode == 0x80u ? 4u : mode == 0x40u ? 3u : mode == 0x20u ? 2u : 1u;
 }
 for (uint32_t i = 0; i < levels; i++) {
  const uint32_t w = skb_ld(pv, 8u * i);
  ngu_tex_image((int)i, (int)(w & 0x3FFu), (int)((w >> 10) & 0x3FFu), (w >> 20) & 0x3FFu, skb_ld(pv, 8u * i + 4u));
 }
 const uint32_t clut = bits & 0x6000u;
 if (clut) {
  skb_count(SKB_C_398_CLUT);
  const uint32_t v = clut >> 13;
  ngu_clut_load((int)((v | ((v & 1u) << 5)) & 0x22u), skb_ld(r, 8u));
 }
 ngu_tex_mode((int)skb_ld(pv, 80u), (int)(levels - 1u), 0, (int)skb_ld(pv, 84u));
}

/* 089675C0: wrap and filter of a texture, v0 = the packed bits */
static uint32_t skb_f_sampler(uint32_t texture) {
 SKB_ENTER(0x089675C0u);
 skb_count(SKB_C_5C0);
 const uint32_t f = skb_ld(skb_obj(texture, 84u), 80u);
 const uint32_t n1 = (f >> 8) & 0xFu, n2 = (f >> 12) & 0xFu, s = f & 0xFFu;
 const uint32_t x1 = (((n1 >> 1) & 1u) & (n1 & 1u)) | ((n1 >> 2) & 1u);
 const uint32_t x2 = (((n2 >> 1) & 1u) & (n2 & 1u)) | ((n2 >> 2) & 1u);
 const uint32_t lo = s < 3u ? s - 1u : s + 1u, hi = ~s & 1u;
 ngu_tex_wrap((int)x1, (int)x2);
 ngu_tex_filter((int)lo, (int)hi);
 return (n1 & 7u) | ((n2 & 7u) << 3) | ((s & 7u) << 6) | (x1 << 9) | (x2 << 12) | ((lo & 7u) << 15) | (hi << 18);
}

/* 0894D6C0: the texture state of a mesh (08D8B3F8 words stay the truth for the
 * dirty flush and the render-state getters), then the draw */
static void skb_f_draw(skb_host *h, uint32_t mesh, uint32_t texture, uint32_t flags) {
 SKB_ENTER(0x0894D6C0u);
 skb_count(SKB_C_6C0);
 uint8_t *gs = SKB_GS(h);
 uint32_t raster = 0;
 if (texture && (flags & 0x84u)) {
  raster = skb_ld(skb_obj(texture, 4u), 0u);
  if (SKB_XW(h, SKB_FLAGS) & 2u) raster = 0;
 }
 if (raster) {
  if (raster != SKB_XW(h, SKB_LAST_RAS)) {
   skb_count(SKB_C_6C0_BIND);
   skb_st(h->x, SKB_LAST_RAS - SKB_X_BASE, raster);
   skb_f_raster(h, raster);
   const uint32_t v = skb_f_sampler(texture);
   SKB_BACK(0x0894D6C0u);
   skb_st(gs, 4u, raster);
   skb_st(gs, 12u, v & 7u); skb_st(gs, 16u, (v >> 3) & 7u); skb_st(gs, 36u, (v >> 6) & 7u);
   skb_st(gs, 304u, (v >> 9) & 7u); skb_st(gs, 308u, (v >> 12) & 7u); skb_st(gs, 312u, (v >> 15) & 7u); skb_st(gs, 316u, (v >> 18) & 1u);
   h->dirty |= SKB_DIRTY_STATE | SKB_DIRTY_LAST_RAS;
  }
  if (!skb_ld(gs, 192u)) {
   skb_count(SKB_C_6C0_ON);
   skb_gu_enable(skb_ld(gs, 188u), 1, 0x0894D6C0u);
   skb_st(gs, 192u, 1u); h->dirty |= SKB_DIRTY_STATE;
  }
 } else if (skb_ld(gs, 192u)) {
  skb_count(SKB_C_6C0_OFF);
  skb_gu_enable(skb_ld(gs, 188u), 0, 0x0894D6C0u);
  skb_st(gs, 192u, 0u); h->dirty |= SKB_DIRTY_STATE;
 }
 const uint8_t *m = skb_obj(mesh, 32u);
 ngu_draw_array((int)skb_ld(m, 12u), skb_ld(m, 16u), (int)skb_ld(m, 20u), skb_ld(m, 24u), skb_ld(m, 28u));
}

/* 0894D7FC of a mesh with no prebuilt list (*mesh == 0): the material's texture */
static inline void skb_f_mesh_plain(skb_host *h, uint32_t mesh, uint32_t flags) {
 skb_count(SKB_C_7FC_ZERO);
 skb_f_draw(h, mesh, skb_r32(skb_r32(mesh + 4u)), flags);
}
#endif /* SHO_FIX_SKB_HOST */

#if SHO_FIX_SKB_ATOMIC
/* ---- the MatFX atomic (SHO_FIX_SKB_ATOMIC) ----
 * 08952074 (skinned) and 0894DF94 (plain) are one walk: for each mesh the
 * material, then its effect; the environment pass over the marked meshes.
 * Guest code is left in four places, each named at the call:
 *  - MatFX callbacks *08CF8024 (dual) and *08CF8028 (uv transform): types 4,
 *    5, 6, not seen on the street; *08CF8020 only if it is not 0894E588;
 *  - RwRenderState get/set (engine table): they own the dirty flags of
 *    08D8B3F8. The getter stores through a guest pointer, hence the only
 *    guest frame here, below sp while it runs;
 *  - the frame hierarchy sync 08979EB8, the matrix stack and flushes
 *    0898A1E8/0898A92C/0898A8EC/0898A534/0897E100 (their own native wrappers);
 *  - 0894D7FC of a prebuilt list (*mesh != 0): that path writes BASE+CALL.
 * The VFPU registers the prologue sets stay set: material code of the
 * callbacks and fallback bodies reads them. */
typedef struct {
 skb_host *h;
 uint32_t flags, count, list;        /* list: guest address of mesh 0 */
 uint32_t self;                      /* profiler tag of the entry */
 const uint8_t *skin;                /* skinned: geometry skin data, else NULL */
 uint32_t palette;
} skb_atomic;

static inline void skb_guest_call(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t self) {
 r_a0 = a0; r_a1 = a1; r_a2 = a2; r_a3 = a3; r_ra = self;
 psp_dispatch(fn);
 SKB_BACK(self);
}
/* 08976CA0 for its side effect: a dirty hierarchy syncs */
static inline void skb_sync_frame(uint32_t frame, uint32_t self) {
 const uint32_t root = skb_r32(frame + 160u);
 if (skb_r8(root + 3u) & 1u) { r_a0 = root; r_ra = self; psp_func_08979EB8(); SKB_BACK(self); }
}
/* the colour registers of the material code, as the prologues set them */
static inline void skb_matfx_vfpu(void) {
 skb_load_scale();
 const uint32_t one_255th = 0x3B808081u;
 psp_cpu.v[98] = 255.0f; skb_pfx_eaten();
 psp_cpu.v[99] = skb_bf(one_255th);
}
/* 089676A0: lighting off, texturing as the last mesh left it */
static inline void skb_f_mesh_end(skb_host *h) {
 uint8_t *gs = SKB_GS(h);
 ngu_rw_mesh_end();
 skb_st(gs, 192u, skb_ld(gs, 4u) != 0u); skb_st(gs, 200u, 0u);
 h->dirty |= SKB_DIRTY_STATE;
}
/* bone matrices of mesh i: runs of consecutive palette entries */
static void skb_f_bones(const skb_atomic *a, uint32_t i) {
 const uint8_t *range = skb_obj(skb_ld(a->skin, 64u) + 2u * i, 2u);
 const uint32_t first = ((uint32_t)range[0] << 1) & 0xFFu, count = range[1];
 const uint8_t *run = skb_obj(skb_ld(a->skin, 68u) + first, count * 2u);
 int slot = 0;
 for (uint32_t j = 0; j < count; j++) {
  uint32_t matrix = a->palette + (uint32_t)run[2u * j] * 64u;
  for (uint32_t k = run[2u * j + 1u]; k; k--, matrix += 64u) ngu_bone_matrix(slot++, matrix);
 }
}
/* 0894E588: the second pass of a mesh. The coefficients decide if it draws; the
 * effect's frame (or the camera's) syncs as the LTM read did. */
static void skb_f_env(skb_host *h, uint32_t mesh, uint32_t flags, uint32_t fx) {
 SKB_ENTER(0x0894E588u);
 const uint8_t *effect = skb_obj(fx, 20u);
 const uint32_t texture = skb_ld(effect, 4u);
 if (!texture) { skb_count(SKB_C_F_ENV_SKIP); return; }
 const int rounding = (int)(psp_cpu.fcr31 & 3u);
 const uint32_t c1 = psp_f32_to_i32(skb_ldf(effect, 8u) * 255.0f, rounding);
 const uint32_t c2 = psp_f32_to_i32(skb_ldf(effect, 16u) * 255.0f, rounding);
 if (c1 + c2 == 0u) { skb_count(SKB_C_F_ENV_SKIP); return; }
 skb_count(SKB_C_F_ENV);
 uint32_t frame = skb_ld(effect, 0u);
 if (!frame) frame = skb_r32(skb_r32(SKB_XW(h, SKB_RS_TABLE)) + 4u);
 skb_sync_frame(frame, 0x0894E588u);
 skb_f_draw(h, mesh, texture, flags);
}
/* one mesh after its material: returns 1 when it wants the environment pass */
static int skb_f_effect(const skb_atomic *a, uint32_t mesh, uint32_t material) {
 skb_host *h = a->h;
 const uint32_t fx = material ? skb_r32(material + SKB_XW(h, SKB_MATFX_OFF)) : 0u;
 const uint32_t kind = (fx ? skb_ld(skb_obj(fx, 100u), 96u) : 0u) - 2u;
 if (kind == 2u || kind == 4u) {   /* dual: fx, or for type 6 fx + 0x30 and fx */
  skb_count(SKB_C_F_CB);
  skb_guest_call(SKB_XW(h, SKB_FN_DUAL), mesh, a->flags, kind == 4u ? fx + 48u : fx, kind == 4u ? fx : 0u, a->self);
  return 0;
 }
 if (kind == 3u) {
  skb_count(SKB_C_F_CB);
  skb_guest_call(SKB_XW(h, SKB_FN_UV), mesh, a->flags, fx, 0u, a->self);
  return 0;
 }
 if (skb_r32(mesh)) {
  skb_count(SKB_C_F_LIST);
  r_a0 = mesh; r_a1 = a->flags; r_ra = a->self;
  psp_func_0894D7FC();
  SKB_BACK(a->self);
 } else {
  skb_f_mesh_plain(h, mesh, a->flags);
  SKB_BACK(a->self);
 }
 return kind < 2u;
}
/* RwRenderState through the engine table: +0x24 get(state, guest pointer), +0x20 set(state, value) */
static inline void skb_rs_get(const skb_atomic *a, uint32_t state, uint32_t slot) {
 skb_guest_call(skb_r32(SKB_XW(a->h, SKB_RS_TABLE) + 36u), state, slot, 0u, 0u, a->self);
}
static inline void skb_rs_set(const skb_atomic *a, uint32_t state, uint32_t value) {
 skb_guest_call(skb_r32(SKB_XW(a->h, SKB_RS_TABLE) + 32u), state, value, 0u, 0u, a->self);
}
/* the second pass: additive, no depth write, no fog, the marked meshes again */
#ifndef SHO_DIAG_SKB_NO_ENV
#define SHO_DIAG_SKB_NO_ENV 0   /* 1: the env pass skipped (vrw157d A/B); vrw157d showed this path is not linked in the vrw builds */
#endif
static void skb_f_env_pass(const skb_atomic *a, uint32_t first, uint32_t matrix) {
 skb_host *h = a->h;
 skb_count(SKB_C_074_PASS2);
#if SHO_DIAG_SKB_NO_ENV
 (void)h; (void)first; (void)matrix; return;
#endif
 const uint32_t sp = r_sp, saved = sp - 32u;
 r_sp = saved;
 skb_rs_get(a, 10u, saved);      skb_rs_set(a, 10u, 5u);
 skb_rs_get(a, 11u, saved + 4u); skb_rs_set(a, 11u, 2u);
 skb_rs_get(a, 8u, saved + 8u);  skb_rs_set(a, 8u, 0u);
 skb_rs_get(a, 12u, saved + 12u); skb_rs_set(a, 12u, 1u);
 skb_rs_get(a, 14u, saved + 16u);
 const uint32_t fog = skb_r32(saved + 16u);
 if (fog) { skb_rs_get(a, 15u, saved + 20u); skb_rs_set(a, 15u, 0u); }
 r_ra = a->self; psp_func_0897E100(); SKB_BACK(a->self);
 for (uint32_t i = first; i < a->count; i++) {
  const uint32_t mesh = a->list + 32u * i;
  const uint32_t fx = skb_r32(skb_r32(mesh + 4u) + SKB_XW(h, SKB_MATFX_OFF));
  if (!fx) continue;
  const uint32_t type = skb_ld(skb_obj(fx, 100u), 96u);
  if (type != 2u && type != 3u) continue;
  skb_count(SKB_C_074_ENV);
  if (a->skin) skb_f_bones(a, i);
  const uint32_t effect = type == 2u ? fx : fx + 48u, fn = SKB_XW(h, SKB_FN_ENV);
  if (fn == 0x0894E588u) { skb_f_env(h, mesh, a->flags, effect); SKB_BACK(a->self); }
  else { skb_count(SKB_C_F_CB); skb_guest_call(fn, matrix, mesh, a->flags, effect, a->self); }
 }
 ngu_rw_uv_transform_end();      /* 0894DCB0 */
 skb_rs_set(a, 10u, skb_r32(saved));
 skb_rs_set(a, 11u, skb_r32(saved + 4u));
 skb_rs_set(a, 8u, skb_r32(saved + 8u));
 skb_rs_set(a, 12u, skb_r32(saved + 12u));
 if (fog) skb_rs_set(a, 15u, skb_r32(saved + 20u));
 r_sp = sp;
}
/* 08952074(ctx, atomic, mode, flags) */
static void skb_f_skinned(skb_host *h, uint32_t ctx, uint32_t atomic, uint32_t mode, uint32_t flags) {
 SKB_ENTER(0x08952074u);
 skb_count(SKB_C_F_SKIN);
 const uint8_t *object = skb_obj(atomic, 28u);
 const uint8_t *header = skb_obj(ctx, 32u);
 skb_atomic a = { .h = h, .flags = flags, .count = skb_ld16(header, 30u), .list = ctx + 32u, .self = 0x08952074u,
                  .skin = skb_obj(skb_r32(skb_ld(object, 24u) + SKB_XW(h, SKB_HIER_OFF)), 72u),
                  .palette = SKB_XW(h, SKB_PALETTE) };
 uint32_t matrix = SKB_IDENTITY;
 if ((mode & 0xFFu) == 1u) {
  const uint32_t frame = skb_ld(object, 4u);
  skb_sync_frame(frame, a.self);
  matrix = frame + 80u;
 }
 r_ra = a.self; psp_func_0898A534(); SKB_BACK(a.self);
 r_ra = a.self; psp_func_0897E100(); SKB_BACK(a.self);
 if (!(SKB_XW(h, SKB_FLAGS) & 4u)) skb_matfx_vfpu();
 uint32_t first = a.count + 1u;
 int env = 0;
 for (uint32_t i = 0; i < a.count; i++) {
  skb_f_bones(&a, i);
  const uint32_t mesh = a.list + 32u * i;
  uint32_t material = 0;
  if (!(SKB_XW(h, SKB_FLAGS) & 4u)) {
   material = skb_r32(mesh + 4u);
   ngu_rw_material(material, flags);
   skb_f_material_state(h, flags);
  } else skb_count(SKB_C_074_NOFX);
  if (skb_f_effect(&a, mesh, material)) { if (i < first) first = i; env = 1; }
 }
 if (SKB_XW(h, SKB_FLAGS) & 4u) return;
 if (env) skb_f_env_pass(&a, first, matrix);
 skb_f_mesh_end(h);
}
/* 0894DF94(header, atomic, mode, flags): the frame's LTM on the world matrix
 * stack around the meshes, unless it is an identity */
static void skb_f_plain(skb_host *h, uint32_t header, uint32_t atomic, uint32_t mode, uint32_t flags) {
 SKB_ENTER(0x0894DF94u);
 skb_count(SKB_C_F_PLAIN);
 skb_atomic a = { .h = h, .flags = flags, .count = skb_ld16(skb_obj(header, 32u), 30u), .list = header + 32u, .self = 0x0894DF94u };
 const uint32_t end = a.list + a.count * 32u, ltm = skb_r32(end + 72u);
 const int keep = (skb_r32(ltm + 12u) & 0x20000u) != 0;
 if (!keep) {
  r_ra = a.self; psp_func_0898A1E8(); SKB_BACK(a.self);
  /* 0898A92C takes the matrix by guest address; the rows stay in M000 as lv.q/vidt leave them */
  uint32_t m[16];
  memcpy(m, skb_obj(ltm, 64u), 64);
  m[3] = m[7] = m[11] = 0; m[15] = 0x3F800000u;
  for (unsigned row = 0; row < 4; row++) for (unsigned i = 0; i < 4; i++) memcpy(&psp_cpu.v[row * 32u + i], &m[row * 4u + i], 4);
  const uint32_t sp = r_sp;
  r_sp = sp - 96u;
  skb_wblock(r_sp + 32u, m, 16);
  r_a0 = r_sp + 32u; r_ra = a.self; psp_func_0898A92C(); SKB_BACK(a.self);
  r_sp = sp;
 }
 r_ra = a.self; psp_func_0898A534(); SKB_BACK(a.self);
 r_ra = a.self; psp_func_0897E100(); SKB_BACK(a.self);
 if (!skb_r32(a.list)) skb_matfx_vfpu();
 skb_st(h->x, SKB_LAST_RAS - SKB_X_BASE, 0xFFFFFFFFu);
 h->dirty |= SKB_DIRTY_LAST_RAS;
 uint32_t first = a.count + 1u;
 int env = 0;
 for (uint32_t i = 0; i < a.count; i++) {
  const uint32_t mesh = a.list + 32u * i;
  const uint8_t *m = skb_obj(mesh, 8u);
  const uint32_t material = skb_ld(m, 4u);
  if (!skb_ld(m, 0u)) { ngu_rw_material(material, flags); skb_f_material_state(h, flags); }
  if (skb_f_effect(&a, mesh, material)) { if (i < first) first = i; env = 1; }
 }
 if (SKB_XW(h, SKB_FLAGS) & 2u) env = 0;
 const uint32_t list = skb_r32(end);
 if (list) {   /* a prebuilt list closes the atomic, with the texture state it leaves */
  r_a0 = list; r_ra = a.self; psp_func_08982C74(); SKB_BACK(a.self);
  const uint32_t state = skb_r32(end + a.count * 64u - 40u);
  const uint8_t *t = skb_obj(state, 32u);
  if (skb_ld(t, 0u)) {
   uint8_t *gs = SKB_GS(h);
   skb_st(gs, 4u, skb_ld(t, 0u)); skb_st(gs, 8u, 0u); skb_st(gs, 12u, skb_ld(t, 4u)); skb_st(gs, 16u, skb_ld(t, 8u));
   skb_st(gs, 36u, skb_ld(t, 12u)); skb_st(gs, 304u, skb_ld(t, 16u)); skb_st(gs, 308u, skb_ld(t, 20u));
   skb_st(gs, 312u, skb_ld(t, 24u)); skb_st(gs, 316u, skb_ld(t, 28u));
   h->dirty |= SKB_DIRTY_STATE;
  }
 }
 if (env) {
  uint32_t matrix = 0x089EC950u;
  if ((mode & 0xFFu) == 1u) {
   const uint32_t frame = skb_r32(atomic + 4u);
   skb_sync_frame(frame, a.self);
   matrix = frame + 80u;
  }
  skb_f_env_pass(&a, first, matrix);
 }
 skb_f_mesh_end(h);
 if (!keep) { r_ra = a.self; psp_func_0898A8EC(); SKB_BACK(a.self); }
}
#endif /* SHO_FIX_SKB_ATOMIC */

/* ---- wrapper entries: guest ABI in, 1 = handled ---- */
/* Paths the lockstep proof (route, zones 13/25/32/199) never reached run the
 * original unless built with SHO_SKIN_B_UNPROVEN=1 (the shadow build runs
 * them all): 08952074 with material binding (*08CF8298 & 4 clear), 0894E588,
 * 0894D7FC's colour paths (*mesh != 0), 0894D6C0's texture disable,
 * 08967398's mip-level and no-CLUT rasters. */
#ifndef SKB_UNPROVEN
#define SKB_UNPROVEN 0
#endif
static __attribute__((unused)) int skb_unproven(void) { skb_count(SKB_C_UNPROVEN); return 0; }
static __attribute__((unused)) int skb_08951FFC(void) { SKB_SCOPE(skb_n_08951FFC(r_a0, r_a1, r_a2, r_a3)); return 1; }
/* Fable A4: 08952074's material branch (*08CF8298 & 4 clear, every normal
 * draw of a MatFX skinned atomic on the device) runs natively unless built
 * with SKB_MATFX_MATERIAL 0 (env SHO_A4_MATFX_NATIVE=0). Proof: host test
 * tests/a4_skin_native_test.py against the recompiled body (GE words, call
 * order and arguments, the VFPU colour registers its callees read). */
#ifndef SKB_MATFX_MATERIAL
#define SKB_MATFX_MATERIAL 1
#endif
static __attribute__((unused)) int skb_08952074(void) {
#if SHO_FIX_SKB_ATOMIC
 { skb_host h;
   if (skb_host_open(&h)) {
    const uint32_t ra = r_ra, sp = r_sp;
    SKB_SCOPE(skb_f_skinned(&h, r_a0, r_a1, r_a2, r_a3));
    skb_host_close(&h); r_sp = sp; r_ra = ra;
    return 1;
   } }
#endif
 if (!SKB_UNPROVEN && !SKB_MATFX_MATERIAL && !(skb_r32(SKB_FLAGS) & 4u)) return skb_unproven();
 SKB_SCOPE(skb_n_08952074(r_a0, r_a1, r_a2, r_a3));
 return 1;
}
/* 0894DF94: only with SHO_FIX_SKB_ATOMIC (prepare_skin_b hooks it); 0 runs the original */
static __attribute__((unused)) int skb_0894DF94(void) {
#if SHO_FIX_SKB_ATOMIC
 { skb_host h;
   if (skb_host_open(&h)) {
    const uint32_t ra = r_ra, sp = r_sp;
    SKB_SCOPE(skb_f_plain(&h, r_a0, r_a1, r_a2, r_a3));
    skb_host_close(&h); r_sp = sp; r_ra = ra;
    return 1;
   } }
#endif
 return 0;
}
static __attribute__((unused)) int skb_0894E588(void) {
#if SHO_FIX_SKB_ATOMIC
 { skb_host h;
   if (skb_host_open(&h)) {
    SKB_SCOPE(skb_f_env(&h, r_a1, r_a2, r_a3));
    skb_host_close(&h);
    return 1;
   } }
#endif
 if (!SKB_UNPROVEN) return skb_unproven();
 SKB_SCOPE(skb_n_0894E588(r_a0, r_a1, r_a2, r_a3));
 return 1;
}
static __attribute__((unused)) int skb_0894D7FC(void) {
#if SHO_FIX_SKB_HOST
 if (!skb_r32(r_a0)) {
  skb_host h;
  if (skb_host_open(&h)) {
   SKB_SCOPE(skb_f_mesh_plain(&h, r_a0, r_a1));
   skb_host_close(&h);
   return 1;
  }
 }
#endif
 if (!SKB_UNPROVEN && skb_r32(r_a0)) return skb_unproven();
 SKB_SCOPE(skb_n_0894D7FC(r_a0, r_a1));
 return 1;
}
static __attribute__((unused)) int skb_0894D6C0(void) {
#if SHO_FIX_SKB_HOST
 { skb_host h;
   if (skb_host_open(&h)) {
    SKB_SCOPE(skb_f_draw(&h, r_a0, r_a1, r_a2));
    skb_host_close(&h);
    return 1;
   } }
#endif
 if (!SKB_UNPROVEN) {   /* texture disable (ras 0 while enabled) never ran in the proof */
  const uint32_t ras = (r_a1 && (r_a2 & 0x84u) && !(skb_r32(SKB_FLAGS) & 2u)) ? skb_r32(r_a1) : 0u;
  if (!ras && skb_r32(SKB_STATE + 192u)) return skb_unproven();
 }
 SKB_SCOPE(skb_n_0894D6C0(r_a0, r_a1, r_a2));
 return 1;
}
static __attribute__((unused)) int skb_089675A4(void) {
#if SHO_FIX_SKB_HOST
 { skb_host h;
   if (skb_host_open(&h)) {
    SKB_SCOPE(SKB_ENTER(0x089675A4u); skb_count(SKB_C_5A4); ngu_rw_material(r_a0, r_a1); skb_f_material_state(&h, r_a1));
    skb_host_close(&h);
    return 1;
   } }
#endif
 SKB_SCOPE(skb_n_089675A4(r_a0, r_a1));
 return 1;
}
static __attribute__((unused)) int skb_089675C0(void) {
 uint32_t v;
#if SHO_FIX_SKB_HOST
 SKB_SCOPE(v = skb_f_sampler(r_a0));
#else
 SKB_SCOPE(v = skb_n_089675C0(r_a0));
#endif
 r_v0 = v;
 return 1;
}
static __attribute__((unused)) int skb_08967684(void) {
#if SHO_FIX_SKB_HOST
 { skb_host h;
   if (skb_host_open(&h)) { SKB_SCOPE(skb_count(SKB_C_684); skb_f_raster(&h, r_a0)); return 1; } }
#endif
 SKB_SCOPE(skb_n_08967684(r_a0));
 return 1;
}
static __attribute__((unused)) int skb_08967398(void) {
#if SHO_FIX_SKB_HOST
 { skb_host h;
   if (skb_host_open(&h)) { SKB_SCOPE(skb_f_raster(&h, r_a0)); return 1; } }
#endif
 if (!SKB_UNPROVEN) {   /* mip levels / no CLUT never ran in the proof */
  const uint32_t s1 = skb_r8(r_a0 + 35u) << 8;
  if ((s1 & 0x8000u) || !(s1 & 0x6000u)) return skb_unproven();
 }
 SKB_SCOPE(skb_n_08967398(r_a0));
 return 1;
}
/* ngu_rw_material already ran in the wrapper */
static __attribute__((unused)) int skb_089671D0(void) {
#if SHO_FIX_SKB_HOST
 { skb_host h;
   if (skb_host_open(&h)) {
    SKB_SCOPE(skb_f_material_state(&h, r_a1));
    skb_host_close(&h);
    return 1;
   } }
#endif
 int handled;
 SKB_SCOPE(handled = skb_n_089671D0(r_a0, r_a1));
 return handled;
}
static __attribute__((unused)) int skb_08982578(void) {
#if SHO_FIX_SKB_HOST
 if (skb_gu_native(r_a0)) { skb_count(SKB_C_578); ngu_set_enable((int)r_a0, 0); return 1; }
#endif
 SKB_SCOPE(skb_n_08982578(r_a0));
 return 1;
}

#ifdef SHO_SKIN_B_SHADOW
/* ---- desktop proof ----
 * skb_check (home unit): sync the mirror of guest RAM + module image from the
 * write generations (bytes written since the last sync), run the native with
 * skb_mode 1, take the granules it wrote (generations since the sync) and
 * its CPU state, write the mirror's bytes back over those granules, restore
 * the CPU, run the original with skb_mode 2 (the original runs last: the
 * route stays bit-exact), then compare every granule either wrote (the 16 KiB
 * below the entry sp excepted: dead frames), the callee-saved GPRs, v0, the
 * VFPU registers/prefixes/CC, FCR31, and the GE stall-address updates.
 * Inside a check the wrappers of this file run native (mode 1) or original
 * (mode 2) without nesting. 08982E6C's sceGeListUpdateStallAddr is an HLE
 * call: in mode 1 its words are written natively and the update is
 * recorded, not made (the lockstep oracle checks every HLE call). */
typedef struct { uint32_t a0, a1; } skb_stall;
#define SKB_MAX_STALL 512u
enum { SKB_F_FFC, SKB_F_074, SKB_F_588, SKB_F_7FC, SKB_F_6C0, SKB_F_5A4, SKB_F_5C0, SKB_F_684, SKB_F_398, SKB_F_1D0, SKB_F_578, SKB_F_N };
#ifdef SKB_HOME
int skb_mode;
unsigned skb_nstall[2];
skb_stall skb_stalls[2][SKB_MAX_STALL];
#else
extern int skb_mode;
extern unsigned skb_nstall[2];
extern skb_stall skb_stalls[2][SKB_MAX_STALL];
#endif
void skb_check(unsigned id, int (*native)(void), void (*original)(void));

/* 08982E6C in a check: native words + recorded stall update (mode 1), the
 * original with the update recorded (mode 2), the original (otherwise). */
static __attribute__((unused)) void skb_e6c_native(void) {
 const uint32_t a0 = r_a0, a1 = r_a1, a2 = r_a2, a3 = r_a3, t0 = r_t0;
 const uint32_t w[6] = { 0x12000000u | (a1 & 0xFFFFFFu), 0x10000000u | (((t0 >> 24) & 0x1Fu) << 16), 0x01000000u | (t0 & 0xFFFFFFu),
                         0x10000000u | (((a3 >> 24) & 0x1Fu) << 16), 0x02000000u | (a3 & 0xFFFFFFu), 0x04000000u | ((a0 & 7u) << 16) | (a2 & 0xFFFFu) };
 skb_emit(w, 6);
 r_v0 = w[1];   /* the body's last v0 without a stall update (the update's own result otherwise) */
 if (!skb_r32(0x08D8BA40u) && !skb_r32(0x08D8BAD4u) && skb_nstall[0] < SKB_MAX_STALL) {
  skb_stalls[0][skb_nstall[0]].a0 = skb_r32(0x08D8BA4Cu); skb_stalls[0][skb_nstall[0]].a1 = skb_r32(SKB_DL); skb_nstall[0]++;
 }
}
static __attribute__((unused)) int skb_e6c_pre(void) { return skb_mode == 2; }
static __attribute__((unused)) void skb_e6c_post(int on, int cond, uint32_t q) {
 if (on && cond && skb_nstall[1] < SKB_MAX_STALL) { skb_stalls[1][skb_nstall[1]].a0 = q; skb_stalls[1][skb_nstall[1]].a1 = skb_r32(SKB_DL); skb_nstall[1]++; }
}

#ifdef SKB_HOME
static const char *const skb_fn_name[SKB_F_N] = { "08951FFC", "08952074", "0894E588", "0894D7FC", "0894D6C0", "089675A4", "089675C0", "08967684", "08967398", "089671D0", "08982578" };
static unsigned long long skb_calls[SKB_F_N], skb_checked[SKB_F_N], skb_bad[SKB_F_N], skb_declined[SKB_F_N];
static unsigned long long skb_bytes, skb_stall_checked, skb_stale, skb_verified, skb_v0_diff[SKB_F_N];
static unsigned skb_every = 1, skb_first = 4000;
#define SKB_STACK_WINDOW 0x4000u
#define SKB_MAX_SPANS 4096u
typedef struct { uint32_t base, size; uint8_t *live, *mirror, *after; uint8_t *mark; } skb_piece;
static skb_piece skb_pieces[3]; static unsigned skb_npieces; static uint64_t skb_serial;
static uint32_t skb_spans[SKB_MAX_SPANS][2];
typedef struct { unsigned piece; uint32_t off, len; } skb_span;
static skb_span *skb_dn; static unsigned skb_ndn, skb_cap;
static void skb_shadow_report(void) {
 unsigned long long c = 0, b = 0, d = 0, v = 0;
 for (unsigned i = 0; i < SKB_F_N; i++) { c += skb_checked[i]; b += skb_bad[i]; d += skb_declined[i]; v += skb_v0_diff[i]; }
 fprintf(stderr, "PERF SKIN_B_SHADOW checked=%llu mismatched=%llu declined=%llu kb=%llu stall_updates=%llu mirror_verified=%llu mirror_stale=%llu v0_differs=%llu\n",
  c, b, d, skb_bytes >> 10, skb_stall_checked, skb_verified, skb_stale, v);
 for (unsigned i = 0; i < SKB_F_N; i++)
  if (skb_calls[i]) fprintf(stderr, "PERF SKIN_B_SHADOW fn=%s calls=%llu checked=%llu mismatched=%llu declined=%llu v0_differs=%llu\n",
   skb_fn_name[i], skb_calls[i], skb_checked[i], skb_bad[i], skb_declined[i], skb_v0_diff[i]);
}
static void skb_add_piece(uint32_t base, uint32_t size) {
 if (!size) return;
 uint8_t *live = (uint8_t *)psp_mem_ptr(base, size);
 if (!live) { fprintf(stderr, "SKIN_B_SHADOW piece %08X+%X unmapped\n", base, size); return; }
 skb_piece *p = &skb_pieces[skb_npieces++];
 p->base = base; p->size = size; p->live = live;
 p->mirror = malloc(size); p->after = malloc(size); p->mark = calloc(size, 1);   /* 1 = written by the native */
 if (!p->mirror || !p->after || !p->mark) { fprintf(stderr, "SKIN_B_SHADOW out of memory\n"); exit(70); }
 memcpy(p->mirror, live, size);
}
static void skb_init(void) {
 uint32_t mb = 0, ms = 0; psp_mem_module_region(&mb, &ms);
 const uint32_t rb = PSP_RAM_BASE, re = PSP_RAM_BASE + PSP_RAM_SIZE;
 if (ms && mb >= rb && mb + ms <= re) { skb_add_piece(rb, mb - rb); skb_add_piece(mb, ms); skb_add_piece(mb + ms, re - mb - ms); }
 else { skb_add_piece(rb, PSP_RAM_SIZE); if (ms) skb_add_piece(mb, ms); }
 skb_serial = psp_mem_write_serial();
 const char *e = getenv("SHO_SKIN_B_SHADOW_EVERY"); if (e && atoi(e) > 0) skb_every = (unsigned)atoi(e);
 e = getenv("SHO_SKIN_B_SHADOW_FIRST"); if (e) skb_first = (unsigned)atoi(e);
 atexit(skb_shadow_report);
}
/* granules of piece p written since `since`: n spans in skb_spans */
static unsigned skb_written(const skb_piece *p, uint64_t since) {
 /* 64 KiB blocks, then 256-byte granules (absolute), clipped to the piece;
  * adjacent granules merge; past SKB_MAX_SPANS the last span grows. */
 unsigned n = 0;
 const uint64_t end = (uint64_t)p->base + p->size;
 for (uint64_t b = p->base & ~0xFFFFull; b < end; b += 0x10000u) {
  const uint64_t b0 = b < p->base ? p->base : b, b1 = b + 0x10000u < end ? b + 0x10000u : end;
  if (psp_mem_range_generation((uint32_t)b0, (uint32_t)(b1 - b0)) <= since) continue;
  for (uint64_t g = b0 & ~0xFFull; g < b1; g += 256u) {
   const uint64_t g0 = g < b0 ? b0 : g, g1 = g + 256u < b1 ? g + 256u : b1;
   if (psp_mem_range_generation((uint32_t)g0, (uint32_t)(g1 - g0)) <= since) continue;
   const uint32_t o0 = (uint32_t)(g0 - p->base), o1 = (uint32_t)(g1 - p->base);
   if (n && skb_spans[n - 1][1] == o0) skb_spans[n - 1][1] = o1;
   else if (n < SKB_MAX_SPANS) { skb_spans[n][0] = o0; skb_spans[n][1] = o1; n++; }
   else skb_spans[n - 1][1] = o1;
  }
 }
 return n;
}
static void skb_sync(void) {
 const uint64_t now = psp_mem_write_serial();
 for (unsigned k = 0; k < skb_npieces; k++) {
  skb_piece *p = &skb_pieces[k];
  const unsigned n = skb_written(p, skb_serial);
  for (unsigned i = 0; i < n; i++) memcpy(p->mirror + skb_spans[i][0], p->live + skb_spans[i][0], skb_spans[i][1] - skb_spans[i][0]);
 }
 skb_serial = now;
 static unsigned long long syncs;
 if (syncs++ % 2048u == 0u) {   /* the mirror against the live bytes (untracked writers) */
  skb_verified++;
  for (unsigned k = 0; k < skb_npieces; k++) {
   skb_piece *p = &skb_pieces[k];
   for (uint32_t o = 0; o < p->size; o += 256u) {
    const uint32_t len = p->size - o < 256u ? p->size - o : 256u;
    if (memcmp(p->mirror + o, p->live + o, len)) {
     if (skb_stale < 8) fprintf(stderr, "SKIN_B_SHADOW mirror stale at %08X\n", p->base + o);
     skb_stale++; memcpy(p->mirror + o, p->live + o, len);
    }
   }
  }
 }
}
static int skb_in_window(uint32_t a, uint32_t sp) { return a < sp && a >= sp - SKB_STACK_WINDOW; }
/* compare [off, off+len) of piece p: live (original) against `nat` */
static unsigned long long skb_compare(const skb_piece *p, uint32_t off, uint32_t len, const uint8_t *nat, const uint8_t *skip, uint32_t sp, unsigned id, unsigned *logged) {
 unsigned long long bad = 0;
 for (uint32_t i = 0; i < len; i++) {
  const uint32_t a = p->base + off + i;
  if ((skip && skip[off + i]) || p->live[off + i] == nat[off + i] || skb_in_window(a, sp)) continue;
  if (!bad && *logged < 12) {
   const uint32_t o = (off + i) & ~3u; uint32_t x, y; memcpy(&x, p->live + o, 4); memcpy(&y, nat + o, 4);
   fprintf(stderr, "SKIN_B_SHADOW mismatch fn=%s addr=%08X original=%08X native=%08X\n", skb_fn_name[id], p->base + o, x, y);
   (*logged)++;
  }
  bad++;
 }
 return bad;
}
void skb_check(unsigned id, int (*native)(void), void (*original)(void)) {
 static int ready; if (!ready) { ready = 1; skb_init(); }
 static unsigned logged;
 const unsigned long long call = ++skb_calls[id];
 if (skb_every > 1u && call > skb_first && call % skb_every) { skb_mode = 2; original(); skb_mode = 0; return; }
 skb_sync();
 const uint64_t s0 = skb_serial;
 static psp_cpu_state c0, cn;
 c0 = psp_cpu;
 const uint32_t sp = r_sp;
 skb_nstall[0] = skb_nstall[1] = 0;
 skb_mode = 1;
 const int ok = native();
 skb_mode = 0;
 if (!ok) { skb_declined[id]++; psp_cpu = c0; skb_mode = 2; original(); skb_mode = 0; return; }
 cn = psp_cpu;
 skb_ndn = 0;
 for (unsigned k = 0; k < skb_npieces; k++) {
  skb_piece *p = &skb_pieces[k];
  const unsigned n = skb_written(p, s0);
  for (unsigned i = 0; i < n; i++) {
   const uint32_t off = skb_spans[i][0], len = skb_spans[i][1] - off;
   if (skb_ndn == skb_cap) { skb_cap = skb_cap ? skb_cap * 2u : 1024u; skb_dn = realloc(skb_dn, skb_cap * sizeof *skb_dn); if (!skb_dn) exit(70); }
   skb_dn[skb_ndn].piece = k; skb_dn[skb_ndn].off = off; skb_dn[skb_ndn].len = len; skb_ndn++;
   memcpy(p->after + off, p->live + off, len);            /* the native result */
   memcpy(p->live + off, p->mirror + off, len);           /* undo */
   memset(p->mark + off, 1, len);
  }
 }
 psp_cpu = c0;
 const uint64_t s1 = psp_mem_write_serial();
 skb_mode = 2;
 original();
 skb_mode = 0;
 unsigned long long bad = 0;
 for (unsigned i = 0; i < skb_ndn; i++) {
  const skb_piece *p = &skb_pieces[skb_dn[i].piece];
  bad += skb_compare(p, skb_dn[i].off, skb_dn[i].len, p->after, NULL, sp, id, &logged);
  skb_bytes += skb_dn[i].len;
 }
 for (unsigned k = 0; k < skb_npieces; k++) {   /* written by the original only: against the pre-state */
  skb_piece *p = &skb_pieces[k];
  const unsigned n = skb_written(p, s1);
  for (unsigned i = 0; i < n; i++)
   bad += skb_compare(p, skb_spans[i][0], skb_spans[i][1] - skb_spans[i][0], p->mirror, p->mark, sp, id, &logged);
 }
 for (unsigned i = 0; i < skb_ndn; i++) {
  skb_piece *p = &skb_pieces[skb_dn[i].piece];
  memset(p->mark + skb_dn[i].off, 0, skb_dn[i].len);
 }
 static const unsigned keep[] = { 16, 17, 18, 19, 20, 21, 22, 23, 28, 29, 30, 31 };
 for (unsigned i = 0; i < sizeof keep / sizeof keep[0]; i++)
  if (cn.r[keep[i]] != psp_cpu.r[keep[i]]) {
   if (logged < 12) { fprintf(stderr, "SKIN_B_SHADOW mismatch fn=%s gpr=%u original=%08X native=%08X\n", skb_fn_name[id], keep[i], psp_cpu.r[keep[i]], cn.r[keep[i]]); logged++; }
   bad++;
  }
 if (cn.r[2] != psp_cpu.r[2]) {
  if (id == SKB_F_5C0) { if (logged < 12) { fprintf(stderr, "SKIN_B_SHADOW mismatch fn=%s v0 original=%08X native=%08X\n", skb_fn_name[id], psp_cpu.r[2], cn.r[2]); logged++; } bad++; }
  else skb_v0_diff[id]++;
 }
 if (memcmp(cn.v, psp_cpu.v, sizeof cn.v) || memcmp(cn.vfpu_ctrl, psp_cpu.vfpu_ctrl, 3 * sizeof cn.vfpu_ctrl[0]) || cn.vfpu_cc != psp_cpu.vfpu_cc) {
  for (unsigned i = 0; i < 128 && logged < 12; i++) if (memcmp(&cn.v[i], &psp_cpu.v[i], 4)) {
   fprintf(stderr, "SKIN_B_SHADOW mismatch fn=%s vfpu=%u original=%08X native=%08X\n", skb_fn_name[id], i, skb_fb(psp_cpu.v[i]), skb_fb(cn.v[i])); logged++; break;
  }
  bad++;
 }
 if (cn.fcr31 != psp_cpu.fcr31) {
  if (logged < 12) { fprintf(stderr, "SKIN_B_SHADOW mismatch fn=%s fcr31 original=%08X native=%08X\n", skb_fn_name[id], psp_cpu.fcr31, cn.fcr31); logged++; }
  bad++;
 }
 skb_stall_checked += skb_nstall[1];
 if (skb_nstall[0] != skb_nstall[1] || memcmp(skb_stalls[0], skb_stalls[1], skb_nstall[0] * sizeof(skb_stall))) {
  if (logged < 12) { fprintf(stderr, "SKIN_B_SHADOW mismatch fn=%s stall updates native=%u original=%u\n", skb_fn_name[id], skb_nstall[0], skb_nstall[1]); logged++; }
  bad++;
 }
 skb_checked[id]++;
 if (bad) skb_bad[id]++;
 if (!(skb_checked[id] & 0x3FFFu)) skb_shadow_report();
}
#endif /* SKB_HOME */
#endif /* SHO_SKIN_B_SHADOW */
