/* Fable fab38: native name lookup of the asset loader (batch-032).
 *
 * fab37d: a monster's appearance (frame 639, 228 ms) spent 29 ms in 0897A790
 * and 9 ms in its caller 0897AF1C, the search of a named list while the
 * loader resolves its objects by name.
 *   0897A790 (a, b): 1 when the strings are equal ignoring the case of a-z
 *            (chars sign-extended, 'a'..'z' minus 0x20), else 0
 *   0897AF1C (list, name): the first object of the list whose name equals
 *            name, or 0; list+8 is the ring's sentinel node, node+0 the next
 *            node, the object starts 8 bytes before its node, its name 8 after
 * Guest bytes are read through windows that never cross a 4 KB page; an
 * unmapped byte runs the original instead. Only v0 is the result: the other
 * registers the originals leave are their scratch (t0-t2, a0-a3). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <psprecomp/mem.h>
typedef struct { uint32_t base; const uint8_t *p; uint32_t n; } nl_win;
static inline int nl_get(nl_win *w, uint32_t a, uint8_t *out) {
 if (a - w->base >= w->n || !w->p) {
  const uint32_t n = 4096u - (a & 4095u);
  w->p = psp_mem_read_ptr(a, n); w->base = a; w->n = w->p ? n : 0u;
  if (!w->p) return 0;
 }
 *out = w->p[a - w->base];
 return 1;
}
static inline int nl_word(uint32_t a, uint32_t *v) {
 const uint8_t *p = (a & 3u) ? NULL : psp_mem_read_ptr(a, 4);
 if (!p) return 0;
 *v = (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
 return 1;
}
static inline int nl_up(int c) { return c >= 97 && c < 123 ? c - 32 : c; }
/* *eq = 0897A790(a, b); 0 when a byte is unmapped */
static int nl_equal(uint32_t a, uint32_t b, uint32_t *eq) {
 nl_win wa = {0}, wb = {0}; uint8_t x, y;
 for (;; a++, b++) {
  if (!nl_get(&wa, a, &x) || !nl_get(&wb, b, &y)) return 0;
  const int c1 = (int8_t)x, c2 = (int8_t)y;
  if (c1 == 0 || c2 == 0) { *eq = c1 == c2; return 1; }
  if (nl_up(c1) != nl_up(c2)) { *eq = 0; return 1; }
 }
}
static int nl_find(uint32_t list, uint32_t name, uint32_t *obj) {
 const uint32_t sentinel = list + 8u; uint32_t node, eq;
 if (!nl_word(sentinel, &node)) return 0;
 for (unsigned guard = 0; node != sentinel; guard++) {
  if (guard >= 1u << 20) return 0;   /* a broken ring: the original's own loop */
  const uint32_t o = node - 8u, s = o + 16u;
  if (s) { if (!nl_equal(s, name, &eq)) return 0; if (eq) { *obj = o; return 1; } }
  if (!nl_word(node, &node)) return 0;
 }
 *obj = 0; return 1;
}
static unsigned long long nl_stats[2];   /* native, original */
static void nl_report(void) { fprintf(stderr, "PERF NAME_LOOKUP native=%llu original=%llu\n", nl_stats[0], nl_stats[1]); }
static int nl_done(int ok) {
 static int reg; if (!reg) { reg = 1; atexit(nl_report); }
 nl_stats[ok ? 0 : 1]++;
 if (!((nl_stats[0] + nl_stats[1]) & 0x3FFFFu)) nl_report();
 return ok;
}
/* 0: 0897A790, 1: 0897AF1C; v0 = the result */
int sho_nl_call(unsigned which) {
 uint32_t r = 0;
 const int ok = which ? nl_find(r_a0, r_a1, &r) : nl_equal(r_a0, r_a1, &r);
 if (ok) r_v0 = r;
 return nl_done(ok);
}
#ifdef SHO_NAME_LOOKUP_SHADOW
/* Desktop proof: the native result, then the original from the same
 * arguments; v0 compared. */
static unsigned long long nl_shadow_n[3];   /* compared, mismatched, unmapped */
static void nl_shadow_report(void) {
 fprintf(stderr, "NAME_LOOKUP_SHADOW compared=%llu mismatched=%llu unmapped=%llu\n", nl_shadow_n[0], nl_shadow_n[1], nl_shadow_n[2]);
}
void sho_nl_shadow(unsigned which, void (*original)(void)) {
 static int reg; if (!reg) { reg = 1; atexit(nl_shadow_report); }
 const uint32_t a0 = r_a0, a1 = r_a1; uint32_t r = 0;
 const int ok = which ? nl_find(a0, a1, &r) : nl_equal(a0, a1, &r);
 original();
 if (!ok) { nl_shadow_n[2]++; return; }
 nl_shadow_n[0]++;
 if (r != r_v0) {
  if (nl_shadow_n[1]++ < 20) fprintf(stderr, "NAME_LOOKUP_SHADOW MISMATCH f=%u a0=%08X a1=%08X native=%08X original=%08X\n", which, a0, a1, r, r_v0);
 }
 if (!(nl_shadow_n[0] & 0xFFFFu)) nl_shadow_report();
}
#endif
