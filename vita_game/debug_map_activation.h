#ifndef SHO_DEBUG_MAP_ACTIVATION_H
#define SHO_DEBUG_MAP_ACTIVATION_H
#include <stdint.h>
void sho_debug_map_arm(void);
int sho_debug_map_begin(void);
void sho_debug_map_end(int entered);
int sho_debug_map_defer(uint32_t manager,uint32_t item);
void sho_debug_map_destroy(uint32_t item);
#endif
