"""vrw280: during a movie the game ticks at the movie's pace, by the game's own A/V clocks.

With the H.264 decoder on its own thread (vrw266/271) nothing held the game thread during a movie and the game ran
at 60 (vrw275 FIGHT TEST fps=59.7 in SCENE01): the FMV subtitles ran twice as fast. Before (vrw264, fmv1) our
sceMpegAvcDecode waited for AvPlayer's next frame and the game ran at the movie's 30. vrw279 waited by the Vita's
clock from the first picture: the game's audio starts before that picture, every picture was behind its audio and
the game's A/V sync skipped them all (the first and the last showed it).

Here the wait is the game's own: after each step of the game's movie player (08888D8C, once a tick while a movie
is open; vrw280 hooked the frame end and never logged a wait),
while its movie plays (movie object *089EF54C, playback started: 08D8BB88 == 0, REA 088886d4), the game thread
sleeps (psp_sched_delay: the movie's sound thread and the others run) for as long as the next picture is AHEAD of
the audio, as 08887bbc measures it: the head picture's pts (video queue *m: array +8, head +0x10, count +0x14,
REA 088882bc / 08888308) minus the pts of the audio block being output (audio queue *(m+4): array +0x10, index
+0x18, count +0x1C, REA 08889a90 / 08889b18), 90 kHz. A picture at or behind its audio never waits, so the video
can not fall behind by this wait. A movie without audio (WARN: audio 0/0) is paced by the Vita's clock from its
first displayed picture (nothing to fall behind). At most 40 ms per frame. Never outside a movie.
Offline model (fmvcap_test.c mode 5, audio started 0/150/300 ms before the first picture, 46.4 ms audio steps):
KONAMI 161/159/150 pictures drawn (2/11 skipped = the same as without any wait), 30.4-31.9 ticks a second;
vrw279's wait in the same model: 2/0 drawn.
Reads guest words only; writes nothing.
hd6 (2026-11-30): the audio clock is the pts of the audio block being output, so it moves in steps of one block
(ATRAC3+, ~46 ms): the lead jumped between about -18 and +39 ms (hd5 log FMV SYNC lead_us), 60 % of the frames waited
one extra vblank and 14 % of the movie frames took 50-70 ms (VRW GAP), in the PSP movie (hd3b) as in the HD one (hd5).
Now the clock goes on between two blocks by the Vita's clock from the moment the block's pts was first seen, at most
one block (the last step seen, 10..100 ms; 46.4 ms before the first), so the wait is the real lead.
hd7: hd6's log kept the same 14 % long frames: the lead sat at a steady ~14 ms (the audio clock is the block being
output, the picture is shown later), so 75 % of the frames waited ~15.7 ms on top of the 30 a second frame cap
(prepare_fmv_cap.py) and missed their second vblank (412 of 661 long frames were 50 ms). Now only a lead past 20 ms
waits, and only for the part past 20 ms; the game's own A/V check allows 2 x 3003 / 90 kHz = 67 ms."""
FUNC = '08888D8C'
WRAPPER = 'void psp_func_%s(void) { psp_body_%s(0x%su); }' % (FUNC, FUNC, FUNC)

