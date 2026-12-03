/* The Vita GXM backend: memory the GPU reads, the clock, sleeping (vrw_backend.h).
 *
 * Memory: one memory block per allocation, mapped for the GPU.
 *   VRWB_MEM_FAST              USER_CDRAM_RW, size rounded up to 256 KB, mapped READ | WRITE
 *   VRWB_MEM_GPU_RW            USER_RW (cached LPDDR), size rounded up to 4 KB, mapped READ | WRITE
 *   VRWB_MEM_GPU_READ          USER_RW (cached LPDDR), size rounded up to 4 KB, mapped READ
 *   + VRWB_MEM_UNCACHED        (not FAST) USER_RW_UNCACHE instead of USER_RW (glare: counters the GPU writes)
 * (FAST wins over the other two.) Every allocation is logged in one line (VRWB MEM): name,
 * bytes asked and given, the memory type, the result. A refusal returns 0: no CDRAM is never
 * replaced by other memory. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/gxm.h>
#include "vrw_backend.h"
#include "vrw_gxm.h"

uint64_t vrwb_time_us(void){ return sceKernelGetProcessTimeWide(); }
void vrwb_sleep_us(uint32_t us){ sceKernelDelayThread(us); }

/* vrw194: geometry placement A/B. ux0:data/sho_native/vrw_geo_cdram.txt "1": every GPU_READ
 * block (vertices, indices, uniforms the CPU writes: meshes, im3d, quads, the own model, small
 * images) goes to CDRAM like the render targets; a CDRAM refusal keeps the old LPDDR block.
 * "0": the old placement; no file (vrw283) or anything else: CDRAM. Read once, at the first allocation. */
static int geo_cdram = -1;
static int geo_in_cdram(void){
    if (geo_cdram < 0) {
        geo_cdram = 1;   /* vrw283: on without a file (measured vrw194: truck with the flashlight ~50 -> 60) */
        FILE *f = fopen("ux0:data/sho_native/vrw_geo_cdram.txt", "rb");
        if (f) { char c = 0; if (fread(&c, 1, 1, f) == 1 && c == '0') geo_cdram = 0; fclose(f); }
        fprintf(stderr, "VRWB GEO placement=%s (ux0:data/sho_native/vrw_geo_cdram.txt 0 = geometry in LPDDR)\n", geo_cdram ? "cdram" : "lpddr");
    }
    return geo_cdram;
}

static int mem_alloc_one(vrwb_mem *m, const char *name, uint32_t bytes, unsigned flags);
static uint32_t cdram_given, mem_failed;   /* vrw230: the CDRAM handed out, the refused allocations (run/points-render.csv) */
static uint32_t cdram_peak;   /* vrw231 (B39): the most CDRAM held at once (frees are subtracted now) */
static SceUID cdram_uid[256]; static uint32_t cdram_sz[256];   /* vrw231: the CDRAM blocks held, so a free is subtracted */
/* 0.2.1 (diagnostic, auto-run tour): what each consumer (the allocation's name) holds now, CDRAM and main memory, and its
 * allocations and frees; run/points-mem.csv, one line per name and point (vrw_frame.c vrw_point_*) */
