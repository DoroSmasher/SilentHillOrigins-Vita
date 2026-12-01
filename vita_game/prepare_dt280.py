"""Claude 280 (diagnostic, SHO_DT280=1): what makes the game's frame step.

The main loop 088DAD30 measures real time (GetSystemTimeLow via 088DD6A8),
clamps the step to 1/60..0.1 s (088DAA94), averages 16 frames, multiplies by
a global factor (word 1980 of 089F0000), by an object's slow-down factor
(0888C8A4 on *089EF590, >= 0.7), by a speed percentage (089F075C, 5..200)
and optionally 1.2, then splits it into substeps. In the Otherworld fight the
game runs well below real speed at ~15 FPS (c279b), which the clamp
alone cannot do. This probe prints every input once per 15 frames, at
L_088DB318 (after the substep loop, both paths), reading guest memory only.
"""

BODY = 'static void psp_body_088DAD30(uint32_t _entry) {'
LABEL = 'L_088DB318:'

NATIVE = r'''
/* Claude 280: frame-step probe (vita_game/prepare_dt280.py). Read-only. */
#include <psprecomp/mem.h>
#include <psprecomp/clock.h>
#include <psprecomp/os.h>
#include <stdio.h>
static void dt280_probe(uint32_t s2, float substeps) {
    static unsigned n; static uint64_t last_wall, last_guest;
    if (++n % 15u) return;
    const uint64_t wall = psp_os_mono_ns() / 1000u, guest = psp_clock_peek();
    const uint32_t obj = psp_read32(0x089EF590u);
    const unsigned fi = (psp_read32(0x089F07A8u) - 1u) & 15u, di = (psp_read32(0x089F080Cu) - 1u) & 15u;
    fprintf(stderr, "PERF DT280 n=%u wall_d_us=%llu guest_d_us=%llu fps_last=%.2f dt_last=%.5f "
        "step0=%.5f step4=%.5f step8=%.5f substeps=%.0f scale1980=%.4f speed_pct=%d obj=%08X obj248=%.4f obj252=%.4f "
        "flag1872=%u flag1880=%u flag_x12=%u s2_24=%u s2_32=%d s2_36=%.2f s2_40=%.4f\n",
        n, (unsigned long long)(wall - last_wall), (unsigned long long)(guest - last_guest),
        psp_read_f32(0x089F0768u + 4u * fi), psp_read_f32(0x089F07CCu + 4u * di),
        psp_read_f32(s2), psp_read_f32(s2 + 4), psp_read_f32(s2 + 8), substeps,
        psp_read_f32(0x089F07BCu), (int)psp_read32(0x089F075Cu), obj,
        obj ? psp_read_f32(obj + 248) : 0.f, obj ? psp_read_f32(obj + 252) : 0.f,
        psp_read8(0x089F0750u), psp_read8(0x089F0758u), psp_read8(0x089EF21Cu),
        psp_read32(s2 + 24), (int)psp_read32(s2 + 32), psp_read_f32(s2 + 36), psp_read_f32(s2 + 40));
    last_wall = wall; last_guest = guest;
}
'''


def prepare(source):
    if BODY not in source:
        return source
    assert source.count(BODY) == 1 and source.count(LABEL) == 1
    source = source.replace(BODY, NATIVE + BODY, 1)
    return source.replace(LABEL, LABEL + ' dt280_probe(r_s2, psp_cpu.f[20]);', 1)
