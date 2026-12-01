/* Fable PX G6: internals shared by the group 6 sources (not for other groups:
 * their entry points are in g6_api.h). */
#ifndef G6_COMMON_H
#define G6_COMMON_H
#include "phys_common.h"
#include "g6_api.h"
#include "g1_api.h"
#include "g5_api.h"

/* A guest call to a fixed address without the dispatcher: the guest entry
 * itself (the native one when the address is ported), with the ra and pc the
 * original call site gives it. */
#define G6_GCALL(ADDR, RET) do {                                                  \
    const uint32_t ra_ = psp_cpu.r[31], pc_ = psp_cpu.pc;                         \
    psp_cpu.r[31] = (RET); psp_cpu.pc = (RET) - 4u;                               \
    PHYS_GUEST(ADDR)();                                                           \
    psp_cpu.r[31] = ra_; psp_cpu.pc = pc_;                                        \
} while (0)

/* A record of n bytes at addr inside a window [base, base + bytes) mapped
 * once (win may be NULL: then the record is mapped on its own). Fails loudly
 * for an unmapped record (never guesses). */
static inline uint8_t *g6_rec(uint8_t *win, uint32_t base, uint32_t bytes, uint32_t addr, uint32_t n, uint32_t pc){
    if (win && addr - base <= bytes && n <= bytes - (addr - base)) return win + (addr - base);
    uint8_t *p = (uint8_t *)phys_map(addr, n);
    if (!p) psp_unimplemented(pc, "g6: record unmapped");
    return p;
}
/* one record, mapped on its own */
static inline uint8_t *g6_map(uint32_t addr, uint32_t n, uint32_t pc){ return g6_rec(NULL, 0, 0, addr, n, pc); }
/* a window, NULL when it cannot be mapped whole (its records then map one by one) */
static inline uint8_t *g6_window(uint32_t base, uint32_t bytes){ return bytes ? (uint8_t *)phys_map(base, bytes) : NULL; }
/* Windows: arrays a top-level function maps once (g6_win_open); the word
 * accessors G6_R32 / G6_W32 / G6_R16 / G6_W16 below read and write inside a
 * window through its host pointer and anything else through the checked
 * accessors. The same RAM either way, so the order of loads and stores (and
 * any aliasing) is the original's; a window's written span is marked dirty
 * once, by g6_win_close. Not re-entrant: only for code that calls no guest
 * function while windows are open. */
#define G6_NWIN 8
typedef struct { uint32_t base, bytes, lo, hi; uint8_t *p; } g6_win;
static g6_win g6_wins[G6_NWIN];
static int g6_nwins;
static inline void g6_win_open(uint32_t base, uint32_t bytes){
    if (g6_nwins >= G6_NWIN || bytes < 4u) return;
    uint8_t *p = (uint8_t *)phys_map(base, bytes);
    if (!p) return;
    g6_win *w = &g6_wins[g6_nwins++];
    w->base = base; w->bytes = bytes; w->p = p; w->lo = bytes; w->hi = 0;
}
static inline void g6_win_close(void){
    for (int i = 0; i < g6_nwins; i++) if (g6_wins[i].lo < g6_wins[i].hi) phys_dirty(g6_wins[i].base + g6_wins[i].lo, g6_wins[i].hi - g6_wins[i].lo);
    g6_nwins = 0;
}
static inline g6_win *g6_win_of(uint32_t a, uint32_t n){
    for (int i = 0; i < g6_nwins; i++) { g6_win *w = &g6_wins[i]; if (a - w->base <= w->bytes - n) return w; }
    return NULL;
}
static inline void g6_win_wrote(g6_win *w, uint32_t off, uint32_t n){ if (off < w->lo) w->lo = off; if (off + n > w->hi) w->hi = off + n; }
static inline uint32_t G6_R32(uint32_t a){ g6_win *w = g6_win_of(a, 4); return w ? phys_ld32(w->p, a - w->base) : phys_r32(a); }
static inline uint32_t G6_R16(uint32_t a){ g6_win *w = g6_win_of(a, 2); return w ? phys_ld16(w->p, a - w->base) : phys_r16(a); }
static inline float G6_RF(uint32_t a){ g6_win *w = g6_win_of(a, 4); return w ? phys_ldf(w->p, a - w->base) : phys_rf(a); }
static inline void G6_W32(uint32_t a, uint32_t v){
    g6_win *w = g6_win_of(a, 4);
    if (w) { phys_st32(w->p, a - w->base, v); g6_win_wrote(w, a - w->base, 4); } else phys_w32(a, v);
}
static inline void G6_W16(uint32_t a, uint32_t v){
    g6_win *w = g6_win_of(a, 2);
    if (w) { phys_st16(w->p, a - w->base, (uint16_t)v); g6_win_wrote(w, a - w->base, 2); } else phys_w16(a, (uint16_t)v);
}
static inline void G6_WF(uint32_t a, float v){ G6_W32(a, phys_bits(v)); }
#endif
