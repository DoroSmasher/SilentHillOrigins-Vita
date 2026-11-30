/* Claude 177 (diagnostic): what the generated game code pays per guest
 * operation, measured on the device. build.py places this after the lean
 * prelude of a game unit and compiles it with the game-code flags, so the
 * "c77" loops are the exact C the recompiled functions contain (the c77
 * prelude: sho_sp_r32, sho_w177, psp_fmul ... from prepare_c77.py), and the
 * "old"/"c8"/"call" loops rebuild the pre-c77 shapes for comparison.
 *
 * Runs once at boot, before the game, on a 4 KB area near the top of RAM
 * that is saved and restored with the guest CPU state, the probe budget and
 * the write windows. Each loop does 16 operations per iteration with a
 * compiler barrier per iteration; the result is the best of 5 runs minus the
 * empty loop, in ns per operation. Output: BENCH177 lines. Also holds the
 * MIX177 counters (prepare_mix177.py, SHO_MIX177=1 builds). */
#include <psp2/kernel/processmgr.h>
#include <stdio.h>

uint32_t sho_mix177[20];
static const char *const sho_mix177_names[19] = {"alu","nop","lw_sp","lw","sw_sp","sw","lwc1","swc1","load8_16",
    "store8_16","branch","call","jr","fpu_arith","fpu_other","vfpu","muldiv","other","entries"};
void sho_mix177_report(unsigned long long frame) {
    static uint32_t last[19]; static unsigned long long last_frame;
    uint32_t d[19]; unsigned long long total = 0;
    for (int i = 0; i < 19; i++) { d[i] = sho_mix177[i] - last[i]; last[i] = sho_mix177[i]; if (i < 18) total += d[i]; }
    const unsigned long long frames = frame - last_frame; last_frame = frame;
    if (!total) return;
    fprintf(stderr, "PERF MIX177 frame=%llu frames=%llu insns=%llu", frame, frames, total);
    for (int i = 0; i < 19; i++) fprintf(stderr, " %s=%u", sho_mix177_names[i], d[i]);
    fputc('\n', stderr);
}

extern int sho_mem_write_ok;
extern struct sho_spw_t sho_spww;
extern uint32_t sho_spw_write_on;
extern void sho_sp_refresh(void);

/* Pre-c77 shapes. */
#define B177_TAG0(tag, fn, ...) do { const uint32_t sho_sg_ = sho_prof_ge; sho_prof_ge = (tag); (fn)(__VA_ARGS__); sho_prof_ge = sho_sg_; } while (0)
static inline __attribute__((always_inline)) uint32_t b177_r32_c8(uint32_t a) {
    if (__builtin_expect(sho_spw.span && a - sho_spw.lo <= sho_spw.span, 1)) { uint32_t v; memcpy(&v, sho_spw.base + (a - PSP_RAM_BASE), 4); return v; }
    return (psp_read32)(a);
}
static inline __attribute__((always_inline)) void b177_w32_c10(uint32_t a, uint32_t v) {
    if (__builtin_expect(sho_spww.span && a - sho_spww.lo <= sho_spww.span, 1)) {
        const uint32_t off = a - PSP_RAM_BASE;
        memcpy((uint8_t *)sho_spww.base + off, &v, 4);
        const uint64_t s = g_write_serial; g_write_pending = 1u;
        g_ram_write[off >> SHO_WRITE_GRANULE_SHIFT] = s; g_ram_write[(off + 3u) >> SHO_WRITE_GRANULE_SHIFT] = s;
        return;
    }
    (psp_write32)(a, v);
}
/* No serial increment at all (an epoch stamp): what the counter costs. */
static inline __attribute__((always_inline)) void b177_w32_epoch(uint32_t a, uint32_t v) {
    if (__builtin_expect(sho_spww.span && a - sho_spww.lo <= sho_spww.span, 1)) {
        const uint32_t off = a - PSP_RAM_BASE;
        memcpy((uint8_t *)sho_spww.base + off, &v, 4);
        g_ram_write[off >> SHO_WRITE_GRANULE_SHIFT] = g_write_serial;
        return;
    }
    (psp_write32)(a, v);
}

/* An empty guest function in generated form, called in generated form. */
static void psp_body_bench177(uint32_t _entry) { PSP_ENTER(0x08800000u); PSP_SP_ENTER(); (void)_entry; r_v0 = r_a0; PSP_SP_CHECK(0x08800000u); return; }
void __attribute__((noinline)) psp_func_bench177(void) { psp_body_bench177(0x08800000u); }

