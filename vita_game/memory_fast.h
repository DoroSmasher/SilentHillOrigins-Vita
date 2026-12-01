#ifndef SHO_MEMORY_FAST_H
#define SHO_MEMORY_FAST_H
#include <stdint.h>
/* Vita-generated mem.c implements this using the real access barrier and
   write-generation observer. Zero means success; -1 requests original code. */
int sho_mem_fill_ram(uint32_t address,uint32_t bytes,uint8_t value);
void sho_memset_reference(void);
void game_memory_report(void);
int game_memory_selftest(void);
#endif
