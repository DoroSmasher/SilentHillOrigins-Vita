/* The boundary's part of the MatFX material effects (vrw52): included at the end of vrw_game.c
 * (inside its SHO_VRW block: rd32 / rdf / ltm_of / VRW_NO_LIGHTING are that file's). BOUNDARY: reads
 * the game's MatFX material data in PSP memory and hands plain values to the driver; no game code
 * run, nothing written, no GE word read; not native.
 *
 * What the game did (REA 0894DF94 static, 08952074 skinned; 0894DD28 put the effect functions into
 * 08CF8020 / 24 / 28: 0894E588 environment map, 0894E848 dual pass, 0894DB50 UV transform):
 *  - kind 2 environment map, 3 bump + environment map: the mesh's base material (0894D7FC; the
 *    bump of kind 3 is never drawn on the PSP); after all the meshes of the object, each such mesh
 *    once more by 0894E588 with the environment effect (kind 2: data + 0, kind 3: data + 0x30), the
 *    render states vertex alpha 1, source blend 5 (source alpha), destination 2 (one), depth write
 *    0, fog colour 0 when fog is on (restored after). 0894E588: nothing without a texture or when
 *    both factors x 255 round to 0; texture coordinates = the GE's texture matrix (the 3 x 3 of the
 *    object's matrix x inverse(the effect's frame, or the camera's frame when none), x -0.5, then
 *    + 0.5) over the unit model-space normal; the GE's emissive colour = coefficient (+8) x 255,
 *    its diffuse material colour = the factor at +0x10 x 255, ambient material 0, the lighting as
 *    the object's (0894D6C0 then draws with the effect's texture, its own filtering / addressing).
 *    Not drawn with the pass flag 2 (08CF8298) for the static callback, 4 for the skinned one;
 *  - kind 4 dual pass, 0894E848(mesh, flags, dual = data, uv = 0); kind 6 dual + UV transform,
 *    (data + 0x30, data): the base material (with the uv effect's base matrix, +0), then with a
 *    dual texture the mesh again: vertex alpha 1, the dual's source / destination blend, depth
 *    write 0, the raster of the dual texture (0 when the geometry is not textured, flags 0x84), the
 *    uv effect's dual matrix (+4); the base texture's sampler stays (the raster state alone);
 *  - kind 5 UV transform, 0894DB50(mesh, flags, data): the base material with the matrix at +0.
 *    A matrix (0894DBC8): the GE's texture matrix over (u, v, 0) with rows (m0, m1, z), (m4, m5, z),
 *    (m8, m9, z), (m12, m13, w), z = *08CF8030, w = *08CF8034: u' = (u m0 + v m4 + m12) / q,
 *    v' = (u m1 + v m5 + m13) / q, q = z (u + v) + w; none when the matrix is 0 or carries
 *    RenderWare's identity flag 0x20000 (+0xC).
 * MatFX data (RpMatFX material data at material + *08CF7FF8, vrw_game.c matfx_count): two effects
 * of 0x30 bytes, the kind at +0x60. Environment: +0 frame (RwFrame), +4 texture, +8 coefficient,
 * +0x10 the second factor (floats). Dual: +0 texture, +4 / +8 source / destination blend
 * (RenderWare's blend functions). UV transform: +0 base matrix, +4 dual matrix (RwMatrix).
 * RwTexture: +0 raster, +0x50 filtering / addressing. RwFrame: +0x50 its LTM (ltm_of).
 *
 * Here: the same draws through the driver (vrw_mesh_draw: the mesh's uv transform, or an
 * environment-map pass, vrw_driver.h vrw_env_pass), the same render states through vrw_state_set.
 * Differences (counted in VRW MATFX3): q = z (u + v) + w taken as w when z is not 0 (uv_q); a dual
 * pass of untextured geometry is not drawn (dual_untextured: the GE's texture state is undefined
 * there); at most MX_ENV_MAX environment passes an object (env_full). */
