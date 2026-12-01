/* g2 (2026-11-03): the game's light-glare visibility query as Vita C
 * (SHO_GLARE_NATIVE, default on; build.py renames the generated wrappers to
 * native_reference_088EBF08 / native_reference_088EC0E0).
 *
 * What the area is (REA 08848118, the glare light update): for a light in
 * front of the camera and on screen it draws a small occlusion quad at the
 * light (stencil ALWAYS 0xFF, ops ZERO/ZERO/REPLACE, depth tested), then
 *   088EBF08(x, y, -, slot) -> byte: 0 = hidden (glare off), else visible
 *     (glare fades in by 0.33 a frame). The PSP way: a POINT sampling the
 *     framebuffer alpha (= stencil) at (x, y) into pixel 480+slot of 04000000,
 *     and a CPU read of the byte the previous frame left there.
 *   088EC0E0(-, slot) -> 0: the light is off or off screen; the PSP drew 0
 *     into that pixel.
 * The Vita way (ngx_glare.inc, glare_vis.h): a GPU visibility test of the
 * stencil at the light's pixel inside the main scene, results per slot in a
 * host bit set two frames later. No GE words, no point, no guest VRAM read.
 *
 * Boundary: reads f12/f13 (x, y), a1 (slot) and the libgu context words
 * 08D8BA44 (draw base) / 08D8BA60 (draw offset), 08D8BA70/74 once per call;
 * writes v0 and the outputs the rest of the frame reads: the GU state the
 * originals leave (ngu setters: draw buffer, scissor, tests off, texture and
 * blend on, blend factors, texture image/mode/func), the libgu context words
 * their kept bodies set (draw buffer 08D8BA88..90, scissor 08D8BA98..A4,
 * texture function 08D8BAC4/C8) and RenderWare's state-dirty bits 0x601 at
 * 08D8B3F8. The probe record is taken before the state changes, so it carries
 * the depth/stencil the occlusion quad wrote. */
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <stdatomic.h>
#include <stdio.h>
#include <psp2/kernel/processmgr.h>
#include "ngu_calls.h"
#include "glare_vis.h"

void native_reference_088EBF08(void), native_reference_088EC0E0(void);
int sho_glare_gpu_ready(void);                               /* ngx_glare.inc */
int ngu_glare_probe(unsigned slot, int x, int y, uint32_t fbp, uint32_t epoch);   /* ngu.c */
extern _Atomic uint32_t sho_glare_visible, sho_glare_epoch[SHO_GLARE_SLOTS];
extern _Atomic int sho_glare_native_on;

#define G_GU        0x08D8BA38u   /* libgu context */
#define G_DRAW_BASE (G_GU + 0x0Cu)
#define G_DRAW_OFF  (G_GU + 0x28u)
#define G_RW_DIRTY  0x08D8B3F8u

static uint32_t gl_r32(uint32_t a){ const uint32_t *p = psp_mem_ptr(a, 4); return p ? *p : 0; }
static void gl_w32(uint32_t a, uint32_t v){ uint32_t *p = psp_mem_ptr(a, 4); if (p && *p != v) { *p = v; psp_mem_mark_write(a, 4); } }

