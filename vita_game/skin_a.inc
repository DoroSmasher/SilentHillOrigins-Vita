/* Fable fab34 group A: native skinned-atomic setup 08952724 and its branches.
 *
 * 08952724(atomic a0, geometry a1, mesh a2) -> v0. obj = *(atomic+0x18).
 * Bit 29 of *(obj + *08D8D450) picks the branch:
 *  set   -> 08953410 (matrix palette): the optional render hook *08CF80D0
 *           (atomic, geometry, mesh), then 08951530 (atomic, geometry)
 *           builds the palette; v0 = 0 when it fails, else the hook's
 *           result (1 without a hook). 08951530 stays the guest function
 *           (it has its own memo, palette_memo.inc).
 *  clear -> 08952FFC (CPU vertex skinning): hook as above; 08950F3C
 *           (atomic, ...) builds the palette (0 -> v0 = 0); then with
 *           e = geometry+0x20 + *(u16*)(geometry+0x1E)*0x20, nv = *(obj+0x14),
 *           desc = *(e+0x40), src = *(e+0x34): a display-list block of
 *           nv * desc[0] + 63 bytes from 08982BC0, aligned up to 64 (buf).
 *           Flags *(obj+8) & 0xC: 0xC copies 3 words (desc[2]), 4 two words
 *           (desc[2]), 8 one word (desc[3]) of every vertex from
 *           *(e+0x2C) to buf (stride *(e+0x44) & ~3). Then one of the
 *           skinners writes the skinned vertices into buf; the weight count
 *           *(hier+0x10) (hier = *(obj + *08CF8088)) and flag 0x10 choose:
 *           0x10 set: 2 -> 08952B68, 3 -> 08952C8C, 4 -> 08952E24, any
 *           other -> 089529E4 (one bone, native here); 0x10 clear: 1 ->
 *           08952808, else 0895287C (guest functions, called through the
 *           ABI). Finally buf is stored at +0x1C of the first *(u16*)(mesh+4)
 *           32-byte entries from geometry+0x20.
 * 089529E4 (one bone a vertex): bone = palette + (index word & 0xFF)*64;
 * normal (s8 x3 at in+0) = trunc(3x3 * n) as s8, position (float x3 at in+4)
 * = 3x3 * p + translation. Same single-precision operations in the same
 * order (ffp-contract off). Under a non-nearest rounding mode, I/U trap
 * enables, misaligned or overlapping spans it calls the guest 089529E4.
 *
 * The getters 08950E10 (*(obj + *08CF8088)) and 08950CD4 (*08CF808C) are
 * read directly. Guest callees run with sp lowered by the original frames
 * (16 + 32 or 16 + 64), so their stack footprint is the original's.
 * The vertex branch (08952FFC) is compiled in only with SHO_SKIN_A_VERTEX
 * (env SHO_SKIN_A_VERTEX=1; the shadow test always has it): neither the route
 * nor zone 199 reaches it, so by default it runs the original 08952724.
 * Anything unreadable at entry, or a vertex count outside 0..1M, runs the
 * original 08952724; after the first side effect every case has a native or
 * guest-call path. */
#ifdef __clang__
#pragma clang fp contract(off)   /* the desktop lockstep compiles batches without -ffp-contract=off */
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/mem.h>
#define SKA_HIER_OFF  0x08CF8088u
#define SKA_PALETTE   0x08CF808Cu
#define SKA_HOOK      0x08CF80D0u
#define SKA_IDX_TABLE 0x08CF8340u
#define SKA_FLAG_OFF  0x08D8D450u
#define SKA_DL_CURSOR 0x08D8BA7Cu   /* 08982BC0's display-list cursor (shadow undo only) */
enum { SKA_CALLS, SKA_MATRIX, SKA_VERTEX, SKA_ORIGINAL, SKA_LEAF_NATIVE, SKA_LEAF_GUEST, SKA_COPY_SLOW, SKA_NSTATS };
static unsigned long long ska_stats[SKA_NSTATS];
static void ska_report(void) {
 fprintf(stderr, "PERF SKIN_A calls=%llu matrix=%llu vertex=%llu original=%llu leaf_native=%llu leaf_guest=%llu copy_slow=%llu\n",
  ska_stats[0], ska_stats[1], ska_stats[2], ska_stats[3], ska_stats[4], ska_stats[5], ska_stats[6]);
}
static void ska_count(unsigned k) {
 static int reg; if (!reg) { reg = 1; atexit(ska_report); }
 ska_stats[k]++;
 if (k == SKA_CALLS && !(ska_stats[k] & 0x3FFFu)) ska_report();
}

