/* F1 E5d (2026-11-13): world sectors drawn by F1 on the render thread. Included by
 * ngx.inc after ngx_f1.inc (its boot-compiled programs).
 *
 * A NGU_REC_NATIVE record with prim 1 is an F1 sector marker (f1/f1_marker.h): the
 * game thread put it where the game's sector renderer would have issued its draws,
 * with the state blocks in force there (target, camera, fog). Here: the target and
 * depth buffer as the old path's draws of that place (ngx_begin, ngx_raster_state:
 * stencil, scissor), the uniform blocks from that camera state (f1d_uniforms_*: the
 * view part once per marker), per mesh the GXM state F1 decided for the program
 * (f1d_state with the GE's alpha-test enable), the vertex program of its key patched
 * for the mesh's attribute layout (made once, kept), the fragment program from the
 * boot set, the record's GXM texture, one sceGxmDraw. No GE state is read beyond the
 * camera, target and alpha-test enable; no vtype, no GE vertex decoding.
 *
 * f1d3: the dark lamp scene. The renderer's lamp section state (NL: the flash293 BEGIN..END
 * markers the game's 08847100 / 08846B74 put around the interior's world) is in force at the
 * marker as for the old path's draws there: when it is open on the 8888 frame (f1d_dark_scene,
 * the same test ngx_draw makes for its V_BEAM variant), the REPLACE sector programs shade the
 * texel by the lit vertex colour (f1d_view.dark -> uAlpha.z). The beam itself (lamp on) is not
 * F1's: such markers are counted as beam_lost (the game thread refuses the torch frames, so
 * it must stay 0).
 *
 * Log, every 300 frames:
 *   PERF F1DRAW_GPU frame= markers= meshes= us= us_per_mesh= skipped= vprogs= vprog_fail= no_fprog=
 *     dark= beam_lost=
 *     (us: render-thread time in F1 markers since the last line; skipped: markers not drawn
 *      (shadow pass / no target / no programs: visible as missing geometry, must stay 0);
 *      dark: markers drawn in the dark lamp scene; beam_lost: of them with the lamp's beam on) */
#include "f1/f1_sector_draw.h"
#include "f1/f1_marker.h"

/* 1 when every F1 program compiled, registered and patched at boot: the game thread draws nothing through F1 otherwise */
volatile int sho_f1d_gxm_ready;

static struct {
    struct { uint16_t vkey; uint32_t layout; SceGxmVertexProgram *vp; } vcache[64]; unsigned nv;
    struct { const SceGxmProgram *prog; const SceGxmProgramParameter *p[16]; } params[64]; unsigned np;
    uint16_t *iota; int iota_failed;
    uint64_t markers, meshes, us, skipped, vprog_fail, no_fprog, draws_failed, dark, beam_lost;
    unsigned frame_markers;   /* f1d3 VISUAL: markers drawn in the frame being executed */
} F1D;
enum { F1DP_WORLD, F1DP_VP, F1DP_VIEWZ, F1DP_SCREEN, F1DP_TARGET, F1DP_SCALE, F1DP_FOG, F1DP_UV, F1DP_EMIS, F1DP_AMBL, F1DP_AMB, F1DP_DIF, F1DP_FOGCOL, F1DP_ALPHA, F1DP_N };
static const char *const f1d_pname[F1DP_N] = { "uWorld", "uVP", "uViewZ", "uScreen", "uTarget", "uScale", "uFog", "uUv", "uEmis", "uAmbL", "uAmb", "uDif", "uFogCol", "uAlpha" };
static const uint8_t f1d_pslot[F1DP_N] = { F1G_VU_WORLD, F1G_VU_VP, F1G_VU_VIEWZ, F1G_VU_SCREEN, F1G_VU_TARGET, F1G_VU_SCALE, F1G_VU_FOG, F1G_VU_UV, F1G_VU_EMIS, F1G_VU_AMBL, F1G_VU_AMB, F1G_VU_DIF, 0, 1 };
static const uint8_t f1d_pcount[F1DP_N] = { 4, 4, 1, 1, 1, 1, 1, 2, 1, 1, 1, 1, 1, 1 };

