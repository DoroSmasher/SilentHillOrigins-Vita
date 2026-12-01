/* 00.54 boot micro-benchmark (Vita). Measures, on the device, the cost of
 * the geometry classify kernels and of the primitive operations the
 * emulation helpers are made of, so optimisation choices rest on numbers
 * rather than on estimates. Runs once after the selftests, before the game;
 * saves and restores the guest CPU state. Output: BENCH54 lines in boot.log. */
#include <psp2/kernel/processmgr.h>
#include <psprecomp/cpu.h>
#include <psprecomp/recomp_rt.h>
#include <psprecomp/mem.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "geometry_exact.h"

static volatile float sink_f;
static volatile uint32_t sink_u;
static uint32_t seed = 0x5EED54u;
static uint32_t rnd(void) { seed = seed * 1664525u + 1013904223u; return seed ^ (seed >> 15); }
static float uni(float lo, float hi) { return lo + (hi - lo) * (float)(rnd() & 0xFFFFFF) / 16777216.0f; }

static double ns_per(uint64_t start, uint64_t end, unsigned n) { return (double)(end - start) * 1000.0 / (double)n; }

static void classify_state(void) {
    float *v = psp_cpu.v;
    for (int i = 0; i < 128; i++) v[i] = uni(-1, 1);
    static const int plane[10] = {0, 32, 64, 96, 4, 36, 68, 100, 8, 40};
    static const int limit[10] = {3, 35, 67, 99, 7, 39, 71, 103, 11, 43};
    for (int i = 0; i < 10; i++) {
        float x = uni(-1, 1), y = uni(-1, 1), z = uni(-1, 1), l = sqrtf(x * x + y * y + z * z) + 1e-6f;
        v[plane[i]] = x / l; v[plane[i] + 1] = y / l; v[plane[i] + 2] = z / l; v[limit[i]] = uni(-300, 300);
    }
    for (int r = 0; r < 3; r++) for (int i = 0; i < 4; i++) v[48 + 32 * r + i] = (float)(1u << (4 * r + i));
    psp_cpu.vfpu_ctrl[0] = psp_cpu.vfpu_ctrl[1] = 0xE4;
}

void game_bench54(void) {
    psp_cpu_state saved = psp_cpu;
    const unsigned N = 20000, M = 1000000;
    uint64_t t0, t1;

    /* Geometry classify: fast, exact, original VFPU sequence. */
    classify_state();
    t0 = sceKernelGetProcessTimeWide();
    for (unsigned n = 0; n < N; n++) { psp_cpu.v[16] = (float)(n & 255) - 128.0f; sho_geometry_fast(); }
    t1 = sceKernelGetProcessTimeWide();
    const double fast = ns_per(t0, t1, N);
    classify_state();
    t0 = sceKernelGetProcessTimeWide();
    for (unsigned n = 0; n < N; n++) { psp_cpu.v[16] = (float)(n & 255) - 128.0f; sho_geometry_exact(); }
    t1 = sceKernelGetProcessTimeWide();
    const double exact = ns_per(t0, t1, N);
    classify_state();
    t0 = sceKernelGetProcessTimeWide();
    for (unsigned n = 0; n < N / 4; n++) { psp_cpu.v[16] = (float)(n & 255) - 128.0f; sho_geometry_reference(); }
    t1 = sceKernelGetProcessTimeWide();
    const double reference = ns_per(t0, t1, N / 4);
    fprintf(stderr, "BENCH54 classify_ns fast=%.1f exact=%.1f reference=%.1f\n", fast, exact, reference);

    /* Primitive operations, M iterations each, dependent chains so that the
     * latency (not only throughput) is visible. */
    float a = 1.0001f, b = 0.9999f;
    t0 = sceKernelGetProcessTimeWide();
    for (unsigned n = 0; n < M; n++) a = a * b + 0.5f;
    t1 = sceKernelGetProcessTimeWide();
    sink_f = a;
    const double fmuladd = ns_per(t0, t1, M);

    unsigned taken = 0; a = 0.5f;
    t0 = sceKernelGetProcessTimeWide();
    for (unsigned n = 0; n < M; n++) { a = a * 1.0000001f; if (a > 0.75f) { taken++; a = 0.5f; } }
    t1 = sceKernelGetProcessTimeWide();
    sink_u = taken;
    const double fcompare = ns_per(t0, t1, M);

    uint32_t acc = 0; a = 1.5f;
    t0 = sceKernelGetProcessTimeWide();
    for (unsigned n = 0; n < M; n++) { uint32_t bits; memcpy(&bits, &a, 4); acc += bits >> 23; a = a * 1.0000001f; }
    t1 = sceKernelGetProcessTimeWide();
    sink_u = acc;
    const double fbits = ns_per(t0, t1, M);

    uint32_t i = 12345;
    t0 = sceKernelGetProcessTimeWide();
    for (unsigned n = 0; n < M; n++) i = i * 1664525u + 1013904223u;
    t1 = sceKernelGetProcessTimeWide();
    sink_u = i;
    const double imuladd = ns_per(t0, t1, M);

    float e = 1.0001f;
    t0 = sceKernelGetProcessTimeWide();
    for (unsigned n = 0; n < M; n++) e = psp_fmul(e, 0.9999999f);
    t1 = sceKernelGetProcessTimeWide();
    sink_f = e;
    const double emulated_fmul = ns_per(t0, t1, M);

    double d = 1.0001;
    t0 = sceKernelGetProcessTimeWide();
    for (unsigned n = 0; n < M; n++) d = d * 0.9999999 + 1e-9;
    t1 = sceKernelGetProcessTimeWide();
    sink_f = (float)d;
    const double dmuladd = ns_per(t0, t1, M);

    const uint32_t base = PSP_RAM_BASE + 0x01F00000u;
    uint32_t sum = 0;
    t0 = sceKernelGetProcessTimeWide();
    for (unsigned n = 0; n < M; n++) sum += psp_read32(base + ((n & 1023u) << 2));
    t1 = sceKernelGetProcessTimeWide();
    sink_u = sum;
    const double read32 = ns_per(t0, t1, M);

    t0 = sceKernelGetProcessTimeWide();
    for (unsigned n = 0; n < M; n++) psp_write32(base + ((n & 1023u) << 2), n);
    t1 = sceKernelGetProcessTimeWide();
    const double write32 = ns_per(t0, t1, M);

    fprintf(stderr, "BENCH54 op_ns float_muladd=%.2f float_compare_branch=%.2f float_bits_to_int=%.2f int_muladd=%.2f "
                    "double_muladd=%.2f emulated_fmul=%.2f psp_read32=%.2f psp_write32=%.2f\n",
            fmuladd, fcompare, fbits, imuladd, dmuladd, emulated_fmul, read32, write32);
    memset(psp_mem.ram + (base - PSP_RAM_BASE), 0, 4096);
    psp_mem_mark_write(base, 4096);
    psp_cpu = saved;
}
