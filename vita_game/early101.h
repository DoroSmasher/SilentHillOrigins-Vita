#ifndef SHO_EARLY101_H
#define SHO_EARLY101_H
#include <stdint.h>
int sho_early101_try(void);
int sho_early101_asset(unsigned primitive,unsigned count,uint32_t address);
void sho_early101_report(uint64_t frame);
void sho_early101_frame_stats(uint64_t values[4]);
#endif
