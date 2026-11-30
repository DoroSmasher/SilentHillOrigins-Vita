/* player_mc2 memory access: the game's objects by guest address.
 * Vita: the runtime's accessors (module image + RAM, write stamps for the caches).
 * Host tests (PMC2_HOST_TEST): the test's arena. */
#ifndef PMC2_MEM_H
#define PMC2_MEM_H
#include <stdint.h>
#include <string.h>
#ifdef PMC2_HOST_TEST
uint32_t p2_r32(uint32_t a); uint16_t p2_r16(uint32_t a); uint8_t p2_r8(uint32_t a);
void p2_w32(uint32_t a, uint32_t v); void p2_w8(uint32_t a, uint8_t v);
#else
#include <psprecomp/mem.h>
static inline uint32_t p2_r32(uint32_t a){ return psp_read32(a); }
static inline uint16_t p2_r16(uint32_t a){ return psp_read16(a); }
static inline uint8_t p2_r8(uint32_t a){ return psp_read8(a); }
static inline void p2_w32(uint32_t a, uint32_t v){ psp_write32(a, v); }
static inline void p2_w8(uint32_t a, uint8_t v){ psp_write8(a, v); }
#endif
static inline float p2_rf(uint32_t a){ const uint32_t v = p2_r32(a); float f; memcpy(&f, &v, 4); return f; }
static inline void p2_wf(uint32_t a, float f){ uint32_t v; memcpy(&v, &f, 4); p2_w32(a, v); }
static inline uint32_t p2_bits(float f){ uint32_t v; memcpy(&v, &f, 4); return v; }
static inline float p2_float(uint32_t v){ float f; memcpy(&f, &v, 4); return f; }
typedef struct { float x, y, z; } p2_v3;
static inline p2_v3 p2_rv(uint32_t a){ p2_v3 v = { p2_rf(a), p2_rf(a + 4u), p2_rf(a + 8u) }; return v; }
static inline void p2_wv(uint32_t a, p2_v3 v){ p2_wf(a, v.x); p2_wf(a + 4u, v.y); p2_wf(a + 8u, v.z); }
static inline void p2_copy3(uint32_t dst, uint32_t src){ p2_w32(dst, p2_r32(src)); p2_w32(dst + 4u, p2_r32(src + 4u)); p2_w32(dst + 8u, p2_r32(src + 8u)); }
#endif
