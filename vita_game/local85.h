#ifndef SHO_LOCAL85_H
#define SHO_LOCAL85_H
#include <stdint.h>
extern uint32_t sho_local85_mode;
extern uint32_t sho_local85_save_calls,sho_local85_load_calls;
uint64_t sho_local85_enter(unsigned mode);
void sho_local85_leave(unsigned mode,uint64_t start);
void sho_local85_report(uint64_t frame);
int sho_geometry_slide85(uint32_t address,uint32_t output[5]);
#endif
