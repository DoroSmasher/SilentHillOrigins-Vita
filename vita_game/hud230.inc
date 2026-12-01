/* hud (Fable, 2026-11-03): the HUD composited by the GPU (see hud230_* in
 * present127.inc). One scene per published frame, after the frame's output
 * scene (ngx_async_show) on the same context, so it runs after it in order:
 * colour surface = the slot's pixels, valid region = columns 0..959 and rows
 * 0..b-1 (GXM's region starts at the origin), one rectangle over rows a..b of
 * the slot's HUD texture, point sampled at texel centres; the fragment program
 * discards where the texel is 0 and otherwise writes the texel unchanged (no
 * blending): the CPU merge's "q != 0 replaces the pixel", alpha included.
 * The fragment notification is the slot's next generation, so the display
 * thread (present127_worker) waits for the HUD too and only flips. */
#if SHO_NGX_GPU_BLIT
static struct { SceGxmFragmentProgram *fp; SceGxmRenderTarget *rt; } hud230_gpu;
/* 1: drawn; 2: the scene ended without the draw (its notification still
 * arrives); 0: nothing submitted; -1: the scene could not end (GPU finished). */
static int hud230_draw(uint32_t *pixels, const uint32_t *texels, ngx_blit_vertex *v, unsigned a, unsigned b, const SceGxmNotification *note){
    static const unsigned corners[6] = { 0, 1, 2, 0, 2, 3 };
    for (unsigned i = 0; i < 6; i++) {
        const unsigned c = corners[i], x = (c == 1 || c == 2) ? 960u : 0u, y = c >= 2 ? b : a;
        v[i] = (ngx_blit_vertex){ -1.0f + 2.0f * (float)x / 960.0f, 1.0f - 2.0f * (float)y / 544.0f, (float)x / 1024.0f, (float)y / 544.0f };
    }
    __sync_synchronize();
    SceGxmColorSurface output; SceGxmTexture texture;
    if (sceGxmColorSurfaceInit(&output, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
            SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, 960, 544, 1024, pixels) < 0) return 0;
    if (sceGxmTextureInitLinear(&texture, texels, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8, 1024, 544, 0) < 0) return 0;
    sceGxmTextureSetMinFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT); sceGxmTextureSetMagFilter(&texture, SCE_GXM_TEXTURE_FILTER_POINT);
    sceGxmTextureSetUAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP); sceGxmTextureSetVAddrMode(&texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
    const unsigned tile_end = (b + 31u) & ~31u;   /* rounded out to 32-pixel tiles, as the crop scenes do */
    const SceGxmValidRegion valid = { 959u, (tile_end > 544u ? 544u : tile_end) - 1u };
    if (sceGxmBeginScene(ctx, 0, hud230_gpu.rt, &valid, NULL, NULL, &output, NULL) < 0) return 0;
    sceGxmSetViewport(ctx, 480, 480, 272, -272, 0, 1);
    sceGxmSetTwoSidedEnable(ctx, SCE_GXM_TWO_SIDED_DISABLED); sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS); sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_DISABLED);
    sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP, 255, 0);
    sceGxmSetFrontFragmentProgramEnable(ctx, SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
    sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_NONE, 0, 0, 0, 0);
    sceGxmSetVertexProgram(ctx, ngx_blit.vp); sceGxmSetFragmentProgram(ctx, hud230_gpu.fp);
    const int ok = sceGxmSetFragmentTexture(ctx, 0, &texture) >= 0 && sceGxmSetVertexStream(ctx, 0, v) >= 0 &&
        sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, ngx_seq, 6) >= 0;
    if (sceGxmEndScene(ctx, NULL, note) < 0) { sceGxmFinish(ctx); return -1; }
    return ok ? 1 : 2;
}
static int hud230_compose(present127_slot *s, unsigned a, unsigned b){
    if (!hud230_ready || !s->hud || !s->hud_verts || a >= b || b > 544u || ngx_cur || live_scene_open) return 0;
    if (s->generation >= UINT_MAX - 1u) return 0;
    const SceGxmNotification note = { s->copied.address, s->generation + 1u };
    const int r = hud230_draw(s->pixels, s->hud, (ngx_blit_vertex *)s->hud_verts, a, b, &note);
    if (r <= 0) return 0;   /* no scene, or finished: the earlier generation is written; the CPU merges */
    /* Drawn or not, an ended scene writes the new generation after the output scene's. */
    s->generation = note.value; s->copied.value = note.value;
    return r == 1;
}
static void hud230_init(void){
    const char *why = "ok"; unsigned errors = 0, compared = 0;
    if (!hud230_requested) why = "hud_gpu_txt_0";
    else if (!present127_enabled) why = "present127_off";
    else if (!ngx_blit.ready) why = "blit_gate";
    else if (scale != 2) why = "scale1";
    if (strcmp(why, "ok")) { fprintf(stderr, "HUD GPU GATE enabled=0 reason=%s CPU_merge=1\n", why); return; }
    end_scene();
    static const char fs[] = "float4 main(float2 uv:TEXCOORD0,uniform sampler2D image:TEXUNIT0):COLOR0{"
        "float4 c=tex2D(image,uv);if(c.r+c.g+c.b+c.a<=0.0)discard;return c;}";
    SceGxmProgram *f = ngx_compile("hud230_f.cg", fs, 1);
    SceGxmShaderPatcherId fi;
    if (!f || sceGxmShaderPatcherRegisterProgram(patcher, f, &fi) < 0 ||
        sceGxmShaderPatcherCreateFragmentProgram(patcher, fi, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_MULTISAMPLE_NONE, NULL,
            sceGxmVertexProgramGetProgram(ngx_blit.vp), &hud230_gpu.fp) < 0) why = "program";
    if (!strcmp(why, "ok")) {
        SceGxmRenderTargetParams rp = {0}; rp.width = 960; rp.height = 544; rp.scenesPerFrame = 1;
        rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE; rp.driverMemBlock = -1;
        if (sceGxmCreateRenderTarget(&rp, &hud230_gpu.rt) < 0) why = "render_target";
    }
    if (!strcmp(why, "ok") && !(hud230_cur = calloc(PRESENT127_PIXELS, 4))) why = "cpu_buffer";
    for (unsigned i = 0; i < PRESENT127_SLOTS && !strcmp(why, "ok"); i++) {
        present127_slot *s = &present127_slots[i];
        s->hud = alloc_gpu_try(PRESENT127_PIXELS * 4, "hud230-texture", 0, 0);   /* zeroed: agrees with the copy after its first clear */
        s->hud_verts = alloc_gpu_try(6 * sizeof(ngx_blit_vertex), "hud230-vertices", 0, 0);
        if (!s->hud || !s->hud_verts) why = "gpu_memory";
    }
    if (!strcmp(why, "ok")) {   /* fab53: the known answer always runs once (selftests are off by default since boot1) */
        /* Known answer: the real draw over rows 5..69 (not tile aligned) of a
         * patterned frame, with texels 0, panel 0xE01B1B1B, alpha-0 white,
         * alpha-only and arbitrary values, also outside the rows and columns. */
        const unsigned saved = nb, a = 5, b = 70;
        uint32_t *dst = alloc_gpu_try(PRESENT127_PIXELS * 4, "hud230-gate-frame", 0, 0);
        uint32_t *tex = alloc_gpu_try(PRESENT127_PIXELS * 4, "hud230-gate-texture", 0, 0);
        ngx_blit_vertex *v = alloc_gpu_try(6 * sizeof *v, "hud230-gate-vertices", 0, 0);
        if (dst && tex && v) {
            for (unsigned y = 0; y < 544; y++) for (unsigned x = 0; x < 1024; x++) {
                const unsigned k = y * 1024u + x, h = (x * 2654435761u) ^ (y * 40503u);
                dst[k] = 0xFF000000u | (x & 255u) | ((y & 255u) << 8) | (((x ^ y) & 255u) << 16);
                static const uint32_t kinds[4] = { 0, 0xE01B1B1Bu, 0x00FFFFFFu, 0x80000000u };
                tex[k] = (x + y) % 5u < 4u ? kinds[(x + y) % 5u] : (h | 1u);
            }
            __sync_synchronize();
            if (hud230_draw(dst, tex, v, a, b, NULL) != 1) errors++;
            sceGxmFinish(ctx);
            for (unsigned y = 0; y < 544; y++) for (unsigned x = 0; x < 1024; x++) {
                const unsigned k = y * 1024u + x;
                const uint32_t orig = 0xFF000000u | (x & 255u) | ((y & 255u) << 8) | (((x ^ y) & 255u) << 16);
                const uint32_t want = y >= a && y < b && x < 960u && tex[k] ? tex[k] : orig;
                if (dst[k] != want) errors++;
                compared++;
            }
        } else errors++;
        sceGxmFinish(ctx);
        CHECK(sho_gxm_park_bindings(ctx, vp, parking_fp, &white_texture, parking_vertices));
        while (nb > saved) { block bl = blocks[--nb]; CHECK(sceGxmUnmapMemory(bl.base)); CHECK(sceKernelFreeMemBlock(bl.uid)); gpu_bytes -= bl.bytes; }
        if (errors) why = "known_answer";
    }
    hud230_ready = !strcmp(why, "ok");
    fprintf(stderr, "HUD GPU GATE enabled=%d reason=%s selftest=%d errors=%u compared=%u textures=%u texture_bytes=%u valid_region_rows=1 replace_nonzero=1 blend=0\n",
        hud230_ready, why, sho_selftests_on(), errors, compared, PRESENT127_SLOTS, PRESENT127_PIXELS * 4u);
}
#else
static int hud230_compose(present127_slot *s, unsigned a, unsigned b){ (void)s; (void)a; (void)b; return 0; }
static void hud230_init(void){ fprintf(stderr, "HUD GPU GATE enabled=0 reason=no_gpu_blit_build CPU_merge=1\n"); }
#endif