#define B177_BAR() __asm__ volatile("" ::: "memory")
#define B177_R16(X) X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) X(13) X(14) X(15)
#define B177_LOOP(name, OP) static void __attribute__((noinline)) name(unsigned n) { for (unsigned i = 0; i < n; i++) { B177_R16(OP) B177_BAR(); } }
#define B177_TRAP() if (psp_fpu_trap_pending()) psp_unimplemented(0x08800000u, "FPU exception");
#define DST(k) psp_cpu.r[8 + ((k) & 7)]
#define FD(k) psp_cpu.f[(k) & 7]
#define FS(k) psp_cpu.f[8 + ((k) & 7)]

#define OP_EMPTY(k)
#define OP_ALU(k)        DST(k) = psp_cpu.r[8 + (((k) + 1) & 7)] + (k);
#define OP_LW_C8(k)      DST(k) = b177_r32_c8(r_sp + 4 * (k));
#define OP_LW_C77(k)     DST(k) = sho_sp_r32(r_sp + 4 * (k));
#define OP_LWP_C8(k)     DST(k) = b177_r32_c8(r_a0 + 4 * (k));
#define OP_LWP_C77(k)    DST(k) = sho_sp_r32(r_a0 + 4 * (k));
#define OP_SW_TAG(k)     B177_TAG0(22u, psp_write32, r_sp + 4 * (k), DST(k));
#define OP_SW_CALL(k)    (psp_write32)(r_sp + 4 * (k), DST(k));
#define OP_SW_C10(k)     b177_w32_c10(r_sp + 4 * (k), DST(k));
#define OP_SW_C77(k)     sho_w177(r_sp + 4 * (k), DST(k));
#define OP_SWP_C77(k)    sho_w177(r_a0 + 4 * (k), DST(k));
#define OP_SW_EPOCH(k)   b177_w32_epoch(r_sp + 4 * (k), DST(k));
#define OP_SB_CALL(k)    psp_write8(r_sp + (k), (uint8_t)DST(k));
#define OP_LBU_CALL(k)   DST(k) = psp_read8(r_sp + (k));
#define OP_LWC1_C77(k)   psp_cpu.f[24 + ((k) & 7)] = sho_sp_rf(r_sp + 4 * (k));
#define OP_SWC1_C77(k)   sho_wf177(r_sp + 4 * (k), FD(k));
#define OP_FMUL_OLD(k)   FD(k) = sho_fpu68(2, FD(k), FS(k)); B177_TRAP()
#define OP_FMUL_C77(k)   FD(k) = psp_fmul(FD(k), FS(k)); B177_TRAP()
#define OP_FADD_OLD(k)   FD(k) = sho_fpu68(0, FD(k), psp_cpu.f[16 + ((k) & 7)]); B177_TRAP()
#define OP_FADD_C77(k)   FD(k) = psp_fadd(FD(k), psp_cpu.f[16 + ((k) & 7)]); B177_TRAP()
#define OP_FMUL0_C77(k)  psp_cpu.f[24 + ((k) & 7)] = psp_fmul(psp_cpu.f[16 + ((k) & 7)], FS(k)); B177_TRAP()
#define OP_CALL(k)       r_ra = 0x08800010u; psp_cpu.pc = 0x0880000Cu; \
                         { uint32_t _spc = r_sp; psp_func_bench177(); sho_prof_fn = 0x08800004u; PSP_SP_CALL(0x08800000u, _spc, r_sp); }

B177_LOOP(b177_empty, OP_EMPTY)
B177_LOOP(b177_alu, OP_ALU)
B177_LOOP(b177_lw_c8, OP_LW_C8)
B177_LOOP(b177_lw_c77, OP_LW_C77)
B177_LOOP(b177_lwp_c8, OP_LWP_C8)
B177_LOOP(b177_lwp_c77, OP_LWP_C77)
B177_LOOP(b177_sw_tag, OP_SW_TAG)
B177_LOOP(b177_sw_call, OP_SW_CALL)
B177_LOOP(b177_sw_c10, OP_SW_C10)
B177_LOOP(b177_sw_c77, OP_SW_C77)
B177_LOOP(b177_swp_c77, OP_SWP_C77)
B177_LOOP(b177_sw_epoch, OP_SW_EPOCH)
B177_LOOP(b177_sb_call, OP_SB_CALL)
B177_LOOP(b177_lbu_call, OP_LBU_CALL)
B177_LOOP(b177_lwc1_c77, OP_LWC1_C77)
B177_LOOP(b177_swc1_c77, OP_SWC1_C77)
B177_LOOP(b177_fmul_old, OP_FMUL_OLD)
B177_LOOP(b177_fmul_c77, OP_FMUL_C77)
B177_LOOP(b177_fadd_old, OP_FADD_OLD)
B177_LOOP(b177_fadd_c77, OP_FADD_C77)
B177_LOOP(b177_fmul0_c77, OP_FMUL0_C77)
B177_LOOP(b177_call, OP_CALL)

/* Fresh operands before every run: x*1.0 and x+0.0 keep x = 1.5 (normal),
   0*1.0 is an exact zero. */
