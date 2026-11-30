#ifndef SHO_GUEST_PACK134_H
#define SHO_GUEST_PACK134_H
#include "write_granule.h"
/* The existing window excludes module aliases. Check each access again:
 * callbacks/probes can change the mapping or enable observers/barriers.
 * No borrowed pointer, cached input or delayed write survives a call. */
struct sho_spw_t { uint32_t lo,span; const uint8_t *base; };
extern struct sho_spw_t sho_spw;
extern int sho_mem_write_ok;
extern uint64_t g_write_serial,g_ram_write[];
static uint64_t pack134_calls[5],pack134_vertices;
#define PACK134_READ(TYPE,NAME,SLOW) \
static inline __attribute__((always_inline)) TYPE NAME(uint32_t a){ \
 if(__builtin_expect(sho_spw.span && a-sho_spw.lo<=sho_spw.span,1)){ \
  TYPE v;memcpy(&v,sho_spw.base+(a-PSP_RAM_BASE),sizeof v);return v; } \
 return (SLOW)(a); }
#define PACK134_WRITE(TYPE,NAME,SLOW) \
static inline __attribute__((always_inline)) void NAME(uint32_t a,TYPE v){ \
 if(__builtin_expect(sho_mem_write_ok && sho_spw.span && a-sho_spw.lo<=sho_spw.span,1)){ \
  uint32_t off=a-PSP_RAM_BASE;memcpy((uint8_t*)sho_spw.base+off,&v,sizeof v); \
  const uint64_t s=g_write_serial;g_write_pending=1u; \
  g_ram_write[off>>SHO_WRITE_GRANULE_SHIFT]=s;g_ram_write[(off+sizeof v-1u)>>SHO_WRITE_GRANULE_SHIFT]=s;return; } \
 (SLOW)(a,v); }
PACK134_READ(uint8_t,pack134_r8,psp_read8)
PACK134_READ(uint16_t,pack134_r16,psp_read16)
PACK134_READ(uint32_t,pack134_r32,psp_read32)
PACK134_READ(float,pack134_rf,psp_read_f32)
PACK134_WRITE(uint8_t,pack134_w8,psp_write8)
PACK134_WRITE(uint16_t,pack134_w16,psp_write16)
PACK134_WRITE(uint32_t,pack134_w32,psp_write32)
PACK134_WRITE(float,pack134_wf,psp_write_f32)
#undef PACK134_READ
#undef PACK134_WRITE
#undef psp_read8
#undef psp_read16
#undef psp_read32
#undef psp_read_f32
#undef psp_write8
#undef psp_write16
#undef psp_write32
#undef psp_write_f32
#define psp_read8(a) pack134_r8(a)
#define psp_read16(a) pack134_r16(a)
#define psp_read32(a) pack134_r32(a)
#define psp_read_f32(a) pack134_rf(a)
#define psp_write8(a,v) pack134_w8(a,v)
#define psp_write16(a,v) pack134_w16(a,v)
#define psp_write32(a,v) pack134_w32(a,v)
#define psp_write_f32(a,v) pack134_wf(a,v)
#endif
