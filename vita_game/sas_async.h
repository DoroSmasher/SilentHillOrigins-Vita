#ifndef SHO_SAS_ASYNC_H
#define SHO_SAS_ASYNC_H
#include <stdint.h>
#include <psprecomp/mem.h>
enum { SAS_BARRIER_HLE, SAS_BARRIER_OUTPUT, SAS_BARRIER_CORE, SAS_BARRIER_BORROW, SAS_BARRIER_RESET, SAS_BARRIER_OBSERVER, SAS_BARRIER_COUNT };
extern int sho_sas_pending;
void sas_async_barrier(unsigned reason);
void sas_async_memory_access(uint32_t address,uint32_t bytes,int kind);
void sho_sas_memory_refresh(void);
void sas_async_report(int force);
void sas_async_initialize(void);
extern unsigned sas_async_profile_stage;
void sas_async_note_access(uint32_t address,uint32_t bytes,int kind,int eligible,int slow);
/* Guest-owner bitmap; the worker never reads it. Check every covered page,
 * including both boundary pages of an unaligned scalar or block access. */
#ifdef SHO_SAS_PAGE_FENCES
extern uint8_t sho_sas_pending_pages[PSP_RAM_SIZE >> 12];
static inline __attribute__((always_inline)) int sas_async_fast_access(uint32_t address,uint32_t bytes){
 if(!sho_sas_pending||!bytes)return 1;
 uint32_t off=(address&PSP_ADDR_MASK)-PSP_RAM_BASE;
 if(off>=PSP_RAM_SIZE)return 1;
 if(bytes>PSP_RAM_SIZE-off)return 0;
 uint32_t last=(off+bytes-1u)>>12;
 for(uint32_t page=off>>12;page<=last;page++)if(sho_sas_pending_pages[page])return 0;
 return 1;
}
#else
static inline __attribute__((always_inline)) int sas_async_fast_access(uint32_t address,uint32_t bytes){(void)address;(void)bytes;return 1;}
#endif
#endif
