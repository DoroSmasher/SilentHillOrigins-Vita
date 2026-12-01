"""P33 (Claude, 2026-10-30, diagnostic): the game's time scale.

After a knife broke the game ran in slow motion at an unchanged 15 FPS (P32
video, run_p32b: iMsgRunningTick stayed at 15 a second). The main loop
(088DAD30) steps time by real dt x 089F07BC (the scale) x the cutscene
stream's rate (0888C8A4 of 089EF590 when a stream is open) x 089F075C/100.
088DA7A0(target, seconds) starts a ramp of the scale (from 089F07AC to
089F07B0, progress 089F07B4 at 089F07B8 a second); 088DA7EC advances it every
frame; 088DA77C resets it to 1. Callers: zone slow-motion triggers (088753EC)
and combat code (0881B9A0, 0881BB9C, 088257F4).
Prints every ramp start with its caller, every reset, and every 2 s the
scale state and the last frame's step ("GAME TIMESCALE ...").

P34: P33 showed the ramp to 0.1 comes from an animation event, SetSlowMo
(088257F4 at 08825848; event name in a1, arguments in f12..f14), right at
MsgWeaponBroken, and nothing set it back. Prints every animation event that
reaches 088257F4 ("GAME ANIMEV"), to see whether a SetSlowMo back to 1
follows in the weapon-break animation and what interrupts it."""

OLD_SET = 'void psp_func_088DA7A0(void) { psp_body_088DA7A0(0x088DA7A0u); }'
NEW_SET = r'''
#include <stdio.h>
#include <string.h>
#include <psp2/kernel/processmgr.h>
#ifndef SHO_LINE
/* P35: one write per line; the render worker's lines cut into fprintf's pieces (P34). */
#define SHO_LINE(...) do { char sho_line_[320]; snprintf(sho_line_, sizeof sho_line_, __VA_ARGS__); fputs(sho_line_, stderr); } while (0)
#endif
static float sho_ts_f(uint32_t a){ const uint32_t v = psp_read32(a); float f; memcpy(&f, &v, 4); return f; }
void psp_func_088DA7A0(void) {   /* P33: see prepare_timescale.py */
    const uint32_t ra = r_ra;
    psp_body_088DA7A0(0x088DA7A0u);
    static unsigned lines;
    if (lines < 2000) {
        lines++;
        SHO_LINE("GAME TIMESCALE set t=%u ra=%08X from=%.3f to=%.3f rate=%.3f\n", (unsigned)(sceKernelGetProcessTimeWide() / 1000), (unsigned)ra,
                sho_ts_f(0x089F07ACu), sho_ts_f(0x089F07B0u), sho_ts_f(0x089F07B8u));
    }
}
'''

OLD_RESET = 'void psp_func_088DA77C(void) { psp_body_088DA77C(0x088DA77Cu); }'
NEW_RESET = r'''
#include <stdio.h>
#include <psp2/kernel/processmgr.h>
#ifndef SHO_LINE
/* P35: one write per line; the render worker's lines cut into fprintf's pieces (P34). */
#define SHO_LINE(...) do { char sho_line_[320]; snprintf(sho_line_, sizeof sho_line_, __VA_ARGS__); fputs(sho_line_, stderr); } while (0)
#endif
void psp_func_088DA77C(void) {   /* P33: see prepare_timescale.py */
    const uint32_t ra = r_ra;
    static unsigned lines;
    psp_body_088DA77C(0x088DA77Cu);
    if (lines < 200) { lines++; SHO_LINE("GAME TIMESCALE reset t=%u ra=%08X\n", (unsigned)(sceKernelGetProcessTimeWide() / 1000), (unsigned)ra); }
}
'''

