/* Claude 271 (diagnostic, SHO_MEMBENCH=1 builds only): is the flat guest
 * profile paying for TLB misses?
 *
 * Guest RAM (32 MB) and the generated code (~11 MB) live in ordinary 4 KB-page
 * memory; the Cortex-A9 main TLB covers well under 1 MB of it. This boot test
 * measures the latency of dependent random loads (pointer chasing, one load per
 * 64-byte line, random order) in:
 *   heap      the newlib heap (where psp_mem.ram is calloc'ed today)
 *   user_rw   a separate USER_RW memory block
 *   phycont   a USER_MAIN_PHYCONT_RW block (physically contiguous)
 * at a TLB-resident size (256 KB: cache misses only) and at guest-RAM scale
 * (8, 24 MB: cache plus TLB misses). If phycont at 24 MB is clearly faster
 * than heap at 24 MB, larger pages exist and TLB refills are a real cost.
 * Prints MEMBENCH271 lines; runs before the game, touches no guest state. */
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/processmgr.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LINE 64u

static uint32_t rng_state = 0x9E3779B9u;
static uint32_t rng(void) { rng_state ^= rng_state << 13; rng_state ^= rng_state >> 17; rng_state ^= rng_state << 5; return rng_state; }

/* Sattolo shuffle: one cycle through all lines, each line holds the byte
 * offset of the next. */
static int chase_build(uint8_t *base, uint32_t bytes) {
    const uint32_t n = bytes / LINE;
    uint32_t *order = malloc((size_t)n * 4u);
    if (!order) return 0;
    for (uint32_t i = 0; i < n; i++) order[i] = i;
    for (uint32_t i = n - 1u; i > 0; i--) { uint32_t j = rng() % i; uint32_t t = order[i]; order[i] = order[j]; order[j] = t; }
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t from = order[i], to = order[(i + 1u) % n];
        *(volatile uint32_t *)(base + (size_t)from * LINE) = to * LINE;
    }
    free(order);
    return 1;
}

static double chase_ns(uint8_t *base, uint32_t loads) {
    uint32_t off = 0;
    for (uint32_t i = 0; i < 4096u; i++) off = *(volatile uint32_t *)(base + off);   /* warm */
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    for (uint32_t i = 0; i < loads; i++) off = *(volatile uint32_t *)(base + off);
    const uint64_t t1 = sceKernelGetProcessTimeWide();
    if (off == 0xFFFFFFFFu) fputc(' ', stderr);
    return (double)(t1 - t0) * 1000.0 / loads;
}

static void run(const char *kind, uint8_t *base, uint32_t region) {
    static const uint32_t sizes[] = { 256u << 10, 8u << 20, 24u << 20 };
    for (unsigned k = 0; k < sizeof sizes / sizeof *sizes; k++) {
        if (sizes[k] > region) continue;
        if (!chase_build(base, sizes[k])) { fprintf(stderr, "MEMBENCH271 kind=%s bytes=%u build_failed=1\n", kind, sizes[k]); continue; }
        double best = 1e9;
        for (int r = 0; r < 3; r++) { const double ns = chase_ns(base, 400000u); if (ns < best) best = ns; }
        fprintf(stderr, "MEMBENCH271 kind=%s base=%p bytes=%u ns_per_dependent_load=%.1f\n", kind, (void *)base, sizes[k], best);
    }
}

static SceUID block(const char *name, SceKernelMemBlockType type, uint32_t bytes, uint32_t align, uint8_t **out) {
    SceKernelAllocMemBlockOpt opt; memset(&opt, 0, sizeof opt); opt.size = sizeof opt;
    if (align) { opt.attr = SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT; opt.alignment = align; }
    SceUID uid = sceKernelAllocMemBlock(name, type, bytes, align ? &opt : NULL);
    void *p = NULL;
    if (uid >= 0 && sceKernelGetMemBlockBase(uid, &p) < 0) { sceKernelFreeMemBlock(uid); uid = -1; }
    fprintf(stderr, "MEMBENCH271 alloc=%s type=%08X bytes=%u align=%u uid=%08X base=%p\n", name, (unsigned)type, bytes, align, (unsigned)uid, p);
    *out = uid >= 0 ? (uint8_t *)p : NULL;
    return uid;
}

void sho_membench271(void) {
    SceKernelFreeMemorySizeInfo info; memset(&info, 0, sizeof info); info.size = sizeof info;
    if (sceKernelGetFreeMemorySize(&info) >= 0)
        fprintf(stderr, "MEMBENCH271 free user=%d cdram=%d phycont=%d\n", info.size_user, info.size_cdram, info.size_phycont);
    const uint32_t big = 24u << 20;
    uint8_t *heap = malloc(big);
    if (heap) { run("heap", heap, big); free(heap); }
    uint8_t *p;
    SceUID uid = block("sho_bench_rw", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, big, 0, &p);
    if (uid >= 0) { run("user_rw", p, big); sceKernelFreeMemBlock(uid); }
    uid = block("sho_bench_rw1m", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, big, 1u << 20, &p);
    if (uid >= 0) { run("user_rw_align1m", p, big); sceKernelFreeMemBlock(uid); }
    static const uint32_t phycont_sizes[] = { 32u << 20, 24u << 20, 16u << 20, 8u << 20 };
    for (unsigned k = 0; k < sizeof phycont_sizes / sizeof *phycont_sizes; k++) {
        uid = block("sho_bench_phycont", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_RW, phycont_sizes[k], 0, &p);
        if (uid >= 0) { run("phycont", p, phycont_sizes[k]); sceKernelFreeMemBlock(uid); break; }
    }
    fprintf(stderr, "MEMBENCH271 done=1\n");
}
