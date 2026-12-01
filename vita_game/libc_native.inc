/* Fable fab32: native string functions of the game's libc (batch-025).
 *
 * fab31d sampled ~1% of the game thread in the libc range, mostly name
 * lookups that run in event frames (animation, effect and sound starts):
 *   088FDE68 strncasecmp   088FDC20 strcasecmp   088FDD6C strcmp
 *   088FDBA0 memcmp        088FDFB8 strncpy      088FE054 strstr
 * Each is the original's exact algorithm (REA pseudocode), including the
 * game's own ctype table at 089E5CA1 (bit 0 = upper case, +0x20 folds it),
 * indexed with a signed char in the loop and an unsigned one in the final
 * difference, as the original does. Guest bytes are read through windows that
 * never cross a 4 KB page; an unmapped byte runs the original instead. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/mem.h>
typedef struct { uint32_t base; const uint8_t *p; uint32_t n; } ln_win;
/* *out = guest byte at a; 0 when unmapped */
static inline int ln_get(ln_win *w, uint32_t a, uint8_t *out) {
 if (a - w->base >= w->n || !w->p) {
  const uint32_t n = 4096u - (a & 4095u);
  w->p = psp_mem_read_ptr(a, n); w->base = a; w->n = w->p ? n : 0u;
  if (!w->p) return 0;
 }
 *out = w->p[a - w->base];
 return 1;
}
static const uint8_t *ln_ctype(void) { return psp_mem_read_ptr(0x089E5CA1u - 128u, 384u); }
static inline int ln_fold_s(const uint8_t *t, int c) { return (t[128 + c] & 1) ? c + 0x20 : c; }      /* signed index */
static inline uint32_t ln_fold_u(const uint8_t *t, uint32_t c) { return (t[128 + c] & 1) ? c + 0x20u : c; }   /* unsigned index */
#define LN_GET(w, a, v) do { if (!ln_get((w), (a), &(v))) return 0; } while (0)

static int ln_strncasecmp(uint32_t a, uint32_t b, uint32_t n, uint32_t *r) {
 const uint8_t *t = ln_ctype(); if (!t) return 0;
 ln_win wa = {0}, wb = {0}; uint8_t x, y;
 if (n == 0) { *r = 0; return 1; }
 while (n != 0) {
  LN_GET(&wa, a, x); LN_GET(&wb, b, y);
  const int c1 = (int8_t)x, c2 = (int8_t)y;
  if (ln_fold_s(t, c1) != ln_fold_s(t, c2) || n - 1u == 0 || c1 == 0 || c2 == 0) break;
  a++; b++; n--;
 }
 LN_GET(&wa, a, x); LN_GET(&wb, b, y);
 *r = ln_fold_u(t, x) - ln_fold_u(t, y);
 return 1;
}
static int ln_strcasecmp(uint32_t a, uint32_t b, uint32_t *r) {
 const uint8_t *t = ln_ctype(); if (!t) return 0;
 ln_win wa = {0}, wb = {0}; uint8_t x, y;
 for (;;) {
  LN_GET(&wa, a, x);
  const int c1 = (int8_t)x;
  if (c1 == 0) break;
  LN_GET(&wb, b, y);
  if (ln_fold_s(t, c1) != ln_fold_s(t, (int8_t)y)) break;
  a++; b++;
 }
 LN_GET(&wa, a, x); LN_GET(&wb, b, y);
 *r = ln_fold_u(t, x) - ln_fold_u(t, y);
 return 1;
}
static int ln_strcmp(uint32_t a, uint32_t b, uint32_t *r) {
 ln_win wa = {0}, wb = {0}; uint8_t x, y;
 for (;;) {
  LN_GET(&wa, a, x); LN_GET(&wb, b, y);
  if (x == 0 || x != y) { *r = (uint32_t)x - (uint32_t)y; return 1; }
  a++; b++;
 }
}
static int ln_memcmp(uint32_t a, uint32_t b, uint32_t n, uint32_t *r) {
 ln_win wa = {0}, wb = {0}; uint8_t x, y;
 for (; n; n--, a++, b++) {
  LN_GET(&wa, a, x); LN_GET(&wb, b, y);
  if (x != y) { *r = (uint32_t)x - (uint32_t)y; return 1; }
 }
 *r = 0; return 1;
}
/* strstr: the original's loop; equality only, so char signedness is moot */
static int ln_strstr(uint32_t h, uint32_t nd, uint32_t *r) {
 ln_win wh = {0}, wn = {0}, wq = {0}; uint8_t x, c, q;
 LN_GET(&wh, h, x);
 if (x == 0) { LN_GET(&wn, nd, c); *r = c == 0 ? h : 0u; return 1; }
 do {
  uint32_t i = 0; LN_GET(&wn, nd, c);
  for (;;) {
   if (c == 0) { *r = h; return 1; }
   LN_GET(&wq, h + i, q);
   i++;
   if (c != q) break;
   LN_GET(&wn, nd + i, c);
  }
  h++;
  LN_GET(&wh, h, x);
 } while (x != 0);
 *r = 0; return 1;
}
/* strncpy into the guest: the bytes are built first, then written once */
static int ln_strncpy(uint32_t d, uint32_t s, uint32_t n) {
 if (n == 0) return 1;
 if (n > 65536u) return 0;
 uint8_t buf[512]; uint8_t *tmp = n <= sizeof buf ? buf : malloc(n);
 if (!tmp) return 0;
 ln_win ws = {0}; uint32_t i = 0; uint8_t c = 1;
 for (; i < n && c; i++) { if (!ln_get(&ws, s + i, &c)) { if (tmp != buf) free(tmp); return 0; } tmp[i] = c; }
 memset(tmp + i, 0, n - i);
 const uint32_t lo = d < s ? d : s, dend = d + n;
 (void)lo;
 /* overlapping source and destination: the original's byte order matters */
 if (!(dend <= s || s + i <= d)) { if (tmp != buf) free(tmp); return 0; }
 const int bad = psp_mem_write_block(d, tmp, n) != 0;
 if (tmp != buf) free(tmp);
 return !bad;
}
#undef LN_GET

