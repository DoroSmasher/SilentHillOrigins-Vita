/* Claude 230 (diagnostic): see prepare_ic230.py and ic230.c. */
#ifndef SHO_IC230_H
#define SHO_IC230_H
#include <stdint.h>
#define SHO230_SLOTS 40
extern uint64_t sho230_c[SHO230_SLOTS], sho230_e[SHO230_SLOTS];
void sho230_report(void);
/* Every 256th entry of any counted function checks the report clock (slot 0,
 * 08863AF0, runs natively from claude_leaf.c and never enters here). */
static inline __attribute__((always_inline)) void sho230_enter(int s) {
    if (!(++sho230_e[s] & 255u)) sho230_report();
}
#endif
