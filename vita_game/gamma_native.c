/* bright (2026-11-05): the game's brightness setting as Vita C
 * (SHO_BRIGHT_NATIVE, default on; build.py renames the generated wrapper to
 * native_reference_088E9BC0).
 *
 * What the area is (REA 088E9BC0, called by 088E7B68/088E7E90/088E9DEC with
 * g = 1 - slider * 0.125, slider 1..4; slider 0 never calls it): the frame goes
 * through a curve. The PSP way: 088E9AA0 fills a 256-entry table with
 * min(255, x^(g-1) * 85) in all four bytes, then sprites sample the main buffer
 * as a CLUT32 texture over itself, blend DST_COLOR + 2 * SRC_ALPHA:
 * dst * L + dst * 2L = 3 * dst * L = dst^g. With a1 != 0 one pass, the green
 * byte indexing all three channels; a1 == 0 one pass per channel under a pixel
 * mask.
 * The Vita way (ngx_gamma.inc): one GXM pass with the curve in its fragment
 * program. No table, no GE words, no sprites. The frame's alpha is neither read
 * nor written: the PSP's alpha is the stencil, and the foot shadow's
 * reverse-subtract quad left it 0 under the quad on the Vita, which the old
 * path multiplied into the picture as a dark square (run-shadow2, a = 0.97).
 *
 * Boundary: reads f12 (g), a1 (one pass) and the libgu words 08D8BA44/60; writes
 * the GU state the original leaves, its texture function words 08D8BAC4/C8 and
 * RenderWare's state-dirty bits at 08D8B3F8. */
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <stdio.h>
#include <string.h>
#include "ngu_calls.h"

void native_reference_088E9BC0(void);
int sho_gamma_gpu_ready(void);                                /* ngx_gamma.inc */
int ngu_gamma_record(uint32_t fbp, uint32_t gamma_bits, int one_pass);   /* ngu.c */

#define G_GU        0x08D8BA38u   /* libgu context */
#define G_DRAW_BASE (G_GU + 0x0Cu)
#define G_DRAW_OFF  (G_GU + 0x28u)
#define G_RW_DIRTY  0x08D8B3F8u
#define G_CURVE     0x08D48E40u   /* the original's table: the state keeps pointing at it */

static uint32_t gm_r32(uint32_t a){ const uint32_t *p = psp_mem_ptr(a, 4); return p ? *p : 0; }
static void gm_w32(uint32_t a, uint32_t v){ uint32_t *p = psp_mem_ptr(a, 4); if (p && *p != v) { *p = v; psp_mem_mark_write(a, 4); } }

static uint64_t gm_passes, gm_reference, gm_unrecorded;

void psp_func_088E9BC0(void){
    if (!sho_gamma_gpu_ready()) { gm_reference++; native_reference_088E9BC0(); return; }
    const float gamma = psp_cpu.f[12];
    uint32_t bits; memcpy(&bits, &gamma, 4);
    const uint32_t main = gm_r32(G_DRAW_BASE) + gm_r32(G_DRAW_OFF);
    if (!ngu_gamma_record(main, bits, (psp_cpu.r[5] & 0xFFu) != 0)) gm_unrecorded++;
    /* what the original leaves */
    ngu_set_enable(NGU_ALPHA_TEST, 1); ngu_set_enable(NGU_DEPTH_TEST, 1); ngu_set_enable(NGU_BLEND, 1);
    ngu_set_enable(NGU_TEXTURE_2D, 0); ngu_set_enable(NGU_FRAGMENT_2X, 0);
    ngu_blend_fix(0, 0xFFFFFFFFu); ngu_blend_fix(1, 0xFFFFFFFFu); ngu_blend_func(0, 0, 6);
    ngu_tex_func(0, 1); ngu_tex_mode(7, 0, 0, 0); ngu_tex_filter(1, 1);
    ngu_tex_image(0, 512, 512, 512u, main);
    ngu_clut_load(0x20, G_CURVE); ngu_clut_mode(3, 0, 0xFF, 0);
    ngu_pixel_mask(0);
    gm_w32(G_GU + 0x8Cu, 0u); gm_w32(G_GU + 0x90u, 1u);          /* texture function */
    gm_w32(G_RW_DIRTY, gm_r32(G_RW_DIRTY) | 0x01F8070Fu);
    if (!(++gm_passes & 1023u))
        fprintf(stderr, "PERF BRIGHT passes=%llu guest_entries=%llu unrecorded=%llu\n", (unsigned long long)gm_passes,
                (unsigned long long)gm_reference, (unsigned long long)gm_unrecorded);
}
