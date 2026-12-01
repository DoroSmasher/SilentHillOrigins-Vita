/* 00.69: counters and the sampled reference check of fpu_fast68.h. */
#include "fpu_fast68.h"
#include <stdio.h>

uint32_t sho_fpu68_on = 1, sho_fpu68_fast;
uint64_t sho_fpu68_slow;
static uint64_t sho_fpu68_checks, sho_fpu68_mismatches;
static uint32_t sho_fpu68_fast_seen;

float sho_fpu68_check(int op, float a, float b, float r) {
    const uint32_t kept = psp_cpu.fcr31;          /* cause already cleared */
    const float ref = op == 0 ? psp_fadd(a, b) : op == 1 ? psp_fsub(a, b) : op == 2 ? psp_fmul(a, b) : psp_fdiv(a, b);
    sho_fpu68_checks++;
    if (psp_f32_to_bits(ref) != psp_f32_to_bits(r)) {
        sho_fpu68_mismatches++; sho_fpu68_on = 0;
        fprintf(stderr, "FPU68 MISMATCH op=%d a=%08X b=%08X fast=%08X ref=%08X fcr31=%08X\n", op,
                (unsigned)psp_f32_to_bits(a), (unsigned)psp_f32_to_bits(b),
                (unsigned)psp_f32_to_bits(r), (unsigned)psp_f32_to_bits(ref), (unsigned)kept);
        return ref;                               /* old path's fcr31 stays */
    }
    psp_cpu.fcr31 = kept;
    return r;
}

void sho_fpu68_report(FILE *out, unsigned long long frame) {
    const uint32_t now = sho_fpu68_fast;
    const unsigned long long fast = (uint32_t)(now - sho_fpu68_fast_seen);
    sho_fpu68_fast_seen = now;
    fprintf(out, "PERF FPU68 frame=%llu fast=%llu slow=%llu checks=%llu mismatches=%llu enabled=%u\n",
            frame, fast, (unsigned long long)sho_fpu68_slow, (unsigned long long)sho_fpu68_checks,
            (unsigned long long)sho_fpu68_mismatches, (unsigned)sho_fpu68_on);
    sho_fpu68_slow = sho_fpu68_checks = 0;
}
