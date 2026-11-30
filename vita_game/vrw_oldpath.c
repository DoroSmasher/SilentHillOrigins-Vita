/* The old render path, switched off (SHO_VRW dev builds). NOT the driver: this file exists
 * only until the old path is deleted (N6), and it is hash-pinned (vrw_pinned.sha256).
 *
 * The PSP driver functions not replaced yet still build GE lists, and the old libgu hooks
 * still record ngu draws. Nothing of it is executed or shown:
 *  - the GE queue is a sink (runtime hook psp_ge_enqueue_sink): lists are counted, not run;
 *  - the GE list pointer (08D8BA78 start, 08D8BA7C current) is put back to its start once a
 *    frame, so the unreplaced functions keep writing into the same words;
 *  - ngu's records of the frame are dropped (ngu_vrw_frame_drop).
 * The counts show what is left to replace. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <psprecomp/mem.h>
#include "vrw/vrw_driver.h"

#if SHO_VRW
extern int (*psp_ge_enqueue_sink)(uint32_t list, uint32_t stall, uint32_t ra);   /* repo/src/hle/ge.c */
void ngu_vrw_frame_drop(uint64_t kinds[8]);                                       /* ngu.c */
uint64_t ngu_vrw_unpublished_frames(void);

static struct { uint64_t frames, ge_words, ge_words_max, lists, ngu_kinds[8], other; uint32_t ra[16]; uint64_t n[16]; } O;

static int sink(uint32_t list, uint32_t stall, uint32_t ra){
    (void)list; (void)stall;
    O.lists++;
    for (unsigned i = 0; i < 16; i++) {
        if (O.ra[i] == ra) { O.n[i]++; return 1; }
        if (!O.ra[i]) { O.ra[i] = ra; O.n[i] = 1; return 1; }
    }
    O.other++;
    return 1;
}
__attribute__((constructor)) static void install(void){ psp_ge_enqueue_sink = sink; }

void vrw_oldpath_frame(void){
    const uint32_t start = psp_read32(0x08D8BA78u), cur = psp_read32(0x08D8BA7Cu);
    if (start && cur >= start) {
        const uint64_t words = (cur - start) / 4u;
        O.ge_words += words; if (words > O.ge_words_max) O.ge_words_max = words;
        psp_write32(0x08D8BA7Cu, start);
    }
    ngu_vrw_frame_drop(O.ngu_kinds);
    if (++O.frames % 300u == 0u) {
        fprintf(stderr, "VRW OLDPATH frames=%llu ge_words_avg=%llu max=%llu ge_lists_sunk=%llu ngu_dropped=%llu/%llu/%llu/%llu/%llu/%llu/%llu/%llu unpublished=%llu callers",
                (unsigned long long)O.frames, (unsigned long long)(O.ge_words / 300u), (unsigned long long)O.ge_words_max, (unsigned long long)O.lists,
                (unsigned long long)O.ngu_kinds[0], (unsigned long long)O.ngu_kinds[1], (unsigned long long)O.ngu_kinds[2], (unsigned long long)O.ngu_kinds[3],
                (unsigned long long)O.ngu_kinds[4], (unsigned long long)O.ngu_kinds[5], (unsigned long long)O.ngu_kinds[6], (unsigned long long)O.ngu_kinds[7],
                (unsigned long long)ngu_vrw_unpublished_frames());
        for (unsigned i = 0; i < 16 && O.ra[i]; i++) fprintf(stderr, " %08X=%llu", (unsigned)O.ra[i], (unsigned long long)O.n[i]);
        fprintf(stderr, " other=%llu\n", (unsigned long long)O.other);
        O.ge_words = O.ge_words_max = 0; memset(O.ngu_kinds, 0, sizeof O.ngu_kinds);
    }
}
#endif
