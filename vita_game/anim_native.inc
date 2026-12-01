/* Fable fab32: native animation clip decompression and sqrtf.
 *
 * fab31d (call-stack sampler) on the device: the combat spikes Travis's
 * attacks, shots and weapon changes cause are animation starts. Each one runs
 * 088E4CB4 (via 088E5510, clip type 0x1101), which unpacks the whole
 * compressed clip into standard key frames: 5-39 ms a call in emulated MIPS,
 * much of it three calls a key frame to the game's software sqrtf (088FA2D0
 * -> 088FC2EC, newlib's bit-by-bit e_sqrtf).
 *
 * 088E4CB4(anim a0, out a1), v0 = 1. anim+4 key frames, anim+12 duration,
 * anim+20 data: data+4 -> node count, data+8 per-node (offset[3], scale[3])
 * floats, data+12 the u16 stream. Per key frame: flags; 1: time (0xFFFF =
 * duration, else t/65535*duration; kept otherwise); 2: back distance to the
 * previous key of the node (kept otherwise); the node slot is the key index
 * for the first `nodes` keys, else the slot whose current key is that
 * previous key; 4/8/0x10 quaternion x/y/z (s16), 0x40/0x80/0x100 translation
 * x/y/z (u16), each replacing the slot's last value; 0x20 negates w. Out key
 * (36 bytes): prev key address, time, quat x y z w, trans x y z;
 * w = sqrt(max(1 - (x2+y2+z2), 0)), then all four / sqrt(x2+y2+z2+w2).
 * Same single-precision operations in the same order (ffp-contract=off).
 * Anything outside that contract (more than 100 slots, which would overflow
 * the original's stack table, an unmapped span, a previous key that is not a
 * slot's current key) runs the original.
 *
 * sqrtf: both are correctly rounded IEEE square roots, so for +-0 and
 * positive normal inputs sqrt in double rounded to float gives the same bits
 * (double carries more than 2*24+2 bits). NaN, infinities, negatives (errno
 * path) and subnormals (flush-to-zero risk) run the original. */
#ifdef __clang__
#pragma clang fp contract(off)   /* the desktop lockstep compiles batches without -ffp-contract=off */
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/mem.h>
static unsigned long long an_stats[4];   /* clips native, clips original, sqrt native, sqrt original */
static void an_report(void) {
 fprintf(stderr, "PERF ANIM_NATIVE clips=%llu clips_original=%llu sqrt=%llu sqrt_original=%llu\n",
  an_stats[0], an_stats[1], an_stats[2], an_stats[3]);
}
static void an_count(unsigned k) {
 static int reg; if (!reg) { reg = 1; atexit(an_report); }
 if (!(++an_stats[k] & (k >= 2 ? 0xFFFFFu : 255u))) an_report();
}
/* +-0 or a positive normal number */
static inline int an_sqrt_ok(float x) {
 uint32_t b; memcpy(&b, &x, 4);
 const uint32_t e = b & 0x7f800000u;
 if (!(b & 0x7fffffffu)) return 1;
 return !(b >> 31) && e && e != 0x7f800000u;
}
static inline float an_sqrt(float x) {
 uint32_t b; memcpy(&b, &x, 4);
 return (b & 0x7fffffffu) ? (float)sqrt((double)x) : x;
}
static inline uint32_t an_word(const uint8_t *p, uint32_t o) { uint32_t v; memcpy(&v, p + o, 4); return v; }
static inline float an_float(const uint8_t *p, uint32_t o) { float v; memcpy(&v, p + o, 4); return v; }