static const SceGxmProgramParameter *const *ngx_f1d_params(const SceGxmProgram *prog){
    for (unsigned i = 0; i < F1D.np; i++) if (F1D.params[i].prog == prog) return F1D.params[i].p;
    if (F1D.np == 64u) return NULL;
    F1D.params[F1D.np].prog = prog;
    for (unsigned k = 0; k < F1DP_N; k++) F1D.params[F1D.np].p[k] = sceGxmProgramFindParameterByName(prog, f1d_pname[k]);
    return F1D.params[F1D.np++].p;
}
/* the vertex program of key k for the mesh's attribute layout */
static SceGxmVertexProgram *ngx_f1d_vprog(uint16_t k, const f1d_mesh *m, const SceGxmProgram **gxp){
    unsigned vi = 0; while (vi < f1_gxm_nvkeys && vi < 32u && f1_gxm_vkeys[vi] != k) vi++;
    if (vi >= f1_gxm_nvkeys || vi >= 32u || !F1G.vgxp[vi]) return NULL;
    *gxp = F1G.vgxp[vi];
    for (unsigned i = 0; i < F1D.nv; i++) if (F1D.vcache[i].vkey == k && F1D.vcache[i].layout == m->layout) return F1D.vcache[i].vp;
    if (F1D.nv == 64u) return NULL;
    static const char *const names[5] = { "aW0", "aUv", "aCol", "aNrm", "aPos" };   /* F1_VA_* order */
    const unsigned on[5] = { (k & F1G_VK_SKIN) != 0, (k & F1G_VK_TEX) != 0, (k & F1G_VK_VCOL) != 0, (k & F1G_VK_LAMPS) != 0, 1u };
    SceGxmVertexAttribute at[5]; unsigned n = 0;
    for (unsigned a = 0; a < F1_VA_COUNT; a++) {
        if (!on[a]) continue;
        const f1_vattr *va = &m->attr[a];
        const SceGxmProgramParameter *p = sceGxmProgramFindParameterByName(F1G.vgxp[vi], names[a]);
        if (!p || !va->type || a == F1_VA_WEIGHT) { F1D.vprog_fail++; return NULL; }   /* sectors are not skinned */
        at[n].streamIndex = 0; at[n].offset = va->offset; at[n].format = (SceGxmAttributeFormat)f1_gxm_attr_format(va->type);
        at[n].componentCount = va->type == F1_AT_U8N4 ? 4u : va->comps;
        at[n].regIndex = (unsigned short)sceGxmProgramParameterGetResourceIndex(p); n++;
    }
    const SceGxmVertexStream st = { m->stride, SCE_GXM_INDEX_SOURCE_INDEX_16BIT };
    SceGxmVertexProgram *vp = NULL;
    if (sceGxmShaderPatcherCreateVertexProgram(patcher, F1G.vid[vi], at, n, &st, 1, &vp) < 0 || !vp) { F1D.vprog_fail++; return NULL; }
    F1D.vcache[F1D.nv].vkey = k; F1D.vcache[F1D.nv].layout = m->layout; F1D.vcache[F1D.nv].vp = vp; F1D.nv++;
    return vp;
}
static const uint16_t *ngx_f1d_iota(void){
    if (F1D.iota || F1D.iota_failed) return F1D.iota;
    const unsigned bytes = 65536u * 2u;
    SceUID uid = sceKernelAllocMemBlock("sho_f1_iota", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE, bytes, NULL);
    void *p = NULL;
    if (uid < 0 || sceKernelGetMemBlockBase(uid, &p) < 0 || !p || sceGxmMapMemory(p, bytes, SCE_GXM_MEMORY_ATTRIB_READ) < 0) { F1D.iota_failed = 1; return NULL; }
    uint16_t *q = p; for (unsigned i = 0; i < 65536u; i++) q[i] = (uint16_t)i;
    return F1D.iota = q;
}

