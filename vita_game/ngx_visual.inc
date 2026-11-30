/* f1d3 VISUAL (2026-11-13): the renderer's half of the device picture check
 * (bench/sho_visual.h: the grid, the comparison and its thresholds; the bench step
 * `visual` drives it). Included by ngx.inc after ngx_f1_draw.inc.
 *
 * The bench (game thread) asks for a grid with sho_visual_request; at the end of the
 * next frame the render thread executes, the game's scene buffer (0404C000, the 8888
 * frame every world, effect and post draw of the recordings goes to) is finished on the
 * GPU (ngx_end_scene + sceGxmFinish: one stall, only on a requested frame) and read as
 * SHO_VIS_W x SHO_VIS_H cells of the game's 480 x 272 view in game units (any render
 * scale), every third pixel, mean r, g, b; with it the F1 sector markers that frame drew
 * (so the log proves which path drew it). sho_visual_take hands it over. Nothing happens
 * on frames nobody asked for. */
#include "bench/sho_visual.h"
#define NGX_VIS_FRAME_FBP 0x0404C000u   /* the game's scene buffer (sceGuDrawBuffer of the world) */
#define NGX_VIS_VIEW_W 480u             /* the game's view in game units (the guest frame) */
#define NGX_VIS_VIEW_H 272u
static _Atomic int ngx_vis_ticket, ngx_vis_req, ngx_vis_done, ngx_vis_status;
static sho_vis_grid ngx_vis_grid;
static unsigned ngx_vis_markers;
static unsigned long long ngx_vis_frame;
int sho_visual_request(void){
    const int t = atomic_fetch_add_explicit(&ngx_vis_ticket, 1, memory_order_relaxed) + 1;
    atomic_store_explicit(&ngx_vis_req, t, memory_order_release);
    return t;
}
int sho_visual_take(int ticket, float *rgb, unsigned *f1_markers, unsigned long long *frame){
    if (atomic_load_explicit(&ngx_vis_done, memory_order_acquire) != ticket) return 0;
    if (atomic_load_explicit(&ngx_vis_status, memory_order_relaxed) < 0) return -1;
    memcpy(rgb, ngx_vis_grid.rgb, sizeof ngx_vis_grid.rgb);
    *f1_markers = ngx_vis_markers; *frame = ngx_vis_frame;
    return 1;
}
static void ngx_visual_frame_end(void){
    const unsigned markers = ngx_f1d_frame_markers();   /* every frame: the count is per frame */
    const int req = atomic_load_explicit(&ngx_vis_req, memory_order_acquire);
    if (!req || req == atomic_load_explicit(&ngx_vis_done, memory_order_relaxed)) return;
    unsigned px = 0, py = 0; ngx_target *t = ngx_containing(NGX_VIS_FRAME_FBP, &px, &py);
    int status = -1;
    if (t && t->pixels && t->bpp == 4 && t->w > px && t->h > py) {
        ngx_end_scene(); sceGxmFinish(ctx);
        const unsigned s = (unsigned)scale;
        const unsigned vw = t->w - px < NGX_VIS_VIEW_W ? t->w - px : NGX_VIS_VIEW_W, vh = t->h - py < NGX_VIS_VIEW_H ? t->h - py : NGX_VIS_VIEW_H;
        const uint32_t *pix = (const uint32_t *)t->pixels;
        for (unsigned cy = 0; cy < SHO_VIS_H; cy++) for (unsigned cx = 0; cx < SHO_VIS_W; cx++) {
            const unsigned x0 = vw * cx / SHO_VIS_W * s, x1 = vw * (cx + 1) / SHO_VIS_W * s, y0 = vh * cy / SHO_VIS_H * s, y1 = vh * (cy + 1) / SHO_VIS_H * s;
            uint64_t c[3] = { 0, 0, 0 }; unsigned m = 0;
            for (unsigned y = y0 + 1; y < y1; y += 3) for (unsigned x = x0 + 1; x < x1; x += 3) {
                const uint32_t v = pix[(size_t)(py * s + y) * t->pitch + px * s + x];
                c[0] += v & 255u; c[1] += v >> 8 & 255u; c[2] += v >> 16 & 255u; m++;
            }
            float *o = ngx_vis_grid.rgb[cy * SHO_VIS_W + cx];
            for (unsigned k = 0; k < 3; k++) o[k] = m ? (float)c[k] / (float)m : 0.0f;
        }
        status = 1;
    }
    ngx_vis_markers = markers; ngx_vis_frame = (unsigned long long)ngx_stat[7];
    atomic_store_explicit(&ngx_vis_status, status, memory_order_relaxed);
    atomic_store_explicit(&ngx_vis_done, req, memory_order_release);
    fprintf(stderr, "NGX VISUAL ticket=%d frame=%llu status=%d target=%08X at=%u,%u f1_markers=%u\n", req, ngx_vis_frame, status, t ? (unsigned)t->fbp : 0u, px, py, markers);
}