#ifdef SHO_SKIN_A_SHADOW
typedef struct { uint32_t addr, n; uint8_t *pre, *post; } ska_region;
#define SKA_MAX_REGIONS 64u
static ska_region ska_log[SKA_MAX_REGIONS];
static unsigned ska_nlog; static int ska_logging, ska_log_bad;
static uint32_t ska_span_a, ska_span_n;   /* the display-list block, logged whole */
static void ska_log_add(uint32_t addr, uint32_t n) {
 addr &= PSP_ADDR_MASK;
 if (!n) return;
 const uint8_t *p = psp_mem_read_ptr(addr, n);
 if (!p || ska_nlog >= SKA_MAX_REGIONS) { ska_log_bad = 1; return; }
 ska_region *r = &ska_log[ska_nlog++];
 r->addr = addr; r->n = n; r->pre = malloc(n); r->post = NULL; memcpy(r->pre, p, n);
}
static void ska_pre(uint32_t addr, uint32_t n) {
 if (!ska_logging) return;
 addr &= PSP_ADDR_MASK;
 if (ska_span_n && addr >= ska_span_a && (uint64_t)addr + n <= (uint64_t)ska_span_a + ska_span_n) return;
 ska_log_add(addr, n);
}
#define SKA_PRE(a, n) ska_pre((a), (n))
/* The render hook (the pipeline's previous callback, *08CF80D0) is not
 * known to be repeatable: the native run calls it live and records the CPU
 * state after it; the original run (its psp_dispatch rewritten to
 * ska_hook_replay by prepare_skin_a.py, shadow only) gets that state back
 * instead of a second call, with its own callee-saved registers kept. */
static psp_cpu_state ska_hook_cpu;
static uint32_t ska_hook_args[4];
static int ska_hook_have, ska_hook_armed, ska_hook_bad;
static void ska_hook_replay(uint32_t target) {
 if (!ska_hook_armed) { psp_dispatch(target); return; }
 ska_hook_armed = 0;
 if (!ska_hook_have || target != ska_hook_args[0] || r_a0 != ska_hook_args[1] || r_a1 != ska_hook_args[2] || r_a2 != ska_hook_args[3] || r_ra != ska_hook_cpu.r[31]) {
  ska_hook_bad = 1; psp_dispatch(target); return;
 }
 uint32_t keep[10]; static const unsigned kr[10] = {16, 17, 18, 19, 20, 21, 22, 23, 28, 29};
 for (unsigned i = 0; i < 10; i++) keep[i] = psp_cpu.r[kr[i]];
 const uint32_t fp = psp_cpu.r[30];
 psp_cpu = ska_hook_cpu;
 for (unsigned i = 0; i < 10; i++) psp_cpu.r[kr[i]] = keep[i];
 psp_cpu.r[30] = fp;
}
#else
#define SKA_PRE(a, n) ((void)0)
#endif

static inline uint32_t ska_w(uint32_t a) { const uint8_t *p = psp_mem_read_ptr(a, 4); uint32_t v = 0; if (p) memcpy(&v, p, 4); return v; }
static inline uint32_t ska_h(uint32_t a) { const uint8_t *p = psp_mem_read_ptr(a, 2); uint16_t v = 0; if (p) memcpy(&v, p, 2); return v; }
static inline uint32_t ska_b(uint32_t a) { const uint8_t *p = psp_mem_read_ptr(a, 1); return p ? *p : 0u; }
static inline void ska_store(uint32_t a, uint32_t v) {
 a &= PSP_ADDR_MASK; SKA_PRE(a, 4);
 uint8_t *p = psp_mem_ptr(a, 4); if (p) { memcpy(p, &v, 4); psp_mem_mark_write(a, 4); }
}
static int ska_apart(uint32_t a, uint64_t an, uint32_t b, uint64_t bn) {
 a &= PSP_ADDR_MASK; b &= PSP_ADDR_MASK; return (uint64_t)a + an <= b || (uint64_t)b + bn <= a;
}
static inline uint32_t ska_guest(void (*fn)(void), uint32_t return_pc) { r_ra = return_pc; fn(); return r_v0; }
static inline uint32_t ska_hook(uint32_t target, uint32_t atomic, uint32_t geom, uint32_t mesh, uint32_t return_pc) {
 r_a0 = atomic; r_a1 = geom; r_a2 = mesh; r_a3 = target;
 r_ra = return_pc; psp_cpu.pc = return_pc - 4u; psp_dispatch(target);
#ifdef SHO_SKIN_A_SHADOW
 if (ska_logging) { ska_hook_cpu = psp_cpu; ska_hook_args[0] = target; ska_hook_args[1] = atomic; ska_hook_args[2] = geom; ska_hook_args[3] = mesh; ska_hook_have = 1; }
#endif
 return r_v0;
}

