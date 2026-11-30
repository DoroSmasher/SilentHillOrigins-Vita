/* R7 (2026-11-13, native render plan v2 / N1): is cached main memory (USER_RW =
 * USER_MAIN_RW 0x0C20D060) coherent for GPU reads, and what does it cost against
 * uncached (USER_RW_UNCACHE = USER_MAIN_NC_RW 0x0C208060)? A platform self-test:
 * its own buffers, its own 32x32 target, no game data, no GE, no old-path state.
 * Included by ngx.inc; runs once at boot (SHO_R7 builds only), on the thread that
 * owns the GXM context, before the game's first frame.
 *
 * Source of the hypothesis: bee-san/Rubi_for_vita docs/vita-memory.md section 2
 * ("the GPU caches everything and snoops the CPU L2 for cached LPDDR", citing the
 * SDK's Memory_Management-Tutorial). Secondary source: proven only by this test.
 *
 * Correctness (CPU -> GPU): an 8x8 grid of quads; every iteration the CPU rewrites
 * the same vertex lines (positions + a colour unique to the iteration and cell)
 * with plain cached stores and NO cache maintenance, submits at once, waits for
 * the GPU (sceGxmFinish: ownership, not a flush) and compares the 64 cell centres
 * of the target. A stale vertex shows as a wrong colour. Buffers A (cached) and B
 * (uncached) alternate in blocks inside one run.
 * Cost: CPU fill time of the small grid; CPU fill of a 1 MiB stream; GPU time of a
 * draw that fetches the whole 1 MiB stream (degenerate triangles: vertex fetch only).
 * GPU -> CPU is NOT tested (the target is uncached memory): it stays unknown.
 *
 * Log: R7 CACHE ... lines, then R7 RESULT. Nothing here changes the game's state:
 * every block is freed, every program released. */
#if SHO_R7
typedef struct { float x, y; uint32_t c; } r7_vertex;   /* 12 bytes, as a small dynamic stream */
enum { R7_CELLS = 64, R7_VERTS = R7_CELLS * 6, R7_ITERS = 600, R7_BLOCK = 50, R7_BIG = 1u << 20, R7_W = 32 };

typedef struct { SceUID uid; void *p; unsigned bytes; } r7_block;
static int r7_alloc(r7_block *b, unsigned bytes, int cached){
    b->bytes = (bytes + 4095u) & ~4095u; b->p = NULL;
    b->uid = sceKernelAllocMemBlock(cached ? "sho_r7_cached" : "sho_r7_uncached",
        cached ? SCE_KERNEL_MEMBLOCK_TYPE_USER_RW : SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, b->bytes, NULL);
    if (b->uid < 0) return 0;
    if (sceKernelGetMemBlockBase(b->uid, &b->p) < 0 || !b->p || sceGxmMapMemory(b->p, b->bytes, SCE_GXM_MEMORY_ATTRIB_RW) < 0) {
        sceKernelFreeMemBlock(b->uid); b->uid = -1; b->p = NULL; return 0;
    }
    return 1;
}
static void r7_free(r7_block *b){ if (b->p) { sceGxmUnmapMemory(b->p); sceKernelFreeMemBlock(b->uid); } b->p = NULL; b->uid = -1; }

static uint32_t r7_colour(unsigned it, unsigned cell){
    uint32_t h = (it + 1u) * 2654435761u ^ (cell + 1u) * 40503u;
    h ^= h >> 13; h *= 0x5bd1e995u; h ^= h >> 15;
    return (h & 0x00FEFEFEu) | 0xFF000000u;   /* even channels: exact through U8N -> UCHAR4 */
}
static void r7_fill_grid(r7_vertex *v, unsigned it){
    for (unsigned cell = 0; cell < R7_CELLS; cell++) {
        const float x0 = -1.0f + 2.0f * (float)(cell & 7u) / 8.0f, y0 = -1.0f + 2.0f * (float)(cell >> 3) / 8.0f, d = 2.0f / 8.0f;
        const uint32_t c = r7_colour(it, cell);
        r7_vertex *q = v + cell * 6;
        q[0] = (r7_vertex){ x0, y0, c }; q[1] = (r7_vertex){ x0 + d, y0, c }; q[2] = (r7_vertex){ x0 + d, y0 + d, c };
        q[3] = (r7_vertex){ x0, y0, c }; q[4] = (r7_vertex){ x0 + d, y0 + d, c }; q[5] = (r7_vertex){ x0, y0 + d, c };
    }
}
static int r7_cmp_u64(const void *a, const void *b){ const uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b; return x < y ? -1 : x > y; }
static uint64_t r7_pct(uint64_t *v, unsigned n, unsigned pct){ if (!n) return 0; qsort(v, n, sizeof *v, r7_cmp_u64); return v[(n - 1) * pct / 100]; }