static void ngx_f1_draw(const ngu_record *rec){
    const uint64_t t0 = ngx_now();
    const f1_marker *mk = rec->vertex_data;
    const ngu_raster *r = rec->blk[NGU_BLK_RASTER]; const ngu_view *v = rec->blk[NGU_BLK_VIEW];
    F1D.markers++;
    if (!mk || !mk->s || mk->kind >= F1D_KINDS || !r || !v || NL.in_shadow || ngx_smap_pass) { F1D.skipped++; goto done; }
    ngx_target *t = ngx_target_for(r->fbp, r->fbw, r->psm);
    if (!t) { F1D.skipped++; goto done; }
    ngx_begin(t, r->zbp, 2u);
    if (!ngx_cur) { F1D.skipped++; goto done; }
    ngx_vfog_note(rec, r, v);
    ngx_raster_state(r, v);
    /* the camera state in force, as the old path's draws here would read it */
    f1d_view fv; memset(&fv, 0, sizeof fv);
    for (unsigned i = 0; i < 4; i++) for (unsigned c = 0; c < 3; c++) fv.view[3 * i + c] = v->view.r[i][c];
    memcpy(fv.proj, &v->proj.r[0][0], sizeof fv.proj);
    fv.vp_scale[0] = v->vp_scale[0]; fv.vp_scale[1] = v->vp_scale[1]; fv.vp_centre[0] = v->vp_centre[0]; fv.vp_centre[1] = v->vp_centre[1];
    fv.off[0] = v->off[0]; fv.off[1] = v->off[1]; fv.depth_range[0] = v->depth_range[0]; fv.depth_range[1] = v->depth_range[1];
    fv.target_w = (float)t->w; fv.target_h = (float)t->h; fv.fog_far = r->fog_far; fv.fog_dist = r->fog_dist;
    { float fc[4]; ngx_rgb(fc, r->fog_color, 1.0f); fv.fog_rgb[0] = fc[0]; fv.fog_rgb[1] = fc[1]; fv.fog_rgb[2] = fc[2]; }
    memcpy(fv.origin, mk->origin, sizeof fv.origin);
    /* f1d3: the dark lamp scene, as ngx_draw decides its V_BEAM variant for the old path's draws here */
    fv.dark = ngx_gdiag != 1 && f1d_dark_scene(NL.scene, NL.vp_ok, r->psm == 3, r->fbw == 512);
    if (fv.dark) { F1D.dark++; F1D.beam_lost += NL.active != 0; }
    F1D.frame_markers++;
    static float vu[F1G_VU_FLOATS], fu[F1G_FU_FLOATS];
    f1d_uniforms_view(&fv, vu);
    const f1d_sector *s = mk->s;
    const uint16_t *iota = NULL;
    for (uint32_t i = 0; i < s->nmesh; i++) {
        const f1d_mesh *m = &s->mesh[i];
        if (!m->count) continue;
        f1_gxm_state g; f1d_state(m, mk->kind, mk->ge_atest, &g);
        const SceGxmProgram *vgxp = NULL;
        SceGxmVertexProgram *vp = ngx_f1d_vprog(g.vkey, m, &vgxp);
        unsigned j = 0; while (j < f1_gxm_nfprogs && j < 64u && f1_gxm_fprogs[j] != (uint16_t)(g.fkey << 8 | g.bi)) j++;
        SceGxmFragmentProgram *fp = j < f1_gxm_nfprogs && j < 64u ? F1G.fprog[j] : NULL;
        unsigned q = 0; while (q < F1G.nf && F1G.fkey[q] != g.fkey) q++;
        const SceGxmProgram *fgxp = q < F1G.nf ? F1G.fgxp[q] : NULL;
        if (!vp || !fp || !fgxp) { F1D.no_fprog += !fp || !fgxp; F1D.skipped++; continue; }
        const uint16_t *ix = m->indices;
        if (!ix) { if (!iota) iota = ngx_f1d_iota(); ix = iota; if (!ix) { F1D.skipped++; continue; } }
        sceGxmSetVertexProgram(ctx, vp); sceGxmSetFragmentProgram(ctx, fp);
        sceGxmSetCullMode(ctx, (SceGxmCullMode)g.cull);
        sceGxmSetFrontDepthFunc(ctx, ngx_cur_depth ? (SceGxmDepthFunc)g.depth_func : SCE_GXM_DEPTH_FUNC_ALWAYS);
        sceGxmSetFrontDepthWriteEnable(ctx, ngx_cur_depth && g.depth_write ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
        sceGxmSetFragmentTexture(ctx, 0, g.textured ? (const SceGxmTexture *)m->platform : &white_texture);
        f1d_uniforms_mesh(&fv, m, &g, vu, fu);
        void *u;
        if (sceGxmReserveVertexDefaultUniformBuffer(ctx, &u) < 0) { F1D.draws_failed++; continue; }
        const SceGxmProgramParameter *const *pv = ngx_f1d_params(vgxp);
        if (pv) for (unsigned k = F1DP_WORLD; k <= F1DP_DIF; k++) ngx_uset(u, pv[k], 4u * f1d_pcount[k], vu + 4u * f1d_pslot[k]);
        if (sceGxmReserveFragmentDefaultUniformBuffer(ctx, &u) < 0) { F1D.draws_failed++; continue; }
        const SceGxmProgramParameter *const *pf = ngx_f1d_params(fgxp);
        if (pf) for (unsigned k = F1DP_FOGCOL; k <= F1DP_ALPHA; k++) ngx_uset(u, pf[k], 4u, fu + 4u * f1d_pslot[k]);
        sceGxmSetVertexStream(ctx, 0, m->vertices);
        ngx_w2_class = ngx_w2_classify(r, fp, 0);   /* world2: read by the sceGxmDraw wrapper */
        if (sceGxmDraw(ctx, m->prim == F1_PRIM_STRIP ? SCE_GXM_PRIMITIVE_TRIANGLE_STRIP : SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, ix, m->count) < 0) F1D.draws_failed++;
        else F1D.meshes++;
    }
    t->drawn++; t->written_frame = ngx_stat[7] + 1; t->mem_serial = ngx_frame_mem_serial;
    if (ngx_cur) ngx_scene_draws++;
    if ((int32_t)(mk->frame - sho_f1d_drawn_frame) > 0) sho_f1d_drawn_frame = mk->frame;
done:
    F1D.us += ngx_now() - t0;
}
static void ngx_f1d_report(unsigned long long frame){
    if (!F1D.markers && !F1D.skipped) return;
    fprintf(stderr, "PERF F1DRAW_GPU frame=%llu markers=%llu meshes=%llu us=%llu us_per_frame=%.1f us_per_mesh=%.2f skipped=%llu draws_failed=%llu vprogs=%u vprog_fail=%llu no_fprog=%llu dark=%llu beam_lost=%llu\n",
            frame, (unsigned long long)F1D.markers, (unsigned long long)F1D.meshes, (unsigned long long)F1D.us, (double)F1D.us / 300.0,
            F1D.meshes ? (double)F1D.us / (double)F1D.meshes : 0.0, (unsigned long long)F1D.skipped, (unsigned long long)F1D.draws_failed, F1D.nv,
            (unsigned long long)F1D.vprog_fail, (unsigned long long)F1D.no_fprog, (unsigned long long)F1D.dark, (unsigned long long)F1D.beam_lost);
    F1D.markers = F1D.meshes = F1D.us = F1D.skipped = F1D.draws_failed = F1D.dark = F1D.beam_lost = 0;
}
/* f1d3 VISUAL: the F1 markers the frame just executed drew (reset for the next frame) */
static unsigned ngx_f1d_frame_markers(void){ const unsigned n = F1D.frame_markers; F1D.frame_markers = 0; return n; }
