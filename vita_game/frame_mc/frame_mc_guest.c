/* frame_mc's guest boundary (the only psp_cpu user of frame_close): each function is ONE guest call into
 * another subsystem, from the game thread, with the guest's sp / ra kept around it.
 *
 *   fmc_g_cam_method   the camera classes' virtual methods (vtables of 08812160's 9 subclasses + the base:
 *                      update +0x2C 0881235C 088153A8 088187F8 0881A2BC 0881BCBC 0881C834 0881CE14 0881DC10
 *                      0881EBCC 0888B298; +0x34 08812364 08815058 08819BE0 0881A07C 0881A950 0881C700
 *                      0881CBA8 0881D600 0881E4F0 0888A7FC; activation +0x44 0881261C 088151E0 08816D30
 *                      0881A084 0881A968 0881C708 0881D524 0881D608 0881F688 0888A814): the camera AI
 *                      (114 functions, ~7000 REA lines with collision probes), the next port
 *   fmc_g_frame_sync   08979DAC RenderWare's dirty frame sync (inside every BeginUpdate): the objects'
 *                      sync callbacks (atomics' world sectors, lights, cameras' frustum: 36 functions)
 *   fmc_g_device       a device entry when the Vita driver's C entry is not linked (non-VRW builds only)
 *   fmc_g_2d_layer     088B2130 the 2D layer (HUD elements 088B19C8: 21 functions)
 *   fmc_g_lamps        08846984 the lamps' shadow maps (177 functions: the renderer)
 *   fmc_g_capture      088E80D8 a queued screen capture (39 functions)
 *   fmc_g_label        088E79B8 the build label (37 functions; vrw postfx counts it)
 *   fmc_g_render_state_reset  088DC25C RenderWare / GU render states (29 functions, the driver's states)
 *   fmc_g_scene_draw   08880834 the scene (368 functions: the renderer; light_native.c owns its native part)
 *   fmc_g_listener     088141A8 / 08881794 / 0889EA24 for the messages frame_close does not make
 *                      (other subsystems' sends: camera scripting, the tick, the flashlight) */
#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include "frame_mc_guest.h"

typedef struct { uint32_t sp, ra; } fmc_gsave;
static inline fmc_gsave g_enter(void) { fmc_gsave s = { psp_cpu.r[29], psp_cpu.r[31] }; psp_cpu.r[29] = (s.sp - 64u) & ~15u; return s; }
static inline void g_leave(fmc_gsave s) { psp_cpu.r[29] = s.sp; psp_cpu.r[31] = s.ra; }
static uint32_t g_call(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, float f12)
{
    const fmc_gsave s = g_enter();
    psp_cpu.r[4] = a0; psp_cpu.r[5] = a1; psp_cpu.r[6] = a2; psp_cpu.r[7] = a3; psp_cpu.f[12] = f12;
    psp_dispatch(fn);
    const uint32_t v = psp_cpu.r[2];
    g_leave(s);
    return v;
}
void fmc_g_cam_method(uint32_t fn, float dt, uint32_t self, uint32_t arg) { (void)g_call(fn, self, arg, 0, 0, dt); }
void fmc_g_frame_sync(void) { (void)g_call(0x08979DACu, 0, 0, 0, 0, 0.0f); }
uint32_t fmc_g_device(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2) { return g_call(fn, a0, a1, a2, 0, 0.0f); }
void fmc_g_2d_layer(uint32_t cam) { (void)g_call(0x088B2130u, cam, 0, 0, 0, 0.0f); }
void fmc_g_lamps(uint32_t upd) { (void)g_call(0x08846984u, upd, 0, 0, 0, 0.0f); }
void fmc_g_capture(uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3) { (void)g_call(0x088E80D8u, a0, a1, a2, a3, 0.0f); }
void fmc_g_label(uint32_t upd) { (void)g_call(0x088E79B8u, upd, 0, 0, 0, 0.0f); }
void fmc_g_render_state_reset(void) { (void)g_call(0x088DC25Cu, 0, 0, 0, 0, 0.0f); }
void fmc_g_scene_draw(uint32_t scene, uint32_t data) { (void)g_call(0x08880834u, scene, data, 0, 0, 0.0f); }

/* the generated originals of the three listeners (build.py renames them to native_reference_*) */
void native_reference_088141A8(void), native_reference_08881794(void), native_reference_0889EA24(void);
void fmc_g_listener(uint32_t addr, uint32_t self, uint32_t pair)
{
    const fmc_gsave s = g_enter();
    psp_cpu.r[4] = self; psp_cpu.r[5] = pair;
    if (addr == 0x088141A8u) native_reference_088141A8();
    else if (addr == 0x08881794u) native_reference_08881794();
    else native_reference_0889EA24();
    g_leave(s);
}

/* the listeners' guest-ABI entries (a guest dispatch of the handler lands here; the native bus calls the
 * plain C listeners of frame_close.inc directly, registered there) */
void fc_on_director(uint32_t self, uint32_t pair), fc_on_scene(uint32_t self, uint32_t pair), fc_on_sound(uint32_t self, uint32_t pair);
void psp_func_088141A8(void) { fc_on_director(psp_cpu.r[4], psp_cpu.r[5]); }
void psp_func_08881794(void) { fc_on_scene(psp_cpu.r[4], psp_cpu.r[5]); }
void psp_func_0889EA24(void) { fc_on_sound(psp_cpu.r[4], psp_cpu.r[5]); }