static void ngx_r7_boot(void){
    const uint64_t t_all = sceKernelGetProcessTimeWide();
    end_scene(); sceGxmFinish(ctx);
    static const char vs[] = "void main(float2 aPos:POSITION,float4 aCol:COLOR0,out float4 p:POSITION,out float4 c:COLOR0){p=float4(aPos,0,1);c=aCol;}";
    static const char fs[] = "float4 main(float4 c:COLOR0):COLOR0{return c;}";
    SceGxmProgram *v = ngx_compile("r7_v.cg", vs, 0), *f = ngx_compile("r7_f.cg", fs, 1);
    if (!v || !f) { fprintf(stderr, "R7 RESULT skipped=compile\n"); return; }
    const int ap = ngx_attr(v, "aPos"), ac = ngx_attr(v, "aCol");
    if (ap < 0 || ac < 0) { fprintf(stderr, "R7 RESULT skipped=attributes\n"); return; }
    SceGxmShaderPatcherId vi, fi; SceGxmVertexProgram *vp = NULL; SceGxmFragmentProgram *fp = NULL;
    if (sceGxmShaderPatcherRegisterProgram(patcher, v, &vi) < 0 || sceGxmShaderPatcherRegisterProgram(patcher, f, &fi) < 0) { fprintf(stderr, "R7 RESULT skipped=register\n"); return; }
    const SceGxmVertexAttribute at[2] = { { 0, 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 2, (unsigned short)ap }, { 0, 8, SCE_GXM_ATTRIBUTE_FORMAT_U8N, 4, (unsigned short)ac } };
    const SceGxmVertexStream st = { sizeof(r7_vertex), SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    SceGxmRenderTarget *rt = NULL;
    r7_block grid[2] = { { -1, NULL, 0 }, { -1, NULL, 0 } }, big[2] = { { -1, NULL, 0 }, { -1, NULL, 0 } }, out = { -1, NULL, 0 };
    unsigned stale[2] = { 0, 0 }, checked[2] = { 0, 0 }, first_bad_it[2] = { ~0u, ~0u };
    uint32_t first_bad_got[2] = { 0, 0 }, first_bad_want[2] = { 0, 0 };
    static uint64_t fill_ns[2][R7_ITERS], round_ns[2][R7_ITERS]; unsigned nfill[2] = { 0, 0 };
    uint64_t big_fill_us[2] = { 0, 0 }, big_gpu_us[2] = { 0, 0 };
    SceGxmColorSurface cs;
    if (sceGxmShaderPatcherCreateVertexProgram(patcher, vi, at, 2, &st, 1, &vp) < 0 ||
        sceGxmShaderPatcherCreateFragmentProgram(patcher, fi, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, NULL, v, &fp) < 0) { fprintf(stderr, "R7 RESULT skipped=patch\n"); goto done; }
    { SceGxmRenderTargetParams rp; memset(&rp, 0, sizeof rp); rp.width = R7_W; rp.height = R7_W; rp.scenesPerFrame = 1; rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; rp.driverMemBlock = -1;
      if (sceGxmCreateRenderTarget(&rp, &rt) < 0) { rt = NULL; fprintf(stderr, "R7 RESULT skipped=target\n"); goto done; } }
    if (!r7_alloc(&grid[0], R7_VERTS * sizeof(r7_vertex), 1) || !r7_alloc(&grid[1], R7_VERTS * sizeof(r7_vertex), 0) ||
        !r7_alloc(&big[0], R7_BIG, 1) || !r7_alloc(&big[1], R7_BIG, 0) || !r7_alloc(&out, R7_W * R7_W * 4, 0)) { fprintf(stderr, "R7 RESULT skipped=memory\n"); goto done; }
    if (sceGxmColorSurfaceInit(&cs, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                               SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, R7_W, R7_W, R7_W, out.p) < 0) { fprintf(stderr, "R7 RESULT skipped=surface\n"); goto done; }

#define R7_STATE() do { \
    sceGxmSetViewport(ctx, R7_W / 2.0f, R7_W / 2.0f, R7_W / 2.0f, -R7_W / 2.0f, 0, 1); \
    sceGxmSetTwoSidedEnable(ctx, SCE_GXM_TWO_SIDED_DISABLED); sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE); \
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS); sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED); \
    sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 255, 0); \
    sceGxmSetFrontFragmentProgramEnable(ctx, SCE_GXM_FRAGMENT_PROGRAM_ENABLED); \
    sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_NONE, 0, 0, 0, 0); \
    sceGxmSetVertexProgram(ctx, vp); sceGxmSetFragmentProgram(ctx, fp); } while (0)

    /* correctness + small-fill cost: blocks of R7_BLOCK iterations, A and B alternating */
    for (unsigned it = 0; it < R7_ITERS * 2; it++) {
        const unsigned k = (it / R7_BLOCK) & 1u;   /* 0 = cached (A), 1 = uncached (B) */
        r7_vertex *g = grid[k].p;
        const uint64_t t0 = ngx_now();
        r7_fill_grid(g, it);   /* plain stores, same lines every iteration, no maintenance */
        const uint64_t t1 = ngx_now();
        if (sceGxmBeginScene(ctx, 0, rt, NULL, NULL, NULL, &cs, NULL) < 0) { fprintf(stderr, "R7 RESULT skipped=scene\n"); goto done; }
        R7_STATE();
        sceGxmSetVertexStream(ctx, 0, g);
        sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, R7_VERTS);
        sceGxmEndScene(ctx, NULL, NULL);
        sceGxmFinish(ctx);   /* ownership: the CPU reads the target and rewrites the buffer only after the GPU is done */
        const uint64_t t2 = ngx_now();
        const uint32_t *px = out.p;
        for (unsigned cell = 0; cell < R7_CELLS; cell++) {
            const unsigned cx = (cell & 7u) * 4u + 2u, cy = (cell >> 3) * 4u + 2u;
            const uint32_t got = px[(R7_W - 1u - cy) * R7_W + cx], want = r7_colour(it, cell);   /* viewport flips y: row 0 is the top */
            checked[k]++;
            if (got != want) { if (!stale[k]) { first_bad_it[k] = it; first_bad_got[k] = got; first_bad_want[k] = want; } stale[k]++; }
        }
        if (nfill[k] < R7_ITERS) { fill_ns[k][nfill[k]] = (t1 - t0) * 1000u; round_ns[k][nfill[k]] = (t2 - t1) * 1000u; nfill[k]++; }
    }

    /* 1 MiB stream: CPU fill cost, then GPU fetch cost (degenerate triangles: no pixels) */
    for (unsigned k = 0; k < 2; k++) {
        r7_vertex *b = big[k].p; const unsigned n = R7_BIG / sizeof(r7_vertex) / 3u * 3u;
        uint64_t best_fill = ~0ull, best_gpu = ~0ull;
        for (unsigned rep = 0; rep < 5; rep++) {
            const uint64_t t0 = ngx_now();
            for (unsigned i = 0; i < n; i++) b[i] = (r7_vertex){ 0.25f, 0.25f, 0xFF000000u | rep };
            const uint64_t t1 = ngx_now();
            if (t1 - t0 < best_fill) best_fill = t1 - t0;
            if (sceGxmBeginScene(ctx, 0, rt, NULL, NULL, NULL, &cs, NULL) < 0) break;
            R7_STATE();
            sceGxmSetVertexStream(ctx, 0, b);
            for (unsigned i = 0; i < n; i += 65535u / 3u * 3u) {   /* the 16-bit index list covers 65535 vertices a draw */
                const unsigned cnt = n - i < 65535u / 3u * 3u ? n - i : 65535u / 3u * 3u;
                sceGxmSetVertexStream(ctx, 0, b + i);
                sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, cnt);
            }
            const uint64_t t2 = ngx_now();
            sceGxmEndScene(ctx, NULL, NULL); sceGxmFinish(ctx);
            const uint64_t t3 = ngx_now();
            if (t3 - t2 < best_gpu) best_gpu = t3 - t2;
        }
        big_fill_us[k] = best_fill; big_gpu_us[k] = best_gpu;
    }
