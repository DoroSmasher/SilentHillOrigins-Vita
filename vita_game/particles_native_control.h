#ifndef SHO_PARTICLES_NATIVE_CONTROL_H
#define SHO_PARTICLES_NATIVE_CONTROL_H
#include <stdint.h>
/* 0: P7 controllers, 1: semantic lit sprites, 2: lit sprites + semantic field.
 * Changed only at the main game iteration boundary, never inside callbacks. */
extern uint32_t sho_particles_native_variant;
extern uint64_t sho_particles_field_calls,sho_particles_lit_calls;
void sho_particles_iteration_begin(void);
#endif