/* nv vertices of `words` words from s to d, both stepping by stride; the
 * original's word order when the spans overlap or are not plain memory. */
static void ska_copy(uint32_t s, uint32_t d, uint32_t stride, uint32_t nv, unsigned words) {
 const uint32_t bytes = words * 4u;
 const uint64_t span = (uint64_t)(nv - 1u) * stride + bytes;
 if (span <= 0x1000000u) {
  const uint8_t *sp = psp_mem_read_ptr(s, (uint32_t)span);
  uint8_t *dp = psp_mem_ptr(d & PSP_ADDR_MASK, (uint32_t)span);
  if (sp && dp && ska_apart(s, span, d, span)) {
   SKA_PRE(d, (uint32_t)span);
   for (uint32_t i = 0; i < nv; i++) memcpy(dp + (size_t)i * stride, sp + (size_t)i * stride, bytes);
   psp_mem_mark_write(d & PSP_ADDR_MASK, (uint32_t)span);
   return;
  }
 }
 ska_count(SKA_COPY_SLOW);
 for (uint32_t i = 0; i < nv; i++, s += stride, d += stride)
  for (unsigned w = 0; w < words; w++) ska_store(d + w * 4u, ska_w(s + w * 4u));
}

/* trunc.w.s, low byte: NaN and >= 2^31 give 7FFFFFFF, < -2^31 80000000 */
static inline uint8_t ska_trunc8(float v) {
 if (v != v || v >= 2147483648.0f) return 0xFFu;
 if (v < -2147483648.0f) return 0u;
 return (uint8_t)(int32_t)v;
}
static inline float ska_f(const uint8_t *p, uint32_t o) { float v; memcpy(&v, p + o, 4); return v; }

/* 089529E4 natively; 0 = run the guest function (nothing written). */
static int ska_skin1(uint32_t out, uint32_t in, uint32_t idx, int32_t n, uint32_t in_stride, uint32_t out_stride, uint32_t pal) {
 if (n <= 0) return 1;
 if (psp_cpu.fcr31 & 0x183u) return 0;   /* RM, enable I, enable U */
 if ((in | idx | out | pal | in_stride | out_stride) & 3u) return 0;
 if (n > 0x100000 || in_stride > 0x10000u || out_stride > 0x10000u) return 0;
 const uint64_t in_span = (uint64_t)(n - 1) * in_stride + 16u, idx_span = (uint64_t)(n - 1) * in_stride + 4u;
 const uint64_t out_span = (uint64_t)(n - 1) * out_stride + 16u, pal_span = 256u * 64u;
 const uint8_t *ip = psp_mem_read_ptr(in, (uint32_t)in_span), *xp = psp_mem_read_ptr(idx, (uint32_t)idx_span);
 const uint8_t *mp = psp_mem_read_ptr(pal, (uint32_t)pal_span);
 uint8_t *op = psp_mem_ptr(out & PSP_ADDR_MASK, (uint32_t)out_span);
 if (!ip || !xp || !mp || !op) return 0;
 if (!ska_apart(out, out_span, in, in_span) || !ska_apart(out, out_span, idx, idx_span) || !ska_apart(out, out_span, pal, pal_span)) return 0;
 SKA_PRE(out, (uint32_t)out_span);
 for (int32_t i = 0; i < n; i++, ip += in_stride, xp += in_stride, op += out_stride) {
  uint32_t k; memcpy(&k, xp, 4);
  const uint8_t *m = mp + (k & 0xFFu) * 64u;
  const float nx = (float)(int8_t)ip[0], ny = (float)(int8_t)ip[1], nz = (float)(int8_t)ip[2];
  op[0] = ska_trunc8((ska_f(m, 0) * nx + ska_f(m, 16) * ny) + ska_f(m, 32) * nz);
  op[1] = ska_trunc8((ska_f(m, 4) * nx + ska_f(m, 20) * ny) + ska_f(m, 36) * nz);
  op[2] = ska_trunc8((ska_f(m, 8) * nx + ska_f(m, 24) * ny) + ska_f(m, 40) * nz);
  const float px = ska_f(ip, 4), py = ska_f(ip, 8), pz = ska_f(ip, 12);
  float o[3];
  o[0] = ((ska_f(m, 0) * px + ska_f(m, 16) * py) + ska_f(m, 32) * pz) + ska_f(m, 48);
  o[1] = ((ska_f(m, 4) * px + ska_f(m, 20) * py) + ska_f(m, 36) * pz) + ska_f(m, 52);
  o[2] = ((ska_f(m, 8) * px + ska_f(m, 24) * py) + ska_f(m, 40) * pz) + ska_f(m, 56);
  memcpy(op + 4, o, 12);
 }
 psp_mem_mark_write(out & PSP_ADDR_MASK, (uint32_t)out_span);
 return 1;
}

