/* Fable PX group G2 (2026-11-01): the simulation pipeline, object-pair and
 * island bookkeeping, the grouped constraint solve and the segment/plane-tree
 * raycasts of the game's physics engine, as Vita C. Shared declarations of
 * the C functions behind the PHYS_ENTRY points of the g2_*.c files, so that
 * a ported caller calls a ported callee directly (C arguments, C results).
 *
 * Conventions: guest addresses are uint32_t; guest structures are read with
 * phys_r32/phys_rf (scattered words) or through phys_map'ped pointers; every
 * float operation is the PSP's (phys_fadd etc., operand order as the MIPS). */
#ifndef G2_PHYS_H
#define G2_PHYS_H
#include "phys_common.h"

/* A function that calls guest code opens a guest frame of the original's
 * size first (and closes it before it returns): the guest callees then run
 * at the stack pointer they always ran at -- some of them read stack words
 * they never wrote, and copy them into scratch buffers -- and a buffer the
 * original kept in its frame lives at the same offset. Only the stack
 * pointer moves; nothing is spilled. */
static inline uint32_t g2_frame_enter(uint32_t bytes) { return phys_stack_push(bytes); }
static inline void g2_frame_leave(uint32_t bytes) { phys_stack_pop(bytes); }

/* Windows: one phys_map of a structure or array, then every access whose
 * guest address falls inside goes through the host pointer; any other
 * address (outside, straddling, unmapped window) takes the checked access.
 * So the code keeps the original's addresses and order -- aliasing included
 * -- and a window only decides how fast an access is. Stores through a
 * window record the written span; g2_flush marks it once (phys_dirty). */
typedef struct { uint8_t *p; uint32_t a, n, lo, hi; } g2_win;
static inline g2_win g2_open(uint32_t a, uint32_t n)
{
    g2_win w; w.a = a; w.lo = 0xFFFFFFFFu; w.hi = 0; w.p = NULL;
    /* (no inline RAM shortcut: the module image is not in psp_mem.ram; phys_map knows it) */
    if (n) w.p = (uint8_t *)phys_map(a, n);
    w.n = w.p ? n : 0u;
    return w;
}
static inline uint8_t *g2_wp(const g2_win *w, uint32_t a, uint32_t sz)
{
    const uint32_t o = a - w->a;
    return (o < w->n && w->n - o >= sz) ? w->p + o : NULL;
}
static inline void g2_wnote(g2_win *w, uint32_t a, uint32_t sz)
{
    const uint32_t o = a - w->a;
    if (o < w->lo) w->lo = o;
    if (o + sz > w->hi) w->hi = o + sz;
}
static inline uint32_t g2_l32(const g2_win *w, uint32_t a) { const uint8_t *p = g2_wp(w, a, 4); return p ? phys_ld32(p, 0) : phys_r32(a); }
static inline uint32_t g2_l16(const g2_win *w, uint32_t a) { const uint8_t *p = g2_wp(w, a, 2); return p ? phys_ld16(p, 0) : phys_r16(a); }
static inline uint32_t g2_l8(const g2_win *w, uint32_t a) { const uint8_t *p = g2_wp(w, a, 1); return p ? p[0] : phys_r8(a); }
static inline float g2_lf(const g2_win *w, uint32_t a) { const uint8_t *p = g2_wp(w, a, 4); return p ? phys_ldf(p, 0) : phys_rf(a); }
static inline void g2_s32(g2_win *w, uint32_t a, uint32_t v) { uint8_t *p = g2_wp(w, a, 4); if (p) { phys_st32(p, 0, v); g2_wnote(w, a, 4); } else phys_w32(a, v); }
static inline void g2_s16(g2_win *w, uint32_t a, uint32_t v) { uint8_t *p = g2_wp(w, a, 2); if (p) { phys_st16(p, 0, (uint16_t)v); g2_wnote(w, a, 2); } else phys_w16(a, (uint16_t)v); }
static inline void g2_sf(g2_win *w, uint32_t a, float v) { uint8_t *p = g2_wp(w, a, 4); if (p) { phys_stf(p, 0, v); g2_wnote(w, a, 4); } else phys_wf(a, v); }
static inline void g2_flush(g2_win *w)
{
    if (w->hi > w->lo) phys_dirty(w->a + w->lo, w->hi - w->lo);
    w->lo = 0xFFFFFFFFu; w->hi = 0;
}
/* a few windows tried in order (straight-line code over several records) */
typedef struct { g2_win w[4]; int n; } g2_wins;
static inline g2_win *g2_find(g2_wins *s, uint32_t a, uint32_t sz)
{
    for (int i = 0; i < s->n; i++) if (g2_wp(&s->w[i], a, sz)) return &s->w[i];
    return NULL;
}
static inline float g2_mlf(g2_wins *s, uint32_t a) { g2_win *w = g2_find(s, a, 4); return w ? phys_ldf(g2_wp(w, a, 4), 0) : phys_rf(a); }
static inline uint32_t g2_ml32(g2_wins *s, uint32_t a) { g2_win *w = g2_find(s, a, 4); return w ? phys_ld32(g2_wp(w, a, 4), 0) : phys_r32(a); }
static inline void g2_msf(g2_wins *s, uint32_t a, float v) { g2_win *w = g2_find(s, a, 4); if (w) { phys_stf(g2_wp(w, a, 4), 0, v); g2_wnote(w, a, 4); } else phys_wf(a, v); }
static inline void g2_ms32(g2_wins *s, uint32_t a, uint32_t v) { g2_win *w = g2_find(s, a, 4); if (w) { phys_st32(g2_wp(w, a, 4), 0, v); g2_wnote(w, a, 4); } else phys_w32(a, v); }
static inline void g2_mflush(g2_wins *s) { for (int i = 0; i < s->n; i++) g2_flush(&s->w[i]); }

#include "g2_api.h"
#include "g1_api.h"
#include "g3_api.h"
#include "g5_api.h"
#include "g6_api.h"
#include "g4_api.h"
#endif