/* 1 when the clip was decoded natively (v0 = 1, f0 = last norm). */
static int an_decode(void) {
 const uint32_t anim = r_a0, out = r_a1;
 const uint8_t *ap = psp_mem_read_ptr(anim, 24);
 if (!ap) return 0;
 const int32_t frames = (int32_t)an_word(ap, 4);
 const float duration = an_float(ap, 12);
 const uint8_t *dp = psp_mem_read_ptr(an_word(ap, 20), 16);
 if (!dp) return 0;
 const uint8_t *np = psp_mem_read_ptr(an_word(dp, 4), 4);
 if (!np) return 0;
 const int32_t nodes = (int32_t)an_word(np, 0);
 if (nodes < 0 || nodes > 100) return 0;
 if (frames <= 0) { r_v0 = 1; return 1; }
 if (frames > 65536) return 0;
 const uint8_t *deq = nodes ? psp_mem_read_ptr(an_word(dp, 8), (uint32_t)nodes * 24u) : NULL;
 if (nodes && !deq) return 0;
 const uint32_t stream = an_word(dp, 12);
 /* at most 9 halfwords a key */
 uint32_t span = (uint32_t)frames * 18u;
 const uint8_t *sp = psp_mem_read_ptr(stream, span);
 while (!sp && span > 64u) { span /= 2u; sp = psp_mem_read_ptr(stream, span); }
 if (!sp) return 0;
 const uint32_t out_bytes = (uint32_t)frames * 36u;
 uint8_t *o = psp_mem_ptr(out & PSP_ADDR_MASK, out_bytes);
 if (!o) return 0;
 uint32_t *keys = malloc(out_bytes);
 uint8_t *slot_of = malloc((size_t)frames);
 if (!keys || !slot_of) { free(keys); free(slot_of); return 0; }
 struct { uint32_t key; int32_t q[3]; uint32_t t[3]; } tab[100];
 memset(tab, 0, sizeof tab);
 float time = 0.0f, last = 0.0f; int32_t back = 0; uint32_t at = 0;
 int ok = 1;
#define AN_HALF(dst) do { if (at + 2u > span) { ok = 0; break; } uint16_t h_; memcpy(&h_, sp + at, 2); at += 2u; (dst) = h_; } while (0)
 for (int32_t i = 0; i < frames && ok; i++) {
  uint32_t flags, h;
  AN_HALF(flags); if (!ok) break;
  if (flags & 1u) {
   AN_HALF(h); if (!ok) break;
   time = duration;
   if (h != 0xFFFFu) time = ((float)(int32_t)h / 65535.0f) * duration;
  }
  if (flags & 2u) { AN_HALF(h); if (!ok) break; back = (int16_t)h; }
  const int32_t prev_index = i - back;
  const uint32_t prev = out + (uint32_t)prev_index * 36u;
  unsigned s;
  if (i < nodes) s = (unsigned)i;
  else {
   if (prev_index < 0 || prev_index >= i || slot_of[prev_index] >= 100u || tab[slot_of[prev_index]].key != prev) { ok = 0; break; }
   s = slot_of[prev_index];
   /* the original takes the first slot holding `prev`; keys are unique */
  }
  const uint32_t cur = out + (uint32_t)i * 36u;
  tab[s].key = cur; slot_of[i] = (uint8_t)s;
  if (flags & 4u) { AN_HALF(h); if (!ok) break; tab[s].q[0] = (int16_t)h; }
  if (flags & 8u) { AN_HALF(h); if (!ok) break; tab[s].q[1] = (int16_t)h; }
  if (flags & 0x10u) { AN_HALF(h); if (!ok) break; tab[s].q[2] = (int16_t)h; }
  if (flags & 0x40u) { AN_HALF(h); if (!ok) break; tab[s].t[0] = h; }
  if (flags & 0x80u) { AN_HALF(h); if (!ok) break; tab[s].t[1] = h; }
  if (flags & 0x100u) { AN_HALF(h); if (!ok) break; tab[s].t[2] = h; }
  if (s >= (unsigned)nodes) { ok = 0; break; }   /* dequant row of an unknown node */
  const uint8_t *d = deq + s * 24u;
  float k[9];
  const float x = (float)tab[s].q[0] / 32767.0f, y = (float)tab[s].q[1] / 32767.0f, z = (float)tab[s].q[2] / 32767.0f;
  k[6] = ((float)(int32_t)tab[s].t[0] / 65535.0f) * an_float(d, 12) + an_float(d, 0);
  k[7] = ((float)(int32_t)tab[s].t[1] / 65535.0f) * an_float(d, 16) + an_float(d, 4);
  k[8] = ((float)(int32_t)tab[s].t[2] / 65535.0f) * an_float(d, 20) + an_float(d, 8);
  float w2 = 1.0f - ((x * x + y * y) + z * z);
  if (w2 < 0.0f) w2 = 0.0f;
  if (!an_sqrt_ok(w2)) { ok = 0; break; }
  float w = an_sqrt(w2);
  if (flags & 0x20u) w = -w;
  const float n2 = ((x * x + y * y) + z * z) + w * w;
  if (!an_sqrt_ok(n2)) { ok = 0; break; }
  const float n = an_sqrt(n2);
  k[2] = x / n; k[3] = y / n; k[4] = z / n; k[5] = w / n; k[1] = time;
  last = n;
  uint32_t *kw = keys + (size_t)i * 9u;
  kw[0] = prev; memcpy(kw + 1, k + 1, 8u * 4u);
 }
#undef AN_HALF
 free(slot_of);
 if (!ok) { free(keys); return 0; }
 memcpy(o, keys, out_bytes); psp_mem_mark_write(out & PSP_ADDR_MASK, out_bytes);
 free(keys);
 psp_cpu.f[0] = last; r_v0 = 1;
 return 1;
}