SYNC = r'''
/* vrw280: see vita_game/prepare_fmv_sync.py */
#include <stdio.h>
#include <psp2/kernel/processmgr.h>
int psp_sched_can_wait(void);
int psp_sched_delay(uint64_t usec);
int psp_ktimer_in_handler(void);
static int sho_fmv_ok(uint32_t a) { return a >= 0x08800000u && a < 0x0A000000u; }
static uint64_t sho_fmv_frames, sho_fmv_waits, sho_fmv_wait_us, sho_fmv_report_us, sho_fmv_calls, sho_fmv_out[6];
static int64_t sho_fmv_last_lead;
static void sho_fmv_report(void) {
    const uint64_t now = sceKernelGetProcessTimeWide();
    if (now < sho_fmv_report_us) return;
    sho_fmv_report_us = now + 5000000u;
    fprintf(stderr, "FMV SYNC calls=%llu frames=%llu waits=%llu wait_avg_us=%llu lead_us=%lld out_nomovie=%llu out_prebuffer=%llu out_novideo=%llu out_vidx=%llu out_aidx=%llu out_noaudio=%llu\n",
            (unsigned long long)sho_fmv_calls, (unsigned long long)sho_fmv_frames, (unsigned long long)sho_fmv_waits,
            (unsigned long long)(sho_fmv_waits ? sho_fmv_wait_us / sho_fmv_waits : 0), (long long)sho_fmv_last_lead,
            (unsigned long long)sho_fmv_out[0], (unsigned long long)sho_fmv_out[1], (unsigned long long)sho_fmv_out[2],
            (unsigned long long)sho_fmv_out[3], (unsigned long long)sho_fmv_out[4], (unsigned long long)sho_fmv_out[5]);
}
static uint32_t sho_fmv_movie, sho_fmv_first_pts; static uint64_t sho_fmv_first_us;
static uint32_t sho_fmv_amovie; static int32_t sho_fmv_apts; static uint64_t sho_fmv_apts_us, sho_fmv_step_us = 46440u;   /* hd6 */
static void sho_fmv_sync_body(void);
static void sho_fmv_sync(void) { sho_fmv_calls++; sho_fmv_sync_body(); sho_fmv_report(); }
static void sho_fmv_sync_body(void) {
    const uint32_t m = psp_read32(0x089EF54Cu);
    if (!sho_fmv_ok(m)) { sho_fmv_out[0]++; sho_fmv_movie = 0; return; }
    if (psp_read32(0x08D8BB88u) != 0) { sho_fmv_out[1]++; return; }
    const uint32_t v = psp_read32(m), a = psp_read32(m + 4u);
    if (!sho_fmv_ok(v) || (int32_t)psp_read32(v + 0x14u) < 1) { sho_fmv_out[2]++; return; }   /* no picture queued */
    const uint32_t vcap = psp_read32(v + 0x18u), vi = psp_read32(v + 0x10u), varr = psp_read32(v + 8u);
    if (!vcap || vi >= vcap || !sho_fmv_ok(varr)) { sho_fmv_out[3]++; return; }
    const int32_t vpts = (int32_t)psp_read32(varr + vi * 4u);
    const uint64_t now = sceKernelGetProcessTimeWide();
    int64_t lead_us;
    if (sho_fmv_ok(a) && (int32_t)psp_read32(a + 0x1Cu) > 0) {                   /* 08887bbc: audio against video */
        const uint32_t acap = psp_read32(a + 0x20u), ai = psp_read32(a + 0x18u), aarr = psp_read32(a + 0x10u);
        if (!acap || ai >= acap || !sho_fmv_ok(aarr)) { sho_fmv_out[4]++; return; }
        const int32_t apts = (int32_t)psp_read32(aarr + ai * 4u);
        if (sho_fmv_amovie != m) { sho_fmv_amovie = m; sho_fmv_apts = apts; sho_fmv_apts_us = now; sho_fmv_step_us = 46440u; }
        else if (apts != sho_fmv_apts) {   /* hd6: a new audio block: its length is the step */
            const int64_t step = (int64_t)(apts - sho_fmv_apts) * 1000 / 90;
            if (step >= 10000 && step <= 100000) sho_fmv_step_us = (uint64_t)step;
            sho_fmv_apts = apts; sho_fmv_apts_us = now;
        }
        uint64_t since = now - sho_fmv_apts_us;
        if (since > sho_fmv_step_us) since = sho_fmv_step_us;
        lead_us = (int64_t)(vpts - apts) * 1000 / 90 - (int64_t)since;
    } else if (!sho_fmv_ok(a)) {                                                    /* no audio track: the Vita's clock */
        if (sho_fmv_movie != m || vpts < (int32_t)sho_fmv_first_pts) { sho_fmv_movie = m; sho_fmv_first_pts = (uint32_t)vpts; sho_fmv_first_us = now; }
        lead_us = (int64_t)(vpts - (int32_t)sho_fmv_first_pts) * 1000 / 90 - (int64_t)(now - sho_fmv_first_us);
    } else { sho_fmv_out[5]++; return; }                                           /* audio not running yet */
    sho_fmv_frames++;
    if (lead_us > 20000 && psp_sched_can_wait() && !psp_ktimer_in_handler()) {   /* hd7: only past 20 ms */
        const uint64_t w = lead_us - 20000 > 40000 ? 40000u : (uint64_t)(lead_us - 20000);
        (void)psp_sched_delay(w);
        sho_fmv_waits++; sho_fmv_wait_us += sceKernelGetProcessTimeWide() - now;
    }
    sho_fmv_last_lead = lead_us;
}
'''


def prepare(source):
    if WRAPPER not in source:   # one batch holds the movie step; the others pass unchanged (checked after the build: sho_fmv_sync)
        return source
    assert source.count(WRAPPER) == 1
    new = ('void psp_func_%s(void) { psp_body_%s(0x%su); '
           '{ const uint32_t v0 = psp_cpu.r[2], v1 = psp_cpu.r[3]; sho_fmv_sync(); psp_cpu.r[2] = v0; psp_cpu.r[3] = v1; } }'
           % (FUNC, FUNC, FUNC))   # the step's answer (1 = movie over) kept across the sleep
    at = source.index(WRAPPER)
    return source[:at] + SYNC + '\n' + new + source[at + len(WRAPPER):]
