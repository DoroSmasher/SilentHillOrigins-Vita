/* Fable PX group G5 (089BA000-089BFFFF): helpers shared by the g5_*.c files.
 * All static inline with a g5_ prefix: the shadow build includes every
 * physics source into one translation unit. */
#ifndef G5_COMMON_H
#define G5_COMMON_H
#include "phys_common.h"
#include "g1_api.h"
#include "g2_api.h"

/* A guest call to a fixed address (another group's function): the callee
 * sees the ra the original call site gave it. G5_CALL_R first writes the
 * registers recorded so far in R (see g5_regs below), so the callee's own
 * register writes come after them, as in the original. */
#define G5_CALL(addr, ret_pc) do { const uint32_t g5_ra_ = psp_cpu.r[31]; \
    psp_cpu.r[31] = (ret_pc); PHYS_GUEST(addr)(); psp_cpu.r[31] = g5_ra_; } while (0)
#define G5_CALL_R(R, addr, ret_pc) do { g5_regs_flush(R); G5_CALL(addr, ret_pc); } while (0)

/* COP1 compares as the generated code does them (c.le.s = cond 14, c.lt.s =
 * cond 12, c.eq.s = cond 2): ordered, false with a NaN operand. */
static inline int g5_le(float a, float b) { return a <= b; }
static inline int g5_lt(float a, float b) { return a < b; }

static inline float g5_mul(float a, float b) { return phys_fmul(a, b); }
static inline float g5_add(float a, float b) { return phys_fadd(a, b); }
static inline float g5_sub(float a, float b) { return phys_fsub(a, b); }
static inline float g5_div(float a, float b) { return phys_fdiv(a, b); }
static inline float g5_neg(float a) { return phys_fneg(a); }
/* (a0 b0 + a1 b1) + a2 b2, each product rounded, in that order. */
static inline float g5r3(float a0, float b0, float a1, float b1, float a2, float b2) {
    return g5_add(g5_add(g5_mul(a0, b0), g5_mul(a1, b1)), g5_mul(a2, b2));
}

/* A structure we map once; offsets past the mapping (corrupt or unexpected
 * indices) take the checked guest accessors, so every access stays exact.
 * Host stores are stamped at the end (g5_span_flush): the 256-byte write
 * granules they touched, as a short list (scattered stores into a large
 * arena, e.g. the adjacency nodes), or the touched range once that list is
 * full. */