#undef R7_STATE
    for (unsigned k = 0; k < 2; k++) {
        const unsigned n = nfill[k];
        const uint64_t f50 = r7_pct(fill_ns[k], n, 50), f99 = r7_pct(fill_ns[k], n, 99), r50 = r7_pct(round_ns[k], n, 50), r99 = r7_pct(round_ns[k], n, 99);
        fprintf(stderr, "R7 CACHE %s type=%08X iters=%u cells_checked=%u stale=%u first_bad_iter=%d got=%08X want=%08X "
                "grid_fill_ns_p50=%llu p99=%llu submit_to_done_ns_p50=%llu p99=%llu big_fill_us=%llu big_gpu_us=%llu\n",
                k ? "B_uncached" : "A_cached", k ? (unsigned)SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE : (unsigned)SCE_KERNEL_MEMBLOCK_TYPE_USER_RW,
                n, checked[k], stale[k], first_bad_it[k] == ~0u ? -1 : (int)first_bad_it[k], (unsigned)first_bad_got[k], (unsigned)first_bad_want[k],
                (unsigned long long)f50, (unsigned long long)f99, (unsigned long long)r50, (unsigned long long)r99,
                (unsigned long long)big_fill_us[k], (unsigned long long)big_gpu_us[k]);
    }
    fprintf(stderr, "R7 RESULT cpu_to_gpu_cached=%s cpu_to_gpu_uncached=%s gpu_to_cpu=untested ms=%.1f\n",
            !checked[0] ? "none" : stale[0] ? "STALE" : "ok", !checked[1] ? "none" : stale[1] ? "STALE" : "ok",
            (double)(sceKernelGetProcessTimeWide() - t_all) / 1000.0);
done:
    sceGxmFinish(ctx);
    if (rt) sceGxmDestroyRenderTarget(rt);
    r7_free(&grid[0]); r7_free(&grid[1]); r7_free(&big[0]); r7_free(&big[1]); r7_free(&out);
    if (vp) sceGxmShaderPatcherReleaseVertexProgram(patcher, vp);
    if (fp) sceGxmShaderPatcherReleaseFragmentProgram(patcher, fp);
    sceGxmShaderPatcherUnregisterProgram(patcher, vi); sceGxmShaderPatcherUnregisterProgram(patcher, fi);
}
#else
static void ngx_r7_boot(void){}
#endif
