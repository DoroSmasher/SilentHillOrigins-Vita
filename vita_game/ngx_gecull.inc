/* fab40 (Fable): the GE's own triangle rejection for blended 3D draws.
 *
 * fab39d: the dark smoke of 088F2838 (a triangle list of camera-facing quads,
 * reverse-subtract) covered the whole screen 20+ times over in some fights,
 * 2.9 million PSP pixels in one draw, frames of ~73 ms. The PSP never drew
 * those quads: the GE does not clip a triangle against the near plane or the
 * guard band, it drops it whole (repo/src/hle/ge.c, emit_tri, rules read off
 * hardware tests). GXM clips geometrically and drew each of them over the
 * screen. The rules, per triangle of clip-space corners:
 *   - every corner at w <= 0: not drawn;
 *   - every corner beyond the same x or y plane (or, with depth clamping, past
 *     the far plane): not drawn;
 *   - depth clamping off (DEPTH_CLIP_ENABLE clear): any corner at w = 0 or with
 *     z/w outside -1..1: not drawn;
 *   - depth clamping on: the near plane z + w = 0 is clipped; nothing left: not
 *     drawn;
 *   - then any (clipped) corner outside the 4096-square guard band placed by
 *     OFFSET: not drawn.
 * Applied to blended, unskinned, unmorphed 3D triangle draws of at most 4096
 * vertices (the effects); the kept triangles go to the GPU as a list in their
 * own winding order. Gate: SHO_NGX_GECULL. */
#ifndef SHO_NGX_GECULL
#define SHO_NGX_GECULL 0
#endif
typedef struct { float scale[2], centre[2], off[2]; } ngx_ge_vp;
static uint64_t ngx_gecull_draws, ngx_gecull_changed, ngx_gecull_empty, ngx_gecull_tris, ngx_gecull_dropped;
/* 1: the GE rasterizes this triangle. */
static int ngx_ge_tri_drawn(const float c[3][4], int clamp, const ngx_ge_vp *vp){
    int behind = 0;
    for (int i = 0; i < 3; i++) behind += c[i][3] <= 0.0f;
    if (behind == 3) return 0;
    for (int k = 0; k < 2; k++) {
        int hi = 0, lo = 0;
        for (int i = 0; i < 3; i++) { hi += c[i][k] > c[i][3]; lo += c[i][k] < -c[i][3]; }
        if (hi == 3 || lo == 3) return 0;
    }
    if (clamp && c[0][2] > c[0][3] && c[1][2] > c[1][3] && c[2][2] > c[2][3]) return 0;
    float poly[9][4]; int n = 0;
    if (!clamp) {
        for (int i = 0; i < 3; i++) {
            if (c[i][3] == 0.0f) return 0;
            const float nz = c[i][2] / c[i][3];
            if (!(nz >= -1.0f && nz <= 1.0f)) return 0;
            for (int k = 0; k < 4; k++) poly[n][k] = c[i][k];
            n++;
        }
    } else {   /* Sutherland-Hodgman against z + w >= 0, as ge.c clip_near */
        for (int i = 0; i < 3; i++) {
            const float *a = c[i], *b = c[(i + 1) % 3];
            const float da = a[2] + a[3], db = b[2] + b[3];
            if (da >= 0.0f) { for (int k = 0; k < 4; k++) poly[n][k] = a[k]; n++; }
            if ((da >= 0.0f) != (db >= 0.0f)) { const float t = da / (da - db); for (int k = 0; k < 4; k++) poly[n][k] = a[k] + (b[k] - a[k]) * t; n++; }
        }
        if (n < 3) return 0;
    }
    for (int i = 0; i < n; i++) {
        if (poly[i][3] == 0.0f) return 0;
        const float inv = 1.0f / poly[i][3];
        const float sx = poly[i][0] * inv * vp->scale[0] + vp->centre[0] - vp->off[0];
        const float sy = poly[i][1] * inv * vp->scale[1] + vp->centre[1] - vp->off[1];
        if (!(sx >= -vp->off[0] && sx < 4096.0f - vp->off[0] && sy >= -vp->off[1] && sy < 4096.0f - vp->off[1])) return 0;
    }
    return 1;
}
#if SHO_NGX_GECULL
/* The draw's triangles the GE keeps. 0: draw as it is (all kept, or not a
 * case handled here); 1: *ix_out/*n_out/*prim_out replaced (a list); -1: no
 * triangle is drawn. */
