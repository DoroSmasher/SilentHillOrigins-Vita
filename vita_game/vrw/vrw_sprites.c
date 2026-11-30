/* The Vita RenderWare driver: sprites in world space (vrw_sprites.h). Rules: VRW_RULES_RU.md.
 *
 * Each sprite is a pair of world points (a centre plus and minus a half extent across the
 * camera, as the caller computed it). It is drawn as the screen rectangle between the two
 * projected points at the second point's depth: both points go through the current camera's
 * view x projection and the rectangle becomes two triangles of 2D vertices (clip x, y; depth
 * 0..1 as the 3D draws write it), in the frame's order, with the current render states, into
 * the current pass (an effect target's pass: no depth test, effect targets have no depth). */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "vrw_internal.h"
#include "vrw_draw_int.h"

#define BATCH 4096u   /* sprites a command (four 16-bit indexed vertices each) */

static struct { uint64_t calls, sprites, target_sprites, cmds, off, behind, outside, notex, full; } F;

/* clip = p * VP (row vectors) */
static void clip_of(const float *vp, const float *p, float *o){
    for (unsigned j = 0; j < 4u; j++) o[j] = p[0] * vp[j] + p[1] * vp[4u + j] + p[2] * vp[8u + j] + vp[12u + j];
}

int vrw_sprites(const vrw_sprite *s, uint32_t n){ VQ_SYNC(); VRW_CPU0_ONLY(0);
    F.calls++;
    if (!s || !n) return 1;
    uint32_t tw = 0, th = 0;
    const float *vp = vrw_view_projection();
    const int in_target = vrw_draw_in_target();
    if (!vp || !(in_target || vrw_draw_target(&tw, &th))) { F.off += n; return 1; }
    vrw_cmd c; memset(&c, 0, sizeof c);
    int has_alpha = 0;
    if (!vrw_draw_raster(&c, &has_alpha)) { F.notex += n; return 1; }
    vrw_draw_states(&c, has_alpha);
    if (in_target) c.ztest = 0;   /* effect targets have no depth */
    c.prim = VRW_PRIM_TRIANGLES;
    while (n) {
        const uint32_t k = n < BATCH ? n : BATCH;
        uint16_t *ix = NULL;
        vrw_vtx *o = vrw_draw_reserve(4u * k, 6u * k, &ix);
        if (!o) { F.full += n; return 1; }
        uint32_t m = 0;
        for (uint32_t i = 0; i < k; i++) {
            float pa[4], pb[4];
            clip_of(vp, s[i].a, pa); clip_of(vp, s[i].b, pb);
            if (!(pa[3] > 1e-6f) || !(pb[3] > 1e-6f)) { F.behind++; continue; }
            const float ax = pa[0] / pa[3], ay = pa[1] / pa[3], bx = pb[0] / pb[3], by = pb[1] / pb[3], z = 0.5f * pb[2] / pb[3] + 0.5f;
            if ((ax < -1.0f && bx < -1.0f) || (ax > 1.0f && bx > 1.0f) || (ay < -1.0f && by < -1.0f) || (ay > 1.0f && by > 1.0f) || !(z <= 1.0f) || z < 0.0f) {
                F.outside++; continue;   /* the whole rectangle off the screen, or beyond the far plane / before the near one */
            }
            vrw_vtx *q = o + 4u * m;
            const float xy[4][4] = { { ax, ay, 0, 0 }, { bx, ay, 1, 0 }, { bx, by, 1, 1 }, { ax, by, 0, 1 } };
            for (unsigned v = 0; v < 4u; v++) {
                q[v].x = xy[v][0]; q[v].y = xy[v][1]; q[v].z = z; q[v].u = xy[v][2]; q[v].v = xy[v][3];
                memcpy(q[v].rgba, s[i].rgba, 4);
            }
            uint16_t *t = ix + 6u * m;
            const uint16_t b = (uint16_t)(4u * m);
            t[0] = b; t[1] = (uint16_t)(b + 1u); t[2] = (uint16_t)(b + 2u); t[3] = b; t[4] = (uint16_t)(b + 2u); t[5] = (uint16_t)(b + 3u);
            m++;
        }
        if (m && vrw_draw_commit(&c, 4u * m, 6u * m)) { F.cmds++; if (in_target) F.target_sprites += m; else F.sprites += m; }
        s += k; n -= k;
    }
    return 1;
}

void vrw_sprites_report(void){ VQ_SYNC();
    fprintf(stderr, "VRW SPRITES calls=%llu sprites=%llu target_sprites=%llu cmds=%llu off=%llu behind=%llu outside=%llu notex=%llu full=%llu\n",
            (unsigned long long)F.calls, (unsigned long long)F.sprites, (unsigned long long)F.target_sprites, (unsigned long long)F.cmds,
            (unsigned long long)F.off, (unsigned long long)F.behind, (unsigned long long)F.outside, (unsigned long long)F.notex, (unsigned long long)F.full);
}