/* 08953410 */
static uint32_t ska_matrix_path(uint32_t atomic, uint32_t geom, uint32_t mesh) {
 uint32_t v = 1;
 const uint32_t hook = ska_w(SKA_HOOK);
 if (hook) v = ska_hook(hook, atomic, geom, mesh, 0x08953468u);
 r_a0 = atomic; r_a1 = geom; r_a2 = mesh; r_a3 = hook ? hook : mesh;
 return ska_guest(psp_func_08951530, 0x08953478u) ? v : 0u;
}

/* 08952FFC */
static uint32_t ska_vertex_path(uint32_t atomic, uint32_t geom, uint32_t mesh, uint32_t obj, uint32_t nv) {
 uint32_t v = 1;
 const uint32_t hier = ska_w(obj + ska_w(SKA_HIER_OFF));
 const uint32_t hook = ska_w(SKA_HOOK);
 if (hook) v = ska_hook(hook, atomic, geom, mesh, 0x08953074u);
 const uint32_t base = geom + 0x20u, sel_off = ska_h(geom + 0x1Eu) << 5;
 const uint32_t e = base + sel_off;
 r_a0 = atomic; r_a1 = base; r_a2 = sel_off; r_a3 = v;
 if (!ska_guest(psp_func_08950F3C, 0x089530A0u)) return 0;
 const uint32_t pal = ska_w(SKA_PALETTE);
 uint32_t desc = ska_w(e + 0x40u);
 const uint32_t src = ska_w(e + 0x34u), in_stride = ska_w(e + 0x38u), out_stride = ska_w(e + 0x44u);
 r_a0 = nv * ska_b(desc) + 63u;
#ifdef SHO_SKIN_A_SHADOW
 if (ska_logging) {
  const uint32_t p0 = ska_w(SKA_DL_CURSOR);
  ska_log_add(SKA_DL_CURSOR, 4);
  ska_log_add(p0, 8u + ((r_a0 + 3u) & ~3u));
  ska_span_a = p0 & PSP_ADDR_MASK; ska_span_n = 8u + ((r_a0 + 3u) & ~3u);
 }
#endif
 const uint32_t buf = (ska_guest(psp_func_08982BC0, 0x089530D8u) + 63u) & ~63u;
 uint32_t flags = ska_w(obj + 8u);
 desc = ska_w(e + 0x40u);
 unsigned words = 0; uint32_t off = 0;
 if ((flags & 0xCu) == 0xCu) { words = 3; off = ska_b(desc + 2u); }
 else if (flags & 4u) { words = 2; off = ska_b(desc + 2u); }
 else if (flags & 8u) { words = 1; off = ska_b(desc + 3u); }
 if (words && nv) {
  ska_copy(ska_w(e + 0x2Cu) + off, buf + off, out_stride & ~3u, nv, words);
  desc = ska_w(e + 0x40u); flags = ska_w(obj + 8u);
 }
 const uint32_t tbl = ska_b(SKA_IDX_TABLE + (ska_w(e + 0x3Cu) & 0xFu));
 const uint32_t b5 = ska_b(desc + 5u);
 const int32_t sel = (int32_t)ska_w(hier + 16u);
 if (flags & 0x10u) {
  const uint32_t b4 = ska_b(desc + 4u);
  const uint32_t w = src + (b5 - b4) + tbl, out = buf + b4;
  if (sel == 2 || sel == 3 || sel == 4) {
   r_a0 = out; r_a1 = src; r_a2 = w; r_a3 = w + 4u; r_t0 = nv; r_t1 = in_stride; r_t2 = out_stride; r_t3 = pal;
   if (sel == 2) ska_guest(psp_func_08952B68, 0x089532ACu);
   else if (sel == 3) ska_guest(psp_func_08952C8C, 0x08953318u);
   else ska_guest(psp_func_08952E24, 0x08953348u);
  } else if (ska_skin1(out, src, w + 4u, (int32_t)nv, in_stride, out_stride, pal)) {
   ska_count(SKA_LEAF_NATIVE);
  } else {
   ska_count(SKA_LEAF_GUEST);
   r_a0 = out; r_a1 = src; r_a2 = w + 4u; r_a3 = nv; r_t0 = in_stride; r_t1 = out_stride; r_t2 = pal;
   ska_guest(psp_func_089529E4, 0x089532E8u);
  }
 } else {
  const uint32_t w = src + tbl, out = buf + b5;
  if (sel == 1) {
   r_a0 = out; r_a1 = src; r_a2 = w + 4u; r_a3 = nv; r_t0 = in_stride; r_t1 = out_stride; r_t2 = pal;
   ska_guest(psp_func_08952808, 0x08953384u);
  } else {
   r_a0 = out; r_a1 = src; r_a2 = w; r_a3 = w + 4u; r_t0 = nv; r_t1 = in_stride; r_t2 = out_stride; r_t3 = pal;
   ska_guest(psp_func_0895287C, 0x089533B0u);
  }
 }
 const uint32_t count = ska_h(mesh + 4u);
 if (count) {
  const uint32_t first = (base + 0x1Cu) & PSP_ADDR_MASK, span = (count - 1u) * 32u + 4u;
  uint8_t *p = psp_mem_ptr(first, span);
  SKA_PRE(first, span);
  if (p) { for (uint32_t k = 0; k < count; k++) memcpy(p + k * 32u, &buf, 4); psp_mem_mark_write(first, span); }
  else for (uint32_t k = 0; k < count; k++) ska_store(first + k * 32u, buf);
 }
 return v;
}

