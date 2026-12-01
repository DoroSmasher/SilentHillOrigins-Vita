#ifndef SHO_LOCAL88_H
#define SHO_LOCAL88_H
#include "local87.h"
/* Kept writable for retaining the reference body in the ELF. No runtime
 * setter: geometry A/B never changes the game implementation in 00.88. */
extern uint32_t sho_local88_game_mode;
#endif