static void b177_fregs(void) {
    for (int i = 0; i < 8; i++) { psp_cpu.f[i] = 1.5f; psp_cpu.f[8 + i] = 1.0f; psp_cpu.f[16 + i] = 0.0f; }
}
static double b177_time(void (*fn)(unsigned), unsigned n) {
    double best = 1e30;
    for (int r = 0; r < 5; r++) {
        b177_fregs();
        const uint64_t t0 = sceKernelGetProcessTimeWide(); fn(n); const uint64_t t1 = sceKernelGetProcessTimeWide();
        const double ns = (double)(t1 - t0) * 1000.0 / ((double)n * 16.0);
        if (ns < best) best = ns;
    }
    return best;
}

void sho_bench177(void) {
    /* About 0.7 s of boot: only when ux0:data/sho_native/bench177.txt exists. */
    { FILE *on = fopen("ux0:data/sho_native/bench177.txt", "r"); if (!on) return; fclose(on); }
    if (!psp_mem.ram) { fprintf(stderr, "BENCH177 skipped no_ram=1\n"); return; }
    enum { AREA = 4096u };
    const uint32_t area = PSP_RAM_BASE + PSP_RAM_SIZE - 2u * AREA;
    uint8_t saved_ram[AREA]; uint64_t saved_stamp[AREA / 256u + 1u];
    memcpy(saved_ram, psp_mem.ram + (area - PSP_RAM_BASE), AREA);
    memcpy(saved_stamp, &g_ram_write[(area - PSP_RAM_BASE) >> SHO_WRITE_GRANULE_SHIFT], sizeof saved_stamp);
    const psp_cpu_state saved_cpu = psp_cpu;
    const unsigned saved_budget = sho_probe_budget; const uint32_t saved_write_on = sho_spw_write_on;
    const uint32_t saved_fn = sho_prof_fn;
    uint32_t saved_mix[20]; memcpy(saved_mix, sho_mix177, sizeof saved_mix);
    sho_probe_budget = 0xFFFFFFFFu;
    sho_spw_write_on = 1u; sho_sp_refresh();
    for (int i = 0; i < 32; i++) psp_cpu.r[i] = 0x100u * (uint32_t)i;
    r_sp = area; r_a0 = area + 512u; psp_cpu.fcr31 = 0x00000E00u;
    const unsigned N = 4096u;
    static const struct { const char *name; void (*fn)(unsigned); } t[] = {
        {"alu", b177_alu}, {"lw_c8", b177_lw_c8}, {"lw_c77", b177_lw_c77}, {"lw_ptr_c8", b177_lwp_c8},
        {"lw_ptr_c77", b177_lwp_c77}, {"sw_tag_call", b177_sw_tag}, {"sw_call", b177_sw_call}, {"sw_c10", b177_sw_c10},
        {"sw_c77", b177_sw_c77}, {"sw_ptr_c77", b177_swp_c77}, {"sw_epoch", b177_sw_epoch}, {"sb_call", b177_sb_call},
        {"lbu_call", b177_lbu_call}, {"lwc1_c77", b177_lwc1_c77}, {"swc1_c77", b177_swc1_c77},
        {"fmul_old", b177_fmul_old}, {"fmul_c77", b177_fmul_c77}, {"fadd_old", b177_fadd_old},
        {"fadd_c77", b177_fadd_c77}, {"fmul_zero_c77", b177_fmul0_c77}, {"call", b177_call}};
    const double base = b177_time(b177_empty, N);
    const uint64_t serial0 = g_write_serial;
    fprintf(stderr, "BENCH177 config ops_per_iter=16 iters=%u runs=5 empty_ns_per_op=%.3f write_ok=%d spw_span=%u spww_span=%u fpu68_on=%u\n",
            N, base, sho_mem_write_ok, (unsigned)sho_spw.span, (unsigned)sho_spww.span, (unsigned)sho_fpu68_on);
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++)
        fprintf(stderr, "BENCH177 op=%s ns=%.3f\n", t[i].name, b177_time(t[i].fn, N) - base);
    fprintf(stderr, "BENCH177 done serial_delta=%llu f0=%08X f24=%08X\n", (unsigned long long)(g_write_serial - serial0),
            psp_f32_to_bits(psp_cpu.f[0]), psp_f32_to_bits(psp_cpu.f[24]));
    psp_cpu = saved_cpu; sho_probe_budget = saved_budget; sho_spw_write_on = saved_write_on; sho_prof_fn = saved_fn;
    sho_sp_refresh();
    memcpy(psp_mem.ram + (area - PSP_RAM_BASE), saved_ram, AREA);
    memcpy(&g_ram_write[(area - PSP_RAM_BASE) >> SHO_WRITE_GRANULE_SHIFT], saved_stamp, sizeof saved_stamp);
    memcpy(sho_mix177, saved_mix, sizeof saved_mix);
    fflush(stderr);
}