#define MN_NAMES 64u
#define MN_BLOCKS 2048u
static struct { char name[28]; uint64_t cd, ram; uint32_t allocs, frees, allocs0, frees0; } MN[MN_NAMES]; static unsigned mn_n;
static struct { SceUID uid; uint32_t size; uint8_t e, fast; } MB[MN_BLOCKS];
static unsigned mn_of(const char *nm){
    for (unsigned i = 0; i < mn_n; i++) if (!strncmp(MN[i].name, nm, sizeof MN[i].name - 1u)) return i;
    if (mn_n < MN_NAMES) { snprintf(MN[mn_n].name, sizeof MN[mn_n].name, "%s", nm); return mn_n++; }
    return MN_NAMES - 1u;
}
static void mn_alloc(const char *nm, SceUID uid, uint32_t size, int fast){
    const unsigned e = mn_of(nm); MN[e].allocs++; if (fast) MN[e].cd += size; else MN[e].ram += size;
    for (unsigned i = 0; i < MN_BLOCKS; i++) if (!MB[i].uid) { MB[i].uid = uid; MB[i].size = size; MB[i].e = (uint8_t)e; MB[i].fast = (uint8_t)fast; break; }
}
static void mn_free(SceUID uid){
    for (unsigned i = 0; i < MN_BLOCKS; i++) if (MB[i].uid == uid) {
        const unsigned e = MB[i].e; MN[e].frees++; if (MB[i].fast) MN[e].cd -= MB[i].size; else MN[e].ram -= MB[i].size;
        MB[i].uid = 0; return;
    }
}
void vrwb_mem_point(void *file, int end, const char *row){
    if (!end) { for (unsigned i = 0; i < mn_n; i++) { MN[i].allocs0 = MN[i].allocs; MN[i].frees0 = MN[i].frees; } return; }
    FILE *f = (FILE *)file; if (!f) return;
    SceKernelFreeMemorySizeInfo fi; memset(&fi, 0, sizeof fi); fi.size = sizeof fi; sceKernelGetFreeMemorySize(&fi);
    fprintf(f, "%s,FREE,%.2f,%.2f,0,0\n", row, fi.size_cdram / 1048576.0, fi.size_user / 1048576.0);
    for (unsigned i = 0; i < mn_n; i++)
        if (MN[i].cd || MN[i].ram || MN[i].allocs != MN[i].allocs0 || MN[i].frees != MN[i].frees0)
            fprintf(f, "%s,%s,%.2f,%.2f,%u,%u\n", row, MN[i].name, MN[i].cd / 1048576.0, MN[i].ram / 1048576.0, MN[i].allocs - MN[i].allocs0, MN[i].frees - MN[i].frees0);
}
void vrwb_mem_counts(uint32_t *fails, uint32_t *cdram_bytes){ if (fails) *fails = mem_failed; if (cdram_bytes) *cdram_bytes = cdram_given; }
int vrwb_mem_alloc(vrwb_mem *m, const char *name, uint32_t bytes, unsigned flags){
    if ((flags & (VRWB_MEM_GPU_READ | VRWB_MEM_GPU_RW | VRWB_MEM_FAST | VRWB_MEM_UNCACHED)) == VRWB_MEM_GPU_READ && bytes && geo_in_cdram()) {
        if (mem_alloc_one(m, name, bytes, flags | VRWB_MEM_FAST)) return 1;
    }
    return mem_alloc_one(m, name, bytes, flags);
}
static int mem_alloc_one(vrwb_mem *m, const char *name, uint32_t bytes, unsigned flags){
    m->base = NULL;   /* a refusal leaves the rest of m as it was (vrw_backend.h) */
    const char *nm = name ? name : "vrw";
    const int fast = (flags & VRWB_MEM_FAST) != 0;
    const int uncached = !fast && (flags & VRWB_MEM_UNCACHED) != 0;
    const char *type = fast ? "cdram_rw" : uncached ? ((flags & VRWB_MEM_GPU_RW) ? "user_rw_uncache/gpu_rw" : "user_rw_uncache/gpu_read")
                     : (flags & VRWB_MEM_GPU_RW) ? "user_rw/gpu_rw" : "user_rw/gpu_read";
    if (!bytes || !(flags & (VRWB_MEM_GPU_READ | VRWB_MEM_GPU_RW | VRWB_MEM_FAST))) {
        fprintf(stderr, "VRWB MEM name=%s bytes=%u given=0 type=%s flags=%u result=refused(bad request)\n", nm, (unsigned)bytes, type, flags);
        return 0;
    }
    const uint32_t align = fast ? 0x40000u : 0x1000u;
    if (bytes > UINT32_MAX - (align - 1u)) {
        fprintf(stderr, "VRWB MEM name=%s bytes=%u given=0 type=%s flags=%u result=refused(too big)\n", nm, (unsigned)bytes, type, flags);
        return 0;
    }
    const uint32_t size = (bytes + align - 1u) & ~(align - 1u);
    const SceKernelMemBlockType kt = fast ? SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW : uncached ? SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE : SCE_KERNEL_MEMBLOCK_TYPE_USER_RW;
    const int attrib = fast || (flags & VRWB_MEM_GPU_RW) ? SCE_GXM_MEMORY_ATTRIB_RW : SCE_GXM_MEMORY_ATTRIB_READ;
    const SceUID uid = sceKernelAllocMemBlock(nm, kt, size, NULL);
    if (uid < 0) {
        mem_failed++;
        if (fast) {   /* vrw232 (diagnostic): what CDRAM is left and its largest single piece (probed, freed at once) */
            SceKernelFreeMemorySizeInfo fi; memset(&fi, 0, sizeof fi); fi.size = sizeof fi;
            const int rf = sceKernelGetFreeMemorySize(&fi);
            uint32_t lo = 0, hi = size / 0x40000u;   /* in 256 KB steps: the largest that allocates */
            while (lo < hi) { const uint32_t mid = (lo + hi + 1u) / 2u; const SceUID t = sceKernelAllocMemBlock("vrw_probe", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, mid * 0x40000u, NULL);
                              if (t >= 0) { sceKernelFreeMemBlock(t); lo = mid; } else hi = mid - 1u; }
            fprintf(stderr, "VRWB CDRAM refused name=%s asked_kb=%u free_cdram_kb=%u (rc %08X) largest_piece_kb=%u given_mb=%.1f\n", nm, (unsigned)(size >> 10),
                    (unsigned)(fi.size_cdram >> 10), (unsigned)rf, (unsigned)(lo * 256u), (double)cdram_given / 1048576.0);
        }
        fprintf(stderr, "VRWB MEM name=%s bytes=%u given=0 type=%s flags=%u result=failed(alloc %08X)\n", nm, (unsigned)bytes, type, flags, (unsigned)uid);
        return 0;
    }
    void *p = NULL;
    const int rb = sceKernelGetMemBlockBase(uid, &p);
    if (rb < 0 || !p) {
        fprintf(stderr, "VRWB MEM name=%s bytes=%u given=0 type=%s flags=%u result=failed(base %08X)\n", nm, (unsigned)bytes, type, flags, (unsigned)rb);
        sceKernelFreeMemBlock(uid);
        return 0;
    }
    const int rm = sceGxmMapMemory(p, size, attrib);
    if (rm < 0) {
        fprintf(stderr, "VRWB MEM name=%s bytes=%u given=0 type=%s flags=%u result=failed(map %08X)\n", nm, (unsigned)bytes, type, flags, (unsigned)rm);
        sceKernelFreeMemBlock(uid);
        return 0;
    }
    m->base = (uint8_t *)p; m->bytes = size; m->handle = (intptr_t)uid;
    mn_alloc(nm, uid, size, fast);   /* 0.2.1 */
    /* vrw196: CDRAM handed out so far (blocks are rarely freed; frees not subtracted); vrw230: file scope */
    if (fast) {
        cdram_given += size; if (cdram_given > cdram_peak) cdram_peak = cdram_given;
        for (unsigned i = 0; i < 256u; i++) if (!cdram_uid[i]) { cdram_uid[i] = uid; cdram_sz[i] = size; break; }
    }
    fprintf(stderr, "VRWB MEM name=%s bytes=%u given=%u type=%s flags=%u result=ok cdram_total_mb=%.1f cdram_peak_mb=%.1f\n", nm, (unsigned)bytes, (unsigned)size, type, flags, (double)cdram_given / 1048576.0, (double)cdram_peak / 1048576.0);
    return 1;
}

void vrwb_mem_free(vrwb_mem *m){
    if (!m || !m->base) return;
    sceGxmUnmapMemory(m->base);
    for (unsigned i = 0; i < 256u; i++) if (cdram_uid[i] && cdram_uid[i] == (SceUID)m->handle) {   /* vrw231 */
        cdram_given -= cdram_sz[i]; cdram_uid[i] = 0;
        fprintf(stderr, "VRWB MEM freed bytes=%u type=cdram_rw cdram_total_mb=%.1f cdram_peak_mb=%.1f\n", (unsigned)cdram_sz[i], (double)cdram_given / 1048576.0, (double)cdram_peak / 1048576.0);
        break;
    }
    if (m->handle >= 0) { mn_free((SceUID)m->handle); sceKernelFreeMemBlock((SceUID)m->handle); }
    m->base = NULL; m->bytes = 0; m->handle = -1;
}