/* 08952724; 0 = nothing done, run the original. */
static int ska_entry(void) {
 const uint32_t atomic = r_a0, geom = r_a1, mesh = r_a2, sp0 = r_sp, ra0 = r_ra;
 if (!psp_mem_read_ptr(atomic + 24u, 4)) return 0;
 const uint32_t obj = ska_w(atomic + 24u);
 if (!psp_mem_read_ptr(obj, 24) || !psp_mem_read_ptr(geom, 0x20)) return 0;
 const uint32_t sel = ska_w(obj + ska_w(SKA_FLAG_OFF));
 uint32_t v;
 if ((sel >> 28) & 2u) {
  ska_count(SKA_CALLS); ska_count(SKA_MATRIX);
  r_sp = sp0 - 48u; v = ska_matrix_path(atomic, geom, mesh);
 } else {
  const uint32_t nv = ska_w(obj + 20u);
#ifndef SHO_SKIN_A_VERTEX
  (void)nv; return 0;   /* vertex branch not proven on desktop: original unless SHO_SKIN_A_VERTEX=1 */
#endif
  if (nv > 0x100000u) return 0;
  ska_count(SKA_CALLS); ska_count(SKA_VERTEX);
  r_sp = sp0 - 80u; v = ska_vertex_path(atomic, geom, mesh, obj, nv);
 }
 r_sp = sp0; r_ra = ra0; r_v0 = v;
 return 1;
}