#define MX_UV_Z 0x08CF8030u   /* 0894DBC8: the texture matrix's third column, rows 0-2 */
#define MX_UV_W 0x08CF8034u   /* and row 3 */
#define MX_ENV_MAX 32u
static struct { uint64_t env, env_no_tex, env_zero, env_off, env_full, dual, dual_no_tex, dual_untextured, uv, uv_q, uv_bad, effects_off, last; } MX;
typedef struct { vrw_mesh me; vrw_env_pass env; float frame[16]; const float *w; } mx_env_item;   /* w: meshes()' world matrix */
static mx_env_item MQ[MX_ENV_MAX];
static unsigned mq_n;
/* the render states the passes set, put back after: depth write, source / destination blend,
 * vertex alpha, fog colour */
static const uint32_t mx_rs[] = { 8u, 10u, 11u, 12u, 15u };
#define MX_NRS (sizeof mx_rs / sizeof mx_rs[0])
static void mx_save(uint32_t *k){ for (unsigned i = 0; i < MX_NRS; i++) { k[i] = 0; (void)vrw_state_get(mx_rs[i], &k[i]); } }
static void mx_restore(const uint32_t *k){ for (unsigned i = 0; i < MX_NRS; i++) (void)vrw_state_set(mx_rs[i], k[i]); }
static void mx_report(void){
    const uint64_t f = vrw_frames_shown();
    if (f / 300u == MX.last / 300u) return;
    MX.last = f;
    fprintf(stderr, "VRW MATFX3 env=%llu env_no_tex=%llu env_zero=%llu env_off=%llu env_full=%llu dual=%llu dual_no_tex=%llu dual_untextured=%llu "
            "uv=%llu uv_q=%llu uv_bad=%llu effects_off=%llu\n",
            (unsigned long long)MX.env, (unsigned long long)MX.env_no_tex, (unsigned long long)MX.env_zero, (unsigned long long)MX.env_off,
            (unsigned long long)MX.env_full, (unsigned long long)MX.dual, (unsigned long long)MX.dual_no_tex, (unsigned long long)MX.dual_untextured,
            (unsigned long long)MX.uv, (unsigned long long)MX.uv_q, (unsigned long long)MX.uv_bad, (unsigned long long)MX.effects_off);
}
/* the uv transform of the matrix m (0894DBC8) into the mesh's uv; none: the coordinates as they are */
static void mx_uv(uint32_t m, vrw_mesh *me){
    me->uv_on = 0;
    if (!m || (rd32(m + 0x0Cu) & 0x20000u)) return;
    const float z = rdf(MX_UV_Z), q = rdf(MX_UV_W);
    if (z != 0.0f) MX.uv_q++;
    if (!(q > 0.0f || q < 0.0f)) { MX.uv_bad++; return; }
    const float k = 1.0f / q;
    me->uv[0] = rdf(m) * k; me->uv[1] = rdf(m + 0x10u) * k; me->uv[2] = rdf(m + 0x30u) * k;
    me->uv[3] = rdf(m + 4u) * k; me->uv[4] = rdf(m + 0x14u) * k; me->uv[5] = rdf(m + 0x34u) * k;
    me->uv_on = 1; MX.uv++;
}
/* 0894E848: the base material, then the dual pass */
static void mx_dual(const vrw_mesh *me, const float *w, uint32_t dual, uint32_t uvfx, uint32_t flags){
    vrw_mesh b = *me;
    mx_uv(uvfx ? rd32(uvfx) : 0u, &b);
    vrw_mesh_draw(&b, w);
    const uint32_t tex = rd32(dual);
    if (!tex) { MX.dual_no_tex++; return; }
    if (!(flags & 0x84u)) { MX.dual_untextured++; return; }
    vrw_mesh d = *me;
    d.raster = rd32(tex);   /* the filtering / addressing: the base texture's (me) */
    mx_uv(uvfx ? rd32(uvfx + 4u) : 0u, &d);
    uint32_t keep[MX_NRS]; mx_save(keep);
    (void)vrw_state_set(12u, 1u); (void)vrw_state_set(10u, rd32(dual + 4u)); (void)vrw_state_set(11u, rd32(dual + 8u)); (void)vrw_state_set(8u, 0u);
    vrw_mesh_draw(&d, w);
    mx_restore(keep);
    MX.dual++;
}
/* 0894E588's pass of one mesh, kept for after the object's meshes (environment effect at e) */
static void mx_env_queue(const vrw_mesh *me, const float *w, uint32_t e, uint32_t flags){
    const uint32_t tex = rd32(e + 4u);
    if (!tex) { MX.env_no_tex++; return; }
    const float c1 = floorf(rdf(e + 8u) * 255.0f + 0.5f), c2 = floorf(rdf(e + 0x10u) * 255.0f + 0.5f);
    if (c1 + c2 == 0.0f) { MX.env_zero++; return; }
    if (mq_n >= MX_ENV_MAX) { MX.env_full++; return; }
    mx_env_item *q = &MQ[mq_n++];
    q->me = *me; q->w = w;
    q->me.uv_on = 0;
    q->me.raster = (flags & 0x84u) ? rd32(tex) : 0u;
    q->me.filter_addressing = (flags & 0x84u) ? rd32(tex + 0x50u) & 0xFFFFu : 0u;
    const uint32_t frame = rd32(e);
    if (frame) { ltm_of(frame, q->frame); q->env.frame = q->frame; } else q->env.frame = NULL;   /* NULL: the camera's */
    q->env.coef = (c1 < 0.0f ? 0.0f : c1 > 255.0f ? 255.0f : c1) / 255.0f;   /* the GE's colour bytes */
    q->env.diffuse = (c2 < 0.0f ? 0.0f : c2 > 255.0f ? 255.0f : c2) / 255.0f;
    q->me.env = &q->env;
}
/* vrw_game.c meshes(): a mesh of a MatFX model with its effect (fx: the MatFX data, 0 = none) */
static void matfx_mesh(const vrw_mesh *me, const float *w, uint32_t fx, uint32_t flags, int skinned){
    const uint32_t pass = rd32(VRW_NO_LIGHTING);   /* the pass flags (08965B9C / 08965CBC) */
    const uint32_t kind = fx ? rd32(fx + 0x60u) : 0u;
    mx_report();
    if (skinned && (pass & 4u)) { if (kind) MX.effects_off++; vrw_mesh_draw(me, w); return; }   /* 08952074: no material, no effect */
    switch (kind) {
    case 2u: case 3u:
        vrw_mesh_draw(me, w);
        if (!skinned && (pass & 2u)) { MX.env_off++; return; }   /* 0894DF94: no environment pass */
        {   /* vrw166 (diagnostic): the bench's "skinenv off": the skinned models' environment pass left out (its cost alone) */
            extern volatile int sho_bench_skinenv_off __attribute__((weak));
            if (skinned && &sho_bench_skinenv_off && sho_bench_skinenv_off) { MX.env_off++; return; }
        }
        mx_env_queue(me, w, kind == 2u ? fx : fx + 0x30u, flags);
        return;
    case 4u: mx_dual(me, w, fx, 0u, flags); return;
    case 5u: { vrw_mesh b = *me; mx_uv(rd32(fx), &b); vrw_mesh_draw(&b, w); return; }
    case 6u: mx_dual(me, w, fx + 0x30u, fx, flags); return;
    default: vrw_mesh_draw(me, w); return;
    }
}
/* after the object's meshes: its environment-map passes under 0894DF94's render states */
static void matfx_env_flush(void){
    if (!mq_n) return;
    uint32_t keep[MX_NRS], fog = 0; mx_save(keep);
    (void)vrw_state_set(10u, 5u); (void)vrw_state_set(11u, 2u); (void)vrw_state_set(8u, 0u); (void)vrw_state_set(12u, 1u);
    if (vrw_state_get(14u, &fog) && fog) (void)vrw_state_set(15u, 0u);
    for (unsigned i = 0; i < mq_n; i++) { vrw_mesh_draw(&MQ[i].me, MQ[i].w); MX.env++; }
    mx_restore(keep);
    mq_n = 0;
}