OLD_STEP = 'void psp_func_088DA7EC(void) { psp_body_088DA7EC(0x088DA7ECu); }'
NEW_STEP = r'''
#include <stdio.h>
#include <string.h>
#ifndef SHO_LINE
/* P35: one write per line; the render worker's lines cut into fprintf's pieces (P34). */
#define SHO_LINE(...) do { char sho_line_[320]; snprintf(sho_line_, sizeof sho_line_, __VA_ARGS__); fputs(sho_line_, stderr); } while (0)
#endif
static float sho_tss_f(uint32_t a){ const uint32_t v = psp_read32(a); float f; memcpy(&f, &v, 4); return f; }
uint32_t sho_slowmo_frame;   /* P36: the main loop's frame, for SetSlowMo ordering */
void psp_func_088DA7EC(void) {   /* P33: see prepare_timescale.py */
    static uint64_t last; static unsigned lines;
    sho_slowmo_frame++;
    psp_body_088DA7EC(0x088DA7ECu);
    const uint64_t now = sceKernelGetProcessTimeWide();
    if (now - last < 2000000u || lines >= 4000) return;
    last = now; lines++;
    const uint32_t fr = psp_read32(0x08D8BF04u);
    const int ok = fr >= 0x08800000u && fr < 0x0A000000u;
    SHO_LINE("GAME TIMESCALE t=%u scale=%.3f from=%.3f to=%.3f progress=%.3f rate=%.3f percent=%d fast=%u stream=%08X dt_real=%.4f dt_game=%.4f substeps=%d\n",
            (unsigned)(now / 1000), sho_tss_f(0x089F07BCu), sho_tss_f(0x089F07ACu), sho_tss_f(0x089F07B0u), sho_tss_f(0x089F07B4u), sho_tss_f(0x089F07B8u),
            (int)psp_read32(0x089F075Cu), (unsigned)psp_read8(0x089EF21Cu), (unsigned)psp_read32(0x089EF590u),
            ok ? sho_tss_f(fr + 4u) : 0.0f, ok ? sho_tss_f(fr + 8u) : 0.0f, ok ? (int)psp_read32(fr + 32u) : 0);
}
'''

OLD_EVENT = 'void psp_func_088257F4(void) { psp_body_088257F4(0x088257F4u); }'
NEW_EVENT = r'''
#include <stdio.h>
#include <string.h>
#include <psp2/kernel/processmgr.h>
#ifndef SHO_LINE
/* P35: one write per line; the render worker's lines cut into fprintf's pieces (P34). */
#define SHO_LINE(...) do { char sho_line_[320]; snprintf(sho_line_, sizeof sho_line_, __VA_ARGS__); fputs(sho_line_, stderr); } while (0)
#endif
extern uint32_t sho_slowmo_frame;
/* P36: the weapon-break animation slows time (SetSlowMo 0.05 s to 0.1) and
 * ~70-270 ms later restores it (SetSlowMo 0.1 s to 1.0). With our ~90 ms frames
 * both events can fall into one update and arrive restore first, slow second,
 * so time stayed at 0.1 for good (P35: t=114014, t=167960). At 30 FPS they are
 * always in separate updates. A slow-down that follows a restore in the same
 * update is therefore older than it and is dropped: the animation already
 * reached its restore. Arguments: f12 seconds, f13 target (088257F4 passes
 * them to 088DA7A0 swapped). */
void psp_func_088257F4(void) {   /* P34/P36: see prepare_timescale.py */
    static uint32_t restored = 0xFFFFFFFFu; static unsigned lines;
    char name[12]; unsigned n = 0;
    const uint32_t a = r_a1;
    if (a >= 0x08800000u && a < 0x0A000000u) for (; n + 1 < sizeof name; n++) { const char ch = (char)psp_read8(a + n); if (!ch) break; name[n] = ch; }
    name[n] = 0;
    if (!strcmp(name, "SetSlowMo")) {
        const float to = psp_cpu.f[13];
        const int drop = to < 1.0f && restored == sho_slowmo_frame;
        if (to >= 1.0f) restored = sho_slowmo_frame;
        if (lines < 400) { lines++; SHO_LINE("GAME SLOWMO t=%u frame=%u seconds=%.3f to=%.3f%s\n", (unsigned)(sceKernelGetProcessTimeWide() / 1000), (unsigned)sho_slowmo_frame,
                                             psp_cpu.f[12], to, drop ? " dropped=restored_this_frame" : ""); }
        if (drop) return;
    }
    psp_body_088257F4(0x088257F4u);
}
'''


def prepare(source):
    for old, new in ((OLD_SET, NEW_SET), (OLD_RESET, NEW_RESET), (OLD_STEP, NEW_STEP), (OLD_EVENT, NEW_EVENT)):
        if old not in source:
            continue
        assert source.count(old) == 1
        source = source.replace(old, new)
    return source
