/* f1d3 VISUAL: the picture check of an A/B pair on the device, so a visual regression shows
 * in the log and the player is not the visual tester (2026-11-13, f1d2: F1 lit the dark rooms
 * and only a look on the device caught it).
 *
 * The renderer reads its frame back as a coarse grid: SHO_VIS_W x SHO_VIS_H cells over the
 * game's view (logical units, any render scale), each the mean r, g, b (0..255) of the
 * cell's pixels. The bench step `visual` grabs one view three times on the same camera:
 * A1 with the new path, B with the old path, A2 with the new path again (each after the
 * switch has reached the screen). A2 - A1 is what moved by itself in that time (flames,
 * monsters, particles): the noise of each cell. Per cell
 *   d     = max over r, g, b of |B - (A1 + A2) / 2|
 *   noise = max over r, g, b of |A2 - A1|
 *   ex    = max(0, d - noise)          (what the switch changed beyond the scene's own motion)
 *   dl    = |luma(B) - luma((A1 + A2) / 2)|   (luma = 0.299 r + 0.587 g + 0.114 b)
 * pass = 1 when max ex <= SHO_VIS_MAX_EX and mean ex <= SHO_VIS_MEAN_EX.
 * Thresholds: F1 and the old path draw the same pixels up to rounding (stand: colour within
 * 2/255 per pixel, depth within 0.022/65535), so a whole cell (60 x 45 game pixels) moves
 * by well under 1; a stray decal or z-fight edge stays under a few. f1d2's dark rooms were
 * 6.5x too bright (stand e5d.shade: lit vertex colour 0.155), a dark cell at ~20 going to
 * ~100+: far above 8. A global shift of 1.5 per cell (0.6%) already fails the mean.
 * Plain C, no platform calls: the bench, the host test and the renderer share it. */
#ifndef SHO_VISUAL_H
#define SHO_VISUAL_H
#include <math.h>
#define SHO_VIS_W 8
#define SHO_VIS_H 6
#define SHO_VIS_CELLS (SHO_VIS_W * SHO_VIS_H)
#define SHO_VIS_MAX_EX 8.0f
#define SHO_VIS_MEAN_EX 1.5f
typedef struct { float rgb[SHO_VIS_CELLS][3]; } sho_vis_grid;
typedef struct {
    float max_dl, mean_dl;      /* luma, B against the mean of A1 and A2 */
    float max_dc;               /* the largest channel difference of a cell */
    float noise;                /* the largest |A2 - A1| of a cell (the scene's own motion) */
    float max_ex, mean_ex;      /* beyond the noise */
    int worst;                  /* cell of max_ex (row * SHO_VIS_W + column) */
    int pass;
} sho_vis_result;
static inline float sho_vis_luma(const float *c){ return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; }
static inline void sho_vis_compare(const sho_vis_grid *a1, const sho_vis_grid *b, const sho_vis_grid *a2, sho_vis_result *r){
    r->max_dl = r->mean_dl = r->max_dc = r->noise = r->max_ex = r->mean_ex = 0.0f; r->worst = 0;
    for (int i = 0; i < SHO_VIS_CELLS; i++) {
        float a[3], d = 0.0f, n = 0.0f;
        for (int c = 0; c < 3; c++) {
            a[c] = 0.5f * (a1->rgb[i][c] + a2->rgb[i][c]);
            const float dc = fabsf(b->rgb[i][c] - a[c]), nc = fabsf(a2->rgb[i][c] - a1->rgb[i][c]);
            if (dc > d) d = dc;
            if (nc > n) n = nc;
        }
        const float dl = fabsf(sho_vis_luma(b->rgb[i]) - sho_vis_luma(a)), ex = d > n ? d - n : 0.0f;
        if (dl > r->max_dl) r->max_dl = dl;
        if (d > r->max_dc) r->max_dc = d;
        if (n > r->noise) r->noise = n;
        if (ex > r->max_ex) { r->max_ex = ex; r->worst = i; }
        r->mean_dl += dl; r->mean_ex += ex;
    }
    r->mean_dl /= (float)SHO_VIS_CELLS; r->mean_ex /= (float)SHO_VIS_CELLS;
    r->pass = r->max_ex <= SHO_VIS_MAX_EX && r->mean_ex <= SHO_VIS_MEAN_EX;
}
/* the renderer's side (ngx_visual.inc; weak in the bench, absent in host builds):
 * sho_visual_request: ask for the next executed frame's grid, returns its ticket (> 0), or 0;
 * sho_visual_take: 1 when that ticket's grid is ready (copied out with the F1 markers the
 * frame drew and its renderer frame number), 0 not yet, -1 the frame could not be read */
#endif
