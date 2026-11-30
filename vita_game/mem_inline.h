/* 00.35 inline guest RAM access for recompiled code (Vita build).
 *
 * Embedded by prepare_lean.py into every generated batch after its headers.
 * A load or store that falls in main RAM is done in place; anything else --
 * VRAM, scratchpad, unmapped, a straddling access -- calls the runtime
 * function exactly as before. The flags come from the Vita mem.c transform
 * (prepare_mem_inline.py) and are recomputed whenever a condition changes:
 *
 *   sho_mem_read_ok   RAM allocated and no separate module mapping inside it.
 *                     RAM reads were never routed through the access barrier
 *                     or the observers, so nothing else applies to them.
 *   sho_mem_write_ok  additionally no access profiling, access barrier, write
 *                     observer or armed write watch.
 *
 * A store does what WRITE_BODY did for RAM: the bytes, then the next write
 * serial stamped on every 256-byte granule it touches (psp_mem_mark_write). */
#include <string.h>
#include <psprecomp/cpu.h>
#include "sas_async.h"
#include "write_granule.h"
extern int sho_mem_read_ok, sho_mem_write_ok;
extern uint64_t g_write_serial;
extern uint64_t g_ram_write[];

#define SHO_RAM_OFF(addr) (((addr) & PSP_ADDR_MASK) - PSP_RAM_BASE)
#define SHO_READ(TYPE, NAME, SLOW)                                                   \
static inline __attribute__((always_inline)) TYPE NAME(uint32_t addr) {                                              \
    const uint32_t off = SHO_RAM_OFF(addr);                                           \
    if (__builtin_expect(off <= PSP_RAM_SIZE - sizeof(TYPE) && sho_mem_read_ok && sas_async_fast_access(addr,sizeof(TYPE)), 1)) { \
        TYPE v; memcpy(&v, psp_mem.ram + off, sizeof v); return v;                    \
    }                                                                                 \
    return (SLOW)(addr);                                                              \
}
#define SHO_WRITE(TYPE, NAME, SLOW)                                                   \
static inline __attribute__((always_inline)) void NAME(uint32_t addr, TYPE val) {                                    \
    const uint32_t off = SHO_RAM_OFF(addr);                                           \
    if (__builtin_expect(off <= PSP_RAM_SIZE - sizeof(TYPE) && sho_mem_write_ok && sas_async_fast_access(addr,sizeof(TYPE)), 1)) {\
        memcpy(psp_mem.ram + off, &val, sizeof val);                                  \
        const uint64_t stamp = g_write_serial; g_write_pending = 1u;                  \
        g_ram_write[off >> SHO_WRITE_GRANULE_SHIFT] = stamp;                                                \
        g_ram_write[(off + (uint32_t)sizeof(TYPE) - 1u) >> SHO_WRITE_GRANULE_SHIFT] = stamp;                \
        return;                                                                       \
    }                                                                                 \
    (SLOW)(addr, val);                                                                \
}
SHO_READ(uint8_t,  sho_read8,  psp_read8)
SHO_READ(uint16_t, sho_read16, psp_read16)
SHO_READ(uint32_t, sho_read32, psp_read32)
SHO_READ(float,    sho_read_f32, psp_read_f32)
SHO_WRITE(uint8_t,  sho_write8,  psp_write8)
SHO_WRITE(uint16_t, sho_write16, psp_write16)
SHO_WRITE(uint32_t, sho_write32, psp_write32)
SHO_WRITE(float,    sho_write_f32, psp_write_f32)
#undef SHO_READ
#undef SHO_WRITE
#define psp_read8(a)        sho_read8(a)
#define psp_read16(a)       sho_read16(a)
#define psp_read32(a)       sho_read32(a)
#define psp_read_f32(a)     sho_read_f32(a)
#define psp_write8(a, v)    sho_write8(a, v)
#define psp_write16(a, v)   sho_write16(a, v)
#define psp_write32(a, v)   sho_write32(a, v)
#define psp_write_f32(a, v) sho_write_f32(a, v)

/* GCC declines to inline even these small helpers into the multi-thousand-
 * instruction generated functions, so they are forced (00.35b). The FPU trap
 * test runs after every COP1 instruction; same expression as cpu.h. */
static inline __attribute__((always_inline)) int sho_fpu_trap_pending(void) {
    const uint32_t v = psp_cpu.fcr31;
    return ((v >> 12) & (v >> 7) & 0x1Fu) != 0u || (v & PSP_FCR31_E) != 0u;
}
#define psp_fpu_trap_pending() sho_fpu_trap_pending()
