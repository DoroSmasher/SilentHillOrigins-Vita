/* anim_mc memory access: the game's objects by guest address.
 * Vita: the runtime's accessors (they resolve the module image and RAM and mark writes for the caches).
 * Host tests (AMC_HOST_TEST): the test's arena. */
#ifndef ANIM_MC_MEM_H
#define ANIM_MC_MEM_H
#include <stdint.h>
#ifdef AMC_HOST_TEST
uint32_t amc_r32(uint32_t a); uint16_t amc_r16(uint32_t a); uint8_t amc_r8(uint32_t a); float amc_rf(uint32_t a);
void amc_w32(uint32_t a, uint32_t v); void amc_w8(uint32_t a, uint8_t v); void amc_wf(uint32_t a, float v);
#else
#include <psprecomp/mem.h>
static inline uint32_t amc_r32(uint32_t a){ return psp_read32(a); }
static inline uint16_t amc_r16(uint32_t a){ return psp_read16(a); }
static inline uint8_t amc_r8(uint32_t a){ return psp_read8(a); }
static inline float amc_rf(uint32_t a){ return psp_read_f32(a); }
static inline void amc_w32(uint32_t a, uint32_t v){ psp_write32(a, v); }
static inline void amc_w8(uint32_t a, uint8_t v){ psp_write8(a, v); }
static inline void amc_wf(uint32_t a, float v){ psp_write_f32(a, v); }
#endif
#endif