#ifdef SHO_SKIN_A_SHADOW
/* Desktop proof: the native, its writes captured and undone, then the
 * original over the same state (CPU struct included); v0 and every byte the
 * native wrote (the whole display-list block, the cursor, the +0x1C
 * pointers) must agree. The render hook runs once (replayed for the
 * original; `hooked` counts those calls). */
static unsigned long long ska_sh[6];   /* matrix checked, vertex checked, mismatched, kb, hooked, unsafe */
static void ska_shadow_report(void) {
 fprintf(stderr, "PERF SKIN_A_SHADOW checked=%llu matrix=%llu vertex=%llu mismatched=%llu kb=%llu hooked=%llu unsafe=%llu\n",
  ska_sh[0] + ska_sh[1], ska_sh[0], ska_sh[1], ska_sh[2], ska_sh[3] >> 10, ska_sh[4], ska_sh[5]);
}
/* Neither the route nor zone 199 reaches the vertex branch, so at exit (the
 * route is over, guest RAM no longer matters) the native one-bone skinner is
 * compared with the guest 089529E4 on random vertices in scratch RAM at
 * 09E00000: s8 normals (some products past the s8 range), floats in
 * +-100, full 32-bit index words, a random palette, several strides. */
static uint32_t ska_rng = 0x12345678u;
static uint32_t ska_rand(void) { ska_rng ^= ska_rng << 13; ska_rng ^= ska_rng >> 17; ska_rng ^= ska_rng << 5; return ska_rng; }
static float ska_randf(float lim) { return ((float)(ska_rand() & 0xFFFFFFu) / 16777215.0f * 2.0f - 1.0f) * lim; }
static void ska_leaf_selftest(void) {
 const uint32_t IN = 0x09E00000u, IDX = 0x09E40000u, OUT = 0x09E80000u, PAL = 0x09EC0000u;
 static const uint32_t ins[4] = {16, 20, 24, 32}, outs[3] = {16, 20, 32};
 const psp_cpu_state saved = psp_cpu;
 unsigned long long trials = 0, bad = 0, skipped = 0, verts = 0;
 uint8_t *ref = malloc(0x40000);
 for (int t = 0; t < 400 && ref; t++) {
  const int32_t n = 1 + (int32_t)(ska_rand() % 200u);
  const uint32_t is = ins[ska_rand() % 4u], os = outs[ska_rand() % 3u];
  uint8_t *ip = psp_mem_ptr(IN, 0x40000), *xp = psp_mem_ptr(IDX, 0x40000), *op = psp_mem_ptr(OUT, 0x40000), *mp = psp_mem_ptr(PAL, 0x4000);
  if (!ip || !xp || !op || !mp) { skipped++; break; }
  const float lim = (t & 3) == 3 ? 3.0f : 1.0f;
  for (uint32_t k = 0; k < 0x4000u / 4u; k++) { float f = ska_randf(lim); memcpy(mp + k * 4u, &f, 4); }
  for (int32_t i = 0; i < n; i++) {
   uint8_t *v = ip + (size_t)i * is;
   for (uint32_t b = 0; b < is; b++) v[b] = (uint8_t)ska_rand();
   for (int c = 0; c < 3; c++) { float f = ska_randf(100.0f); memcpy(v + 4 + c * 4, &f, 4); }
   uint32_t w = ska_rand(); memcpy(xp + (size_t)i * is, &w, 4);
  }
  const uint32_t span = (uint32_t)(n - 1) * os + 16u;
  memset(op, 0xCD, span);
  psp_cpu = saved; psp_cpu.fcr31 &= ~0x183u;
  r_a0 = OUT; r_a1 = IN; r_a2 = IDX; r_a3 = (uint32_t)n; r_t0 = is; r_t1 = os; r_t2 = PAL;
  psp_func_089529E4();
  memcpy(ref, op, span);
  memset(op, 0xCD, span);
  if (!ska_skin1(OUT, IN, IDX, n, is, os, PAL)) { skipped++; continue; }
  trials++; verts += (unsigned long long)n;
  if (memcmp(ref, op, span)) {
   bad++;
   if (bad <= 4) for (uint32_t o = 0; o < span; o++) if (ref[o] != op[o]) { fprintf(stderr, "SKIN_A_LEAF mismatch trial=%d byte=%u original=%02X native=%02X\n", t, o, ref[o], op[o]); break; }
  }
 }
 free(ref);
 psp_cpu = saved;
 fprintf(stderr, "PERF SKIN_A_LEAF_SELFTEST trials=%llu vertices=%llu mismatched=%llu skipped=%llu\n", trials, verts, bad, skipped);
}
static psp_cpu_state ska_entry_cpu;
static void ska_shadow_08952724(void) {
 static int reg; if (!reg) { reg = 1; atexit(ska_shadow_report); atexit(ska_leaf_selftest); }
 ska_entry_cpu = psp_cpu;
 ska_hook_have = 0; ska_hook_armed = 0; ska_hook_bad = 0;
 const unsigned long long matrix_before = ska_stats[SKA_MATRIX];
 ska_nlog = 0; ska_log_bad = 0; ska_span_n = 0; ska_logging = 1;
 const int handled = ska_entry();
 ska_logging = 0;
 if (!handled) { ska_count(SKA_ORIGINAL); psp_body_08952724(0x08952724u); return; }
 const int matrix = ska_stats[SKA_MATRIX] != matrix_before;
 const uint32_t v = r_v0;
 for (unsigned i = 0; i < ska_nlog; i++) {
  ska_region *r = &ska_log[i]; const uint8_t *p = psp_mem_read_ptr(r->addr, r->n);
  r->post = malloc(r->n); if (p) memcpy(r->post, p, r->n); else memset(r->post, 0, r->n);
 }
 for (unsigned i = ska_nlog; i-- > 0;) psp_mem_write_block(ska_log[i].addr, ska_log[i].pre, ska_log[i].n);
 if (ska_log_bad) ska_sh[5]++;
 psp_cpu = ska_entry_cpu;
 if (ska_hook_have) { ska_sh[4]++; ska_hook_armed = 1; }
 psp_body_08952724(0x08952724u);
 ska_sh[matrix ? 0 : 1]++;
 if (ska_hook_armed || ska_hook_bad) { if (ska_sh[2] < 8) fprintf(stderr, "SKIN_A_SHADOW mismatch path=%s hook replay unused=%d bad=%d\n", matrix ? "matrix" : "vertex", ska_hook_armed, ska_hook_bad); ska_hook_armed = 0; }
 int bad = r_v0 != v || ska_hook_bad;
 for (unsigned i = 0; i < ska_nlog; i++) {
  ska_region *r = &ska_log[i]; const uint8_t *p = psp_mem_read_ptr(r->addr, r->n);
  ska_sh[3] += r->n;
  if (!p || memcmp(p, r->post, r->n)) {
   if (!bad && ska_sh[2] < 8 && p) for (uint32_t o = 0; o < r->n; o++) if (p[o] != r->post[o]) {
    fprintf(stderr, "SKIN_A_SHADOW mismatch path=%s region=%u addr=%08X+%u original=%02X native=%02X\n",
     matrix ? "matrix" : "vertex", i, r->addr, o, p[o], r->post[o]);
    break;
   }
   bad = 1;
  }
  free(r->pre); free(r->post);
 }
 if (r_v0 != v && ska_sh[2] < 8) fprintf(stderr, "SKIN_A_SHADOW mismatch path=%s v0 original=%08X native=%08X\n", matrix ? "matrix" : "vertex", r_v0, v);
 if (bad) ska_sh[2]++;
 ska_nlog = 0;
}
#endif

#if defined(SHO_SKIN_A_LEAF) && !defined(SHO_SKIN_A_SHADOW)
/* fab36 (SHO_SKIN_A_LEAF=1): the one-bone CPU vertex skinner alone, called by
 * the original 08952FFC through its wrapper. fab35d on the device: 089529E4
 * is the largest combat growth (3.0 ms slow / 0.3 ms fast frames). Proven by
 * the at-exit selftest against the guest function (400 trials, 40305
 * vertices, 0 mismatches); its fallbacks run the guest body. */
int ska_leaf_entry(void) {
 if (ska_skin1(r_a0, r_a1, r_a2, (int32_t)r_a3, r_t0, r_t1, r_t2)) { ska_count(SKA_LEAF_NATIVE); return 1; }
 ska_count(SKA_LEAF_GUEST);
 return 0;
}
#endif
