/* charsm_mc block 1 (2026-11-21): the characters' post-contact updates taken out of the per-contact handler and run
 * as one batch, the plain ones on CPU0-CPU2 at once.
 *
 * What the game does: the physics step's contact-group loop (0889DAA8, physics/g2_pipeline.c) calls, for every node
 * {object, handler, next} of the list at sim+0x20 (sim = the word at 089EF858, REA 088DAD30), the handler's body and
 * world contacts. A character's world contacts (08824F28, physics/pn_dispatch.c pn_ch_world_contacts) end with the
 * character's own post-contact update (vtable +0x35C: 088276E0 for every class but Travis, 08832878 for Travis) and
 * then 08991D14 + 08976C2C on the character's frame (the "tail").
 *
 * What this module does, per character node, from pn_ch_world_contacts (CPU0, game order):
 *   charsm_mc_defer(handler, C, dt)
 *     1 = taken: the update and the tail run later in this contact loop's batch; pn_dispatch skips both.
 *     0 = run the old path now (the guest update and the tail); every pending item has been run first.
 *   The pre-check (CPU0, only reads) decides "plain": a class whose 088276E0 run reaches no class code besides
 *   0882257C and two empty / return-0 methods (vtables 08CFAFE0, 08CFA418, 08CFC2D0, 08CFB680, 08D00DD8, 08CFA798,
 *   us_boot.elf), no timed event (088A5A28) and no positional cue (088A5D64) fires after this step's clock, no
 *   transition (088A56FC) is taken, and the attached shadow (088235FC) can be answered by the native level mesh.
 *   Everything else (Travis, any event, cue or state change) runs on the old path in place.
 *   The batch runs when the loop's last node has been handled or before any guest code runs inside the loop
 *   (charsm_mc_barrier, from pn_dispatch's guest calls): parallel part = the plain updates (native C, own character
 *   memory only), then the apply on CPU0 in node order (write stamps, the shadow frames' and the tail's dirty-frame
 *   links, through svc_frame_dirty / pn_ch_contacts_tail).
 *
 * Toggle: ux0:data/sho_native/charsm_mc.txt "0" = the exact old path (charsm_mc_defer always 0, nothing else runs);
 * absent / anything else = on. PERF CHARSM_MC every ~10 s. */
#ifndef CHARSM_MC_H
#define CHARSM_MC_H
#include <stdint.h>

int charsm_mc_defer(uint32_t handler, uint32_t C, float dt);
/* the old path ran for the character charsm_mc_defer refused (timing of the guest update, PERF only) */
void charsm_mc_old_done(uint32_t C);
/* run the pending batch now (before guest code inside the contact loop); cheap when nothing is pending */
void charsm_mc_barrier(void);

/* from physics/pn_dispatch.c: the tail of 08824F28 (08991D14 on frame+0x10, 08976C2C on the frame) and the old
 * post-contact path (the guest vtable +0x35C call, then the tail) */
void pn_ch_contacts_tail(uint32_t frame);
void pn_ch_after_contacts_old(uint32_t C, uint32_t frame, float dt);

enum {   /* why an update ran on the old path (charsm_mc_stats.why) */
    CS_WHY_OFF, CS_WHY_TRAVIS, CS_WHY_CLASS, CS_WHY_NONODE, CS_WHY_MAP, CS_WHY_EVENT, CS_WHY_CUE, CS_WHY_TRANS,
    CS_WHY_SHADOW, CS_WHY_WCOL, CS_WHY_N
};
typedef struct {
    uint64_t updates, plain, serial, batches, batch_items, queued, flush_last, flush_barrier, flush_early, leftover;
    uint64_t viol, bounce, cache_hit, cache_miss, cache_inval;
    uint64_t why[CS_WHY_N];
    uint64_t us_pre, us_batch, us_apply, us_old, n_old;
} charsm_mc_stats_t;
extern charsm_mc_stats_t charsm_mc_stats;

/* host tests */
extern int charsm_mc_force;      /* -1 = read the toggle file (default), 0 = off, 1 = on */
void charsm_mc_reset(void);      /* drop the slot cache and any pending item */
#endif
