/* Fable PX, group G4 (contact generation, 089B0000-089B9FFF): helpers shared
 * by the g4_*.c files (vita_game/physics/README.md, STATUS_g4.md).
 *
 * The game's compiler allocates registers across calls (it knows what each
 * callee clobbers): a callee may use s0-s7/f20-f31 without saving them when
 * its caller saves them, and callers keep values in t/a/f registers across a
 * call that does not touch them. So a native function here
 *   - writes no guest register except its outputs and, where the original
 *     leaves a value in an unsaved "callee-saved" register (f21, f23, ...),
 *     that value (the shadow compares s0-s7, fp, f20-f31);
 *   - around guest calls whose callees clobber s/f20+ registers, restores the
 *     set the original's own prologue saves (g4_saved_*).
 * Pointers handed to guest callees are guest memory (a frame on the guest
 * stack, g4_frame). */
#ifndef G4_COMMON_H
#define G4_COMMON_H
#include "phys_common.h"
#include "g1_api.h"
#include "g2_api.h"
#include "g3_api.h"
#include "g5_api.h"
#include "g6_api.h"
#ifndef PHYS_SHADOW
#include "../guest_preemption.h"
#else
#ifndef GUEST_PREEMPT_CHECK
#define GUEST_PREEMPT_CHECK(pc) ((void)0)
#endif
#endif

/* COP1 operations, operand order as in the MIPS. */
#define g4_add phys_fadd
#define g4_sub phys_fsub
#define g4_mul phys_fmul
#define g4_div phys_fdiv
#define G4_EPS 1e-6f            /* 0x358637BD */
#define G4_FLT_MAX 3.40282347e+38f /* 0x7F7FFFFF */

/* A guest function by fixed address, with the ra its call site gives it. */
static inline void g4_guest(void (*fn)(void), uint32_t return_pc){
    const uint32_t ra = psp_cpu.r[31];
    psp_cpu.r[31] = return_pc; fn(); psp_cpu.r[31] = ra;
}

/* Mapping and write stamps through the runtime (phys_map / phys_dirty): an
 * inline psp_mem.ram shortcut misses the module image (fab22 boot fault). */
static inline uint8_t *g4_try_map(uint32_t addr, uint32_t bytes){ return (uint8_t *)phys_map(addr, bytes); }
static inline void g4_dirty(uint32_t addr, uint32_t bytes){ phys_dirty(addr, bytes); }

/* A guest span that must be mapped (nested native code has no fallback). */
static inline uint8_t *g4_map(uint32_t addr, uint32_t bytes, uint32_t fn){
    uint8_t *p = g4_try_map(addr, bytes ? bytes : 4u);
    if (!p) psp_unimplemented(fn, "g4: unmapped guest span");
    return p;
}

/* The guest-ABI entry of a ported G4 function, called directly (no
 * dispatch; inside the shadow the native runs plainly, as nested ones do). */
#ifdef PHYS_SHADOW
#define G4_ENTRY_FN(addr) phys_native_##addr
#else
#define G4_ENTRY_FN(addr) psp_func_##addr
#endif
void G4_ENTRY_FN(089B9DFC)(void), G4_ENTRY_FN(089B9968)(void);
/* An indirect call through a guest function table (shape callbacks): a
 * ported G4 target runs its native entry directly, anything else through
 * the dispatcher (other groups' natives are reached there; phase B). */
static inline void g4_indirect(uint32_t target, uint32_t return_pc){
    void (*fn)(void) = 0;
    switch (target) {
    case 0x089B9DFCu: fn = G4_ENTRY_FN(089B9DFC); break;
    case 0x089B9968u: fn = G4_ENTRY_FN(089B9968); break;
    default: phys_call(target, return_pc); return;
    }
    const uint32_t ra = psp_cpu.r[31];
    psp_cpu.r[31] = return_pc; fn(); psp_cpu.r[31] = ra;
}

/* A scratch frame on the guest stack (for pointers guest callees use). */
typedef struct { uint32_t addr, bytes; uint8_t *p; } g4_frame;
static inline g4_frame g4_frame_open(uint32_t bytes, uint32_t fn){
    g4_frame f; f.bytes = bytes; f.addr = phys_stack_push(bytes); f.p = g4_map(f.addr, bytes, fn); return f;
}
static inline void g4_frame_close(g4_frame *f){ phys_stack_pop(f->bytes); }
static inline float g4_fl(const g4_frame *f, uint32_t off){ return phys_ldf(f->p, off); }
static inline void g4_fs(g4_frame *f, uint32_t off, float v){ phys_stf(f->p, off, v); }
static inline uint32_t g4_wl(const g4_frame *f, uint32_t off){ return phys_ld32(f->p, off); }
static inline void g4_ws(g4_frame *f, uint32_t off, uint32_t v){ phys_st32(f->p, off, v); }

/* Callee-saved registers as a prologue saves them. */
typedef struct { uint32_t r[9]; float f[12]; } g4_saved;
static inline void g4_save(g4_saved *s){
    for (int i = 0; i < 8; i++) s->r[i] = psp_cpu.r[16 + i];
    s->r[8] = psp_cpu.r[30];
    for (int i = 0; i < 12; i++) s->f[i] = psp_cpu.f[20 + i];
}
/* gpr_mask bit i = r(16+i), bit 8 = fp; fpr_mask bit i = f(20+i). */
static inline void g4_restore(const g4_saved *s, uint32_t gpr_mask, uint32_t fpr_mask){
    for (int i = 0; i < 8; i++) if (gpr_mask >> i & 1u) psp_cpu.r[16 + i] = s->r[i];
    if (gpr_mask >> 8 & 1u) psp_cpu.r[30] = s->r[8];
    for (int i = 0; i < 12; i++) if (fpr_mask >> i & 1u) psp_cpu.f[20 + i] = s->f[i];
}
#define G4_S0_S7_FP 0x1FFu
#define G4_F_EVEN 0x555u   /* f20 f22 f24 f26 f28 f30 */

static inline void g4_w16(uint32_t a, uint16_t v){ phys_w16(a, v); }

/* Copy n words (bit patterns) between host pointers into guest memory. */
static inline void g4_copy_words(uint8_t *dst, uint32_t doff, const uint8_t *src, uint32_t soff, uint32_t n){
    for (uint32_t k = 0; k < 4u * n; k += 4u) phys_st32(dst, doff + k, phys_ld32(src, soff + k));
}

/* Next vertex of a closed polygon of n: (i + 1) & ((i - n + 1) >> 31). */
static inline uint32_t g4_next(uint32_t i, uint32_t n){
    return (i + 1u) & (uint32_t)((int32_t)(i - n + 1u) >> 31);
}
#endif
