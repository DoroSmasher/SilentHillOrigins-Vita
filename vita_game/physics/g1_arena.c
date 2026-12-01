/* Fable PX G1: the resource arena's free path.
 *   08996524 FreeAndCoalesceResourceArenaBlock(p): header at p - 32 (arena
 *            +0, prev +4, next +8, size +12, used +16); mark free, move the
 *            arena's rover (arena+4) back to it, merge with a free next and
 *            then a free prev (the original's order and its use of the old
 *            prev link after the first merge). No calls, no result. */
#include "g1_common.h"

void g1_arena_free(uint32_t p)
{
    uint32_t h = p - 32u;
    phys_w32(h + 16, 0);
    const uint32_t next = phys_r32(h + 8), arena = phys_r32(h), prev = phys_r32(h + 4);
    const uint32_t rover = phys_r32(arena + 4);
    if (!rover || h < rover) phys_w32(arena + 4, h);
    if (next && !(phys_r32(next + 16) & 1u)) {   /* merge into the free next */
        phys_w32(next + 4, prev);
        if (prev) phys_w32(prev + 8, next);
        phys_w32(next + 12, phys_r32(h + 12) + phys_r32(next + 12) + 32u);
        h = next;
    }
    if (prev && !(phys_r32(prev + 16) & 1u)) {   /* and the free prev into it */
        const uint32_t pp = phys_r32(prev + 4);
        phys_w32(h + 4, pp);
        if (pp) phys_w32(phys_r32(prev + 4) + 8, h);
        phys_w32(h + 12, phys_r32(prev + 12) + phys_r32(h + 12) + 32u);
    }
}
PHYS_ENTRY(08996524) { g1_arena_free(PA0); }
