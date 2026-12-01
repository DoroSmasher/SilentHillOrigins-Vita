#ifndef SHO_TEXFOOT116_H
#define SHO_TEXFOOT116_H
/* Claude 116: rows of a render target that a live packet can sample when
 * texture_for binds that target's whole GPU texture (texture address ==
 * target start, same format/stride, unswizzled, max_level 0).
 *
 * What the implemented path does (renderer.c draw_packet + live fragment):
 *  - vertex u/v arrive in guest texels (render.h), texscale is 1 for live
 *    packets; the vertex program passes uv*inv_w and q*inv_w, the fragment
 *    divides by max(abs(q*inv_w), 1e-6) (replay_f.cg; the affine variant
 *    divides the vertex value by the proven constant abs(q*inv_w) instead).
 *    With tex_q == 1 and inv_w >= SHO_TEXFOOT_MIN_INV_W at every vertex the
 *    interpolated denominator is >= that threshold, far above the 1e-6
 *    floor, so the floor never applies and the fragment uv is a weighted
 *    (perspective-correct) combination of the vertex uv: inside the vertex
 *    hull. Smaller inv_w (where the floor could pull uv towards 0) and
 *    non-finite u*inv_w or v*inv_w products are unknown. The affine
 *    variant is selected only for one constant q*inv_w, which then also is
 *    >= the threshold. Sprites/points are expanded to quads whose corners
 *    only recombine the vertices' u and v (inv_w = tex_q = 1).
 *  - uv is normalised by the TARGET's guest size (u[17] = 1/gw, 1/gh), then
 *    for repeat (wrap 0) frac() is applied, then the sampler fetches the 2x
 *    physical texture with hardware CLAMP and the packet's POINT/LINEAR
 *    filter. No flip for live packets.
 * Hence, in guest rows of the target:
 *  - clamp: fetched rows lie in [floor(vlo - 0.5), floor(vhi + 0.5)] clamped
 *    to [0, gh); bilinear at 2x physical stays within that (+-0.25 row);
 *  - repeat: frac(v/gh) is the identity only while 0 <= v < gh for every
 *    fragment; a range near either end may wrap to the other end, so it is
 *    accepted only when the whole hull is inside [1, gh - 1] and otherwise
 *    falls back to the whole target.
 * One extra row on each side covers edge evaluation slack. Anything else
 * (non-finite, q != 1, inv_w below the threshold, no vertices) is unknown:
 * whole target. Through-mode/sprite packets carry inv_w = 1. */
#include <math.h>

#define SHO_TEXFOOT_MIN_INV_W 1e-4f   /* 100x the shader's 1e-6 denominator floor */

typedef struct { int known; float vlo, vhi; } sho_uv_hull;

static inline sho_uv_hull sho_uv_hull_of(const psp_vertex *v, int count) {
    sho_uv_hull h = {0, 0.f, 0.f};
    if (count <= 0) return h;
    float lo = INFINITY, hi = -INFINITY;
    for (int k = 0; k < count; k++) {
        const float t = v[k].v;
        const float w = v[k].inv_w;
        if (!isfinite(t) || !isfinite(v[k].u) || v[k].tex_q != 1.f || !isfinite(w) || !(w >= SHO_TEXFOOT_MIN_INV_W) ||
            !isfinite(t * w) || !isfinite(v[k].u * w))
            return h;
        if (t < lo) lo = t;
        if (t > hi) hi = t;
    }
    h.known = 1; h.vlo = lo; h.vhi = hi;
    return h;
}

/* rows [*r0, *r1) of a target gh rows high; 0 = unknown (import all). */
static inline int sho_texfoot_rows(sho_uv_hull h, unsigned gh, int repeat, unsigned *r0, unsigned *r1) {
    if (!h.known || gh == 0 || gh > 4096u) return 0;
    const float g = (float)gh;
    if (repeat && !(h.vlo >= 1.f && h.vhi <= g - 1.f)) return 0;
    /* clamp before converting: values may be huge but finite */
    const float lo = fminf(fmaxf(floorf(h.vlo) - 1.f, 0.f), g - 1.f);
    const float hi = fminf(fmaxf(floorf(h.vhi) + 2.f, 0.f), g);
    unsigned a = (unsigned)lo, b = (unsigned)hi;
    if (b <= a) b = a + 1;
    *r0 = a; *r1 = b;
    return 1;
}
#endif
