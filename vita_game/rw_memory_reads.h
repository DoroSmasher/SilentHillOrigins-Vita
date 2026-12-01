#ifndef SHO_RW_MEMORY_READS_H
#define SHO_RW_MEMORY_READS_H
#include <psprecomp/mem.h>
#include "sas_async.h"
#include <string.h>
/* Same live read window used by prepare_claude_sp.py in generated game code.
 * Never hold a view across an engine callback. Mapping refresh owns the bounds.
 * Module, mirrors, region edges and pending SAS pages use the existing reader. */
struct sho_spw_t {uint32_t lo,span;const uint8_t *base;};
extern struct sho_spw_t sho_spw;
#ifdef SHO_RW_RAM_READS_AB
extern unsigned sho_rw_memory_window_enabled;
#endif
#ifdef SHO_RW_READ_TEST
extern uint64_t sho_rw_test_fast_reads,sho_rw_test_fallback_reads;
#endif
static inline __attribute__((always_inline)) uint32_t read_rw_word(uint32_t address){
#ifdef SHO_RW_RAM_READS_AB
 if(!sho_rw_memory_window_enabled)return SHO_RW_READ_FALLBACK(address);
#endif
 if(__builtin_expect(sho_spw.span&&address-sho_spw.lo<=sho_spw.span&&sas_async_fast_access(address,4),1)){
  uint32_t value;memcpy(&value,sho_spw.base+(address-PSP_RAM_BASE),4);
#ifdef SHO_RW_READ_TEST
  sho_rw_test_fast_reads++;
#endif
  return value;
 }
#ifdef SHO_RW_READ_TEST
 sho_rw_test_fallback_reads++;
#endif
 return SHO_RW_READ_FALLBACK(address);
}
#endif