#define G5_GRAN_SHIFT 8u
#define G5_GRAN_LIST 8
typedef struct { uint8_t *h; uint32_t base, size, dlo, dhi, ng; uint32_t g[G5_GRAN_LIST]; } g5_span;
static inline void g5_span_reset(g5_span *s) { s->dlo = 0xFFFFFFFFu; s->dhi = 0; s->ng = 0; }
static inline int g5_span_map(g5_span *s, uint32_t base, uint32_t size) {
    s->base = base; s->size = size; g5_span_reset(s); s->h = (uint8_t *)phys_map(base, size);
    if (!s->h) s->size = 0;
    return s->h != NULL;
}
static inline void g5_span_none(g5_span *s, uint32_t base) { s->h = NULL; s->base = base; s->size = 0; g5_span_reset(s); }
static inline int g5_in(const g5_span *s, uint32_t off, uint32_t n) { return s->size >= n && off <= s->size - n; }
static inline uint32_t g5_sld32(const g5_span *s, uint32_t off) { return g5_in(s, off, 4u) ? phys_ld32(s->h, off) : phys_r32(s->base + off); }
static inline uint16_t g5_sld16(const g5_span *s, uint32_t off) { return g5_in(s, off, 2u) ? phys_ld16(s->h, off) : phys_r16(s->base + off); }
static inline float g5_sldf(const g5_span *s, uint32_t off) { return g5_in(s, off, 4u) ? phys_ldf(s->h, off) : phys_rf(s->base + off); }
static inline void g5_stouch(g5_span *s, uint32_t off, uint32_t n) {
    if (off < s->dlo) s->dlo = off;
    if (off + n > s->dhi) s->dhi = off + n;
    if (s->ng > G5_GRAN_LIST) return;   /* range mode */
    const uint32_t g0 = (s->base + off) >> G5_GRAN_SHIFT, g1 = (s->base + off + n - 1u) >> G5_GRAN_SHIFT;
    for (uint32_t g = g0; g <= g1; g++) {
        uint32_t i = 0;
        while (i < s->ng && s->g[i] != g) i++;
        if (i == s->ng) { if (s->ng == G5_GRAN_LIST) { s->ng++; return; } s->g[s->ng++] = g; }
    }
}
static inline void g5_sst32(g5_span *s, uint32_t off, uint32_t v) { if (g5_in(s, off, 4u)) { phys_st32(s->h, off, v); g5_stouch(s, off, 4); } else phys_w32(s->base + off, v); }
static inline void g5_sst16(g5_span *s, uint32_t off, uint16_t v) { if (g5_in(s, off, 2u)) { phys_st16(s->h, off, v); g5_stouch(s, off, 2); } else phys_w16(s->base + off, v); }
static inline void g5_sstf(g5_span *s, uint32_t off, float v) { if (g5_in(s, off, 4u)) { phys_stf(s->h, off, v); g5_stouch(s, off, 4); } else phys_wf(s->base + off, v); }
static inline void g5_span_flush(g5_span *s) {
    if (s->dhi > s->dlo) {
        if (s->ng <= G5_GRAN_LIST) {
            for (uint32_t i = 0; i < s->ng; i++) {
                const uint32_t lo = s->g[i] << G5_GRAN_SHIFT, a = lo < s->base + s->dlo ? s->base + s->dlo : lo;
                const uint32_t hi = lo + (1u << G5_GRAN_SHIFT), b = hi > s->base + s->dhi ? s->base + s->dhi : hi;
                phys_dirty(a, b - a);
            }
        } else phys_dirty(s->base + s->dlo, s->dhi - s->dlo);
    }
    g5_span_reset(s);
}

/* The guest registers an original leaves for its caller (v0, v1, f0, f1, the
 * odd f21-f31, hi/lo). The C functions record them here when asked (R !=
 * NULL: called from a guest entry), the guest entry writes them at its end
 * (g5_regs_flush); direct C callers pass NULL. Before a call into guest code
 * the recorded ones go out first, so the guest callee's own writes land
 * after them, as in the original. */
typedef struct { uint32_t gm, fm, hl; uint32_t r[32], hi, lo; float f[32]; } g5_regs;
#define G5_REGS_INIT { 0, 0, 0, { 0 }, 0, 0, { 0 } }
static inline void g5_rr(g5_regs *R, int n, uint32_t v) { if (R) { R->r[n] = v; R->gm |= 1u << n; } }
static inline void g5_rfr(g5_regs *R, int n, float v) { if (R) { R->f[n] = v; R->fm |= 1u << n; } }
static inline void g5_rhilo(g5_regs *R, uint32_t hi, uint32_t lo) { if (R) { R->hi = hi; R->lo = lo; R->hl = 1; } }
static inline void g5_regs_flush(g5_regs *R) {
    if (!R) return;
    for (int i = 0; i < 32; i++) {
        if (R->gm & (1u << i)) psp_cpu.r[i] = R->r[i];
        if (R->fm & (1u << i)) psp_cpu.f[i] = R->f[i];
    }
    if (R->hl) { psp_cpu.hi = R->hi; psp_cpu.lo = R->lo; }
    R->gm = R->fm = R->hl = 0;
}
/* A word read-modify-written in place (one mapping, one stamp). */
static inline void g5_add32(uint32_t a, uint32_t d) {
    uint8_t *p = (uint8_t *)phys_map(a, 4);
    if (p) { phys_st32(p, 0, phys_ld32(p, 0) + d); phys_dirty(a, 4); }
    else phys_w32(a, phys_r32(a) + d);
}
#define G5_V0(R, v) g5_rr((R), 2, (v))
#define G5_V1(R, v) g5_rr((R), 3, (v))
#define G5_F(R, n, v) g5_rfr((R), (n), (v))

#endif
