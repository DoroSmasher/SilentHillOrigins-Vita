"""P19 (Claude, 2026-10-29): the zone-change command queue, 0888154C.

0888154C runs the queue of zone-change commands (ZoneTransitionBegin/End,
movie play 0xF, end of the loading screen 10, ...); a command that is not
ready stops the queue. host.c prints the queue head from the object kept here.

P23: when a zone change is marked "a cutscene follows" (manager+0x28, set by
08881C7C from the transition definition), the fade-in command 13 waits until
an IGC trigger answers IGCActive. After IGC11 (Kauffman's office -> HO_E_Lobby)
and the mirror (IGC9b -> Room205) the next IGC never starts, so the loading
screen stays forever. If command 13 waits like that for 4 s, the flag is
cleared, the fade runs and the zone opens without that cutscene."""

OLD = 'void psp_func_0888154C(void) { psp_body_0888154C(0x0888154Cu); }'
NEW = r'''
#include <stdio.h>
#include <psp2/kernel/processmgr.h>
uint32_t sho_zq_obj;
void psp_func_0888154C(void) {   /* see prepare_zq.py */
    static uint64_t wait_since;
    const uint32_t m = r_a0, head = psp_read32(m + 0x18);
    sho_zq_obj = m;
    if (psp_read32(m + 0x14) && head && psp_read32(head + 8) == 13 && psp_read8(m + 0x28)) {
        const uint64_t now = sceKernelGetProcessTimeWide();
        if (!wait_since) wait_since = now;
        else if (now - wait_since > 4000000u) {
            psp_write8(m + 0x28, 0);
            fprintf(stderr, "GAME ZONEQ igc_wait_timeout manager=%08X waited_ms=%u\n", (unsigned)m, (unsigned)((now - wait_since) / 1000));
            wait_since = 0;
        }
    } else wait_since = 0;
    psp_body_0888154C(0x0888154Cu);
}
'''


def prepare(source):
    if OLD not in source:
        return source
    assert source.count(OLD) == 1
    return source.replace(OLD, NEW)