static struct { uint64_t probes, clears, reference, unrecorded, visible, us; uint64_t last; } gl;
static void gl_report(uint64_t now){
    if (!gl.last) { gl.last = now; return; }
    if (now - gl.last < 10000000u) return;
    gl.last = now;
    fprintf(stderr, "PERF GLARE probes=%llu clears=%llu guest_entries=%llu unrecorded=%llu visible_returns=%llu us=%llu bits=%08X\n",
            (unsigned long long)gl.probes, (unsigned long long)gl.clears, (unsigned long long)gl.reference,
            (unsigned long long)gl.unrecorded, (unsigned long long)gl.visible, (unsigned long long)gl.us,
            (unsigned)atomic_load_explicit(&sho_glare_visible, memory_order_relaxed));
}
/* The state both originals leave behind (probe: 088EBF08, else 088EC0E0). */
static void gl_state(uint32_t main, int probe){
    ngu_draw_buffer(3, main, 512u);
    if (probe) { ngu_tex_image(0, 512, 512, 512u, main); ngu_tex_mode(3, 0, 0, 0); }
    ngu_scissor(0, 0, 480, 272);
    ngu_set_enable(NGU_ALPHA_TEST, 0); ngu_set_enable(NGU_DEPTH_TEST, 0); ngu_set_enable(NGU_STENCIL_TEST, 0);
    ngu_set_enable(NGU_TEXTURE_2D, 1); ngu_set_enable(NGU_BLEND, 1);
    ngu_blend_fix(0, probe ? 0xFFFFFFFFu : 0u); ngu_blend_fix(1, 0u);
    ngu_blend_func(0, probe ? 2 : 10, 10);
    if (probe) ngu_tex_func(0, 1);
    gl_w32(G_GU + 0x50u, 3u); gl_w32(G_GU + 0x54u, gl_r32(G_GU + 0x38u)); gl_w32(G_GU + 0x58u, gl_r32(G_GU + 0x3Cu));   /* draw buffer */
    gl_w32(G_GU + 0x60u, 0u); gl_w32(G_GU + 0x64u, 0u); gl_w32(G_GU + 0x68u, 479u); gl_w32(G_GU + 0x6Cu, 271u);       /* scissor */
    if (probe) { gl_w32(G_GU + 0x8Cu, 0u); gl_w32(G_GU + 0x90u, 1u); }                                                  /* texture function */
    gl_w32(G_RW_DIRTY, gl_r32(G_RW_DIRTY) | 0x601u);
}
void psp_func_088EBF08(void){
    const unsigned slot = psp_cpu.r[5];
    if (slot >= SHO_GLARE_SLOTS || !sho_glare_gpu_ready()) { gl.reference++; native_reference_088EBF08(); return; }
    const uint64_t at = sceKernelGetProcessTimeWide();
    const int x = sho_glare_coord(psp_cpu.f[12]), y = sho_glare_coord(psp_cpu.f[13]);
    const uint32_t main = gl_r32(G_DRAW_BASE) + gl_r32(G_DRAW_OFF);
    const uint32_t epoch = atomic_load_explicit(&sho_glare_epoch[slot], memory_order_relaxed);
    atomic_store_explicit(&sho_glare_native_on, 1, memory_order_relaxed);
    if (!ngu_glare_probe(slot, x, y, main, epoch)) gl.unrecorded++;
    gl_state(main, 1);
    const uint32_t v = sho_glare_byte(atomic_load_explicit(&sho_glare_visible, memory_order_acquire), slot);
    psp_cpu.r[2] = v;
    gl.probes++; gl.visible += v != 0;
    const uint64_t now = sceKernelGetProcessTimeWide(); gl.us += now - at; gl_report(now);
}
void psp_func_088EC0E0(void){
    const unsigned slot = psp_cpu.r[5];
    if (slot >= SHO_GLARE_SLOTS || !sho_glare_gpu_ready()) { gl.reference++; native_reference_088EC0E0(); return; }
    const uint64_t at = sceKernelGetProcessTimeWide();
    atomic_store_explicit(&sho_glare_native_on, 1, memory_order_relaxed);
    atomic_fetch_add_explicit(&sho_glare_epoch[slot], 1u, memory_order_release);   /* results of older probes no longer count */
    atomic_fetch_and_explicit(&sho_glare_visible, ~(1u << slot), memory_order_release);
    gl_state(gl_r32(G_DRAW_BASE) + gl_r32(G_DRAW_OFF), 0);
    psp_cpu.r[2] = 0;
    gl.clears++;
    const uint64_t now = sceKernelGetProcessTimeWide(); gl.us += now - at; gl_report(now);
}