static int ngx_gecull(const ngu_record *rec, const ngu_raster *r, const ngx_vfmt *f, const uint8_t *vp, unsigned nverts,
                      const uint16_t *ix, unsigned n, int prim, const uint16_t **ix_out, unsigned *n_out, int *prim_out){
    const uint32_t vt = rec->vtype;
    if ((vt >> 23 & 1) || !(r->enable >> NGU_BLEND & 1) || (vt >> 9 & 3) || (vt >> 18 & 7) || prim < 3 || prim > 5 ||
        nverts > 4096 || n < 3 || f->off_p < 0) return 0;
    const ngu_xform *x = rec->blk[NGU_BLK_XFORM]; const ngu_view *v = rec->blk[NGU_BLK_VIEW];
    if (!x || !v) return 0;
    static float clip[4096][4];
    static const float sc[4] = { 1, 1.0f / 128.0f, 1.0f / 32768.0f, 1 };
    const unsigned pk = vt >> 7 & 3, ps = ngx_nsz[pk];
    if (!pk) return 0;
    float m[4][4];   /* world * view * proj, row vectors */
    {   float wv[4][3];
        for (int i = 0; i < 4; i++) for (int k = 0; k < 3; k++)
            wv[i][k] = x->world.r[i][0] * v->view.r[0][k] + x->world.r[i][1] * v->view.r[1][k] + x->world.r[i][2] * v->view.r[2][k] + (i == 3 ? v->view.r[3][k] : 0.0f);
        for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++)
            m[i][k] = wv[i][0] * v->proj.r[0][k] + wv[i][1] * v->proj.r[1][k] + wv[i][2] * v->proj.r[2][k] + (i == 3 ? v->proj.r[3][k] : 0.0f); }
    for (unsigned i = 0; i < nverts; i++) {
        const uint8_t *a = vp + i * f->stride + f->off_p;
        const float px = ngx_comp(a, pk, 1) * sc[pk], py = ngx_comp(a + ps, pk, 1) * sc[pk], pz = ngx_comp(a + 2 * ps, pk, 1) * sc[pk];
        for (int k = 0; k < 4; k++) clip[i][k] = px * m[0][k] + py * m[1][k] + pz * m[2][k] + m[3][k];
    }
    const ngx_ge_vp gvp = { { v->vp_scale[0], v->vp_scale[1] }, { v->vp_centre[0], v->vp_centre[1] }, { v->off[0], v->off[1] } };
    const int clamp = r->enable >> NGU_CLIP_PLANES & 1;
    const unsigned tris = prim == 3 ? n / 3 : n - 2;
    uint16_t *out = ngx_alloc(tris * 3 * 2);
    if (!out) return 0;
    unsigned kept = 0;
    for (unsigned t = 0; t < tris; t++) {
        unsigned a, b, c;
        if (prim == 3) { a = ix[3 * t]; b = ix[3 * t + 1]; c = ix[3 * t + 2]; }
        else if (prim == 4) { a = ix[t]; b = ix[t + 1]; c = ix[t + 2]; if (t & 1) { const unsigned s = a; a = b; b = s; } }   /* a strip's odd triangles turn the other way */
        else { a = ix[0]; b = ix[t + 1]; c = ix[t + 2]; }
        if (a >= nverts || b >= nverts || c >= nverts) return 0;
        const float tri[3][4] = { { clip[a][0], clip[a][1], clip[a][2], clip[a][3] }, { clip[b][0], clip[b][1], clip[b][2], clip[b][3] },
                                  { clip[c][0], clip[c][1], clip[c][2], clip[c][3] } };
        if (!ngx_ge_tri_drawn(tri, clamp, &gvp)) continue;
        out[3 * kept] = (uint16_t)a; out[3 * kept + 1] = (uint16_t)b; out[3 * kept + 2] = (uint16_t)c; kept++;
    }
    ngx_gecull_draws++; ngx_gecull_tris += tris; ngx_gecull_dropped += tris - kept;
    if (kept == tris) return 0;
    if (!kept) { ngx_gecull_empty++; return -1; }
    ngx_gecull_changed++;
    *ix_out = out; *n_out = kept * 3; *prim_out = 3;
    return 1;
}
#endif