/* 088FA2D0 sqrtf (f12 -> f0). The original's normal path leaves v0 = 0 (its
 * isnan call) unless _LIB_VERSION (089E4B90) is -1; a0/a1 are scratch. */
static int an_sqrtf(void) {
 const float x = psp_cpu.f[12];
 if (!an_sqrt_ok(x)) { an_count(3); return 0; }
 psp_cpu.f[0] = an_sqrt(x);
 const uint32_t *lib = (const uint32_t *)psp_mem_read_ptr(0x089E4B90u, 4);
 r_a0 = 0xFFFFFFFFu; if (lib) { r_a1 = *lib; if (*lib != 0xFFFFFFFFu) r_v0 = 0; }
 an_count(2);
 return 1;
}

#if defined(SHO_ANIM_NATIVE_SHADOW) && defined(SHO_ANIM_HAS_E4CB4)
/* Desktop proof: the native decode, then the original over the same output;
 * every byte, v0 and f0 must agree. */
static unsigned long long an_shadow[3];   /* checked, mismatched, bytes */
static void an_shadow_report(void) { fprintf(stderr, "PERF ANIM_SHADOW checked=%llu mismatched=%llu kb=%llu\n", an_shadow[0], an_shadow[1], an_shadow[2] >> 10); }
static void an_shadow_088E4CB4(void) {
 static int reg; if (!reg) { reg = 1; atexit(an_shadow_report); }
 const uint32_t a0 = r_a0, a1 = r_a1;
 const uint8_t *ap = psp_mem_read_ptr(a0, 8);
 const uint32_t bytes = ap ? an_word(ap, 4) * 36u : 0u;
 if (!an_decode()) { an_count(1); r_a0 = a0; r_a1 = a1; psp_body_088E4CB4(0x088E4CB4u); return; }
 an_count(0);
 uint8_t *mine = malloc(bytes ? bytes : 1); const uint8_t *o = psp_mem_read_ptr(a1, bytes);
 if (o) memcpy(mine, o, bytes);
 const float f0 = psp_cpu.f[0];
 r_a0 = a0; r_a1 = a1; psp_body_088E4CB4(0x088E4CB4u);
 o = psp_mem_read_ptr(a1, bytes);
 an_shadow[0]++; an_shadow[2] += bytes;
 if (!o || memcmp(o, mine, bytes) || r_v0 != 1u || memcmp(&f0, &psp_cpu.f[0], 4)) {
  an_shadow[1]++;
  if (an_shadow[1] <= 8) for (uint32_t i = 0; o && i < bytes; i += 4) if (memcmp(o + i, mine + i, 4)) {
   uint32_t a, b; memcpy(&a, o + i, 4); memcpy(&b, mine + i, 4);
   fprintf(stderr, "ANIM_SHADOW mismatch anim=%08X key=%u word=%u original=%08X native=%08X\n", a0, i / 36u, (i % 36u) / 4u, a, b); break;
  }
 }
 free(mine);
}
#endif

#if defined(SHO_ANIM_NATIVE_SHADOW) && defined(SHO_ANIM_HAS_FA2D0)
static unsigned long long an_sq[2];   /* checked, mismatched */
static void an_sq_report(void) { fprintf(stderr, "PERF SQRT_SHADOW checked=%llu mismatched=%llu\n", an_sq[0], an_sq[1]); }
static void an_shadow_088FA2D0(void) {
 static int reg; if (!reg) { reg = 1; atexit(an_sq_report); }
 const float x = psp_cpu.f[12];
 const int ok = an_sqrt_ok(x); const float mine = ok ? an_sqrt(x) : 0.0f;
 psp_body_088FA2D0(0x088FA2D0u);
 if (ok) { an_sq[0]++; if (memcmp(&mine, &psp_cpu.f[0], 4)) { an_sq[1]++; if (an_sq[1] <= 8) fprintf(stderr, "SQRT_SHADOW mismatch x=%a original=%a native=%a\n", x, psp_cpu.f[0], mine); } }
}
#endif
