#ifndef SHO_LOCAL87_H
#define SHO_LOCAL87_H
#include "local86.h"
/* Low word is the value, high word is success. Failure observes no CPU,
 * callback, bytes or versions; caller can publish GPR and retry normally. */
uint64_t sho_read32_87(uint32_t address);
uint64_t sho_read16_87(uint32_t address);
int sho_write32_87(uint32_t address,uint32_t value);
int sho_write16_87(uint32_t address,uint16_t value);
int sho_lv_q87(uint32_t vector,uint32_t address);
#endif