static unsigned long long ln_stats[2];   /* native, original */
static void ln_report(void) { fprintf(stderr, "PERF LIBC_NATIVE native=%llu original=%llu\n", ln_stats[0], ln_stats[1]); }
static int ln_done(int ok) {
 static int reg; if (!reg) { reg = 1; atexit(ln_report); }
 ln_stats[ok ? 0 : 1]++;
 if (!((ln_stats[0] + ln_stats[1]) & 0xFFFFFu)) ln_report();
 return ok;
}
/* v0 = result; a0 is returned unchanged by strncpy (the original returns its destination) */
static int ln_call(unsigned which) {
 uint32_t r = 0; int ok;
 switch (which) {
 case 0: ok = ln_strncasecmp(r_a0, r_a1, r_a2, &r); break;
 case 1: ok = ln_strcasecmp(r_a0, r_a1, &r); break;
 case 2: ok = ln_strcmp(r_a0, r_a1, &r); break;
 case 3: ok = ln_memcmp(r_a0, r_a1, r_a2, &r); break;
 case 4: ok = ln_strstr(r_a0, r_a1, &r); break;
 default: ok = ln_strncpy(r_a0, r_a1, r_a2); r = r_a0; break;
 }
 if (ok) r_v0 = r;
 return ln_done(ok);
}

#ifdef SHO_LIBC_NATIVE_SHADOW
/* Desktop proof: the native result first (strncpy into a host copy), then
 * the original; v0 and the written bytes must agree. */
static unsigned long long ln_sh[2];
static void ln_sh_report(void) { fprintf(stderr, "PERF LIBC_SHADOW checked=%llu mismatched=%llu\n", ln_sh[0], ln_sh[1]); }
static void ln_shadow(unsigned which, void (*original)(void)) {
 static int reg; if (!reg) { reg = 1; atexit(ln_sh_report); }
 const uint32_t a0 = r_a0, a1 = r_a1, a2 = r_a2;
 uint32_t r = 0; int ok;
 uint8_t *want = NULL;
 switch (which) {
 case 0: ok = ln_strncasecmp(a0, a1, a2, &r); break;
 case 1: ok = ln_strcasecmp(a0, a1, &r); break;
 case 2: ok = ln_strcmp(a0, a1, &r); break;
 case 3: ok = ln_memcmp(a0, a1, a2, &r); break;
 case 4: ok = ln_strstr(a0, a1, &r); break;
 default: {
  r = a0; ok = a2 <= 65536u;
  if (ok && a2) {
   want = malloc(a2); ln_win ws = {0}; uint32_t i = 0; uint8_t c = 1;
   for (; i < a2 && c && ok; i++) { ok = ln_get(&ws, a1 + i, &c); want[i] = c; }
   if (ok) memset(want + i, 0, a2 - i);
   if (!(a0 + a2 <= a1 || a1 + i <= a0)) ok = 0;
  }
 } }
 r_a0 = a0; r_a1 = a1; r_a2 = a2; original();
 if (ok) {
  ln_sh[0]++;
  int bad = r_v0 != r;
  if (want) { const uint8_t *o = psp_mem_read_ptr(a0, a2); bad |= !o || memcmp(o, want, a2); }
  if (bad && ++ln_sh[1] <= 8) fprintf(stderr, "LIBC_SHADOW mismatch fn=%u a0=%08X a1=%08X a2=%08X original=%08X native=%08X\n", which, a0, a1, a2, r_v0, r);
 }
 free(want);
}
#endif
