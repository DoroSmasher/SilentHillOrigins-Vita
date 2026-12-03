/* What the driver core (vita_game/vrw/) needs from a platform. One implementation per platform:
 * vita_game/vrw_gxm/ for the Vita. The core includes this header and vrw_job.h only; it never
 * sees a platform header, type, value or call (check_vrw_pure.py enforces it). Nothing here
 * touches the game, its memory, the PSP's GE or MIPS state.
 *
 * Every allocation a backend makes is logged and counted by the backend; a failure is returned,
 * never hidden behind a fallback. */
#ifndef VRW_BACKEND_H
#define VRW_BACKEND_H
#include <stdint.h>
#include "vrw_job.h"

/* ---- time ---- */
uint64_t vrwb_time_us(void);          /* a monotonic clock, microseconds */
void vrwb_sleep_us(uint32_t us);      /* give the CPU away for about `us` */
/* vrw171: the driver queue's recorder (vrw_mesh.c): a thread on CPU1 + CPU2 running body() (1 = started); a semaphore of
 * limit 1 it waits on and the game thread signals; the calling thread's stack bounds (1 = known) */
int vrwb_worker_start(const char *name, void (*body)(void));
void vrwb_worker_wake(void);
void vrwb_worker_wait(void);
int vrwb_thread_stack(uintptr_t *lo, uintptr_t *hi);
int vrwb_backend_thread(void);   /* 1 = the caller is one of the backend's own threads (render, present, the recorder) */

/* ---- memory the GPU reads ----
 * VRWB_MEM_GPU_READ: the GPU reads it, the CPU writes it (vertices, indices, uniforms).
 * VRWB_MEM_GPU_RW: the GPU reads and writes it.
 * VRWB_MEM_FAST: prefer memory local to the GPU (the Vita's CDRAM); the backend may refuse
 * rather than fall back (returns 0, logged).
 * VRWB_MEM_UNCACHED (with VRWB_MEM_GPU_RW, not FAST): the CPU reads what the GPU wrote without
 * its cache (glare: the visibility counters, vrw_job.h). */
enum { VRWB_MEM_GPU_READ = 1u, VRWB_MEM_GPU_RW = 2u, VRWB_MEM_FAST = 4u, VRWB_MEM_UNCACHED = 8u };
typedef struct { uint8_t *base; uint32_t bytes; intptr_t handle; } vrwb_mem;
/* 1 = done (`base` CPU-writable, `bytes` may be rounded up), 0 = refused (m untouched but base NULL) */
int vrwb_mem_alloc(vrwb_mem *m, const char *name, uint32_t bytes, unsigned flags);
void vrwb_mem_free(vrwb_mem *m);
/* 0.2.1 (diagnostic, tour points): end = 0 snapshots, end = 1 writes one line per consumer to the open file (a FILE *) */
void vrwb_mem_point(void *file, int end, const char *row);

/* ---- textures ----
 * The core keeps the texels and palette (in memory from vrwb_mem_alloc) and describes them;
 * the backend makes its sampling descriptor. Formats are the driver's own. */
enum { VRW_TEX_RGBA8888, VRW_TEX_RGBA5551, VRW_TEX_RGB565, VRW_TEX_RGBA4444, VRW_TEX_RGB888,
       VRW_TEX_P4, VRW_TEX_P8,
       VRW_TEX_P8_SWZ };   /* vrw103: P8 already in the backend's tiled order (square 2^n; vrw_fx_image_p8) */
typedef struct {
    const void *texels;        /* row-major, `stride` bytes a row (P4: two texels a byte, low nibble first) */
    const void *palette;       /* P4 / P8: 16 / 256 RGBA8888 entries, else NULL */
    uint32_t w, h, stride;
    uint8_t format;            /* VRW_TEX_* */
} vrwb_image;
/* 1 = `out` describes the image, 0 = the backend cannot sample it (counted by the caller) */
int vrwb_texture_init(vrwb_texdesc *out, const vrwb_image *img);
/* a texture the backend samples faster from its own layout (the Vita: 32-bit swizzled for 2^n
 * sides): the bytes of that copy, 0 = none wanted. The core allocates them (its pool), then
 * vrwb_texture_copy writes the copy and points `out` at it (1 = done, 0 = keep the plain one). */
uint32_t vrwb_texture_copy_bytes(const vrwb_image *img);
int vrwb_texture_copy(void *dst, const vrwb_image *img, vrwb_texdesc *out);
/* sampling state of a draw's texture: VRW_FILTER_*, VRW_ADDR_* per axis. Returns the axes the
 * backend's sampler cannot repeat (bit 0 u, bit 1 v): the draw repeats them in its program
 * (vrw_cmd.wrap). `lost` counts what neither could keep (mirror, border). */
unsigned vrwb_texture_sampler(vrwb_texdesc *t, unsigned filter, unsigned addr_u, unsigned addr_v, unsigned *lost);
/* the rectangle x, y, w x h of effect target k (vrw_job.h; the core's number) as a texture: 1 =
 * `out` describes it, 0 = the target is not made yet (it is made when a pass first draws into it) */
int vrwb_fx_target_view(unsigned k, uint32_t x, uint32_t y, uint32_t w, uint32_t h, vrwb_texdesc *out);
/* for the log: the size of a described texture and whether it is paletted */
void vrwb_texture_info(const vrwb_texdesc *t, uint32_t *w, uint32_t *h, int *paletted);

/* ---- frames ----
 * vrwb_present: hand vrw_current_job to the backend's render thread and return at once; the
 * game computes the next frame meanwhile. vrwb_present_wait: wait until that frame is issued
 * and put it on the screen (nothing to do when none is pending). */
void vrwb_present(void);
void vrwb_present_wait(void);
/* vrw185 (split, the builder hands frames over): vrwb_present in two halves. vrwb_show_side: the game thread only, at its
 * show: vrwb_present_wait and the game's input. vrwb_publish: any thread, vrw_current_job to the render thread, only when
 * vrwb_shown (1: the frame published before was put on the screen by a show side) */
void vrwb_show_side(void);
void vrwb_publish(void);
int vrwb_shown(void);
/* the backend's own counters, once in a while (vrw_frame.c's report) */
void vrwb_report(void);
/* vrw134 (diagnostic): the render worker's window since the last take: its time per frame (frames whose scenes
 * were timed apart), and on timed frames (every 60th) each scene from an idle GPU to its end, its draw submission
 * (cpu) included and given apart; by kind (0 the picture, 1 the screen, 2 a target) and by target */
#define VRWB_POINT_T 18u
typedef struct { uint64_t frames, task_us, tframes, ttask_us, n[3], us[3], cpu_us[3], tn[VRWB_POINT_T], tus[VRWB_POINT_T], tcpu[VRWB_POINT_T];
                 uint16_t tw[VRWB_POINT_T], th[VRWB_POINT_T]; } vrwb_point;
/* the core asks through the frame's job (vrw_job.h point_req / point_zone): 1 = clear, 2 = print VRW POINTGPU and clear */
/* ---- pictures (screen images, movie frames) ----
 * a JPEG decoder: the size of a JPEG file; its pixels as RGBA, 4 bytes a pixel, NULL on
 * failure, freed with vrwb_jpeg_free */
int vrwb_jpeg_size(const uint8_t *file, uint32_t bytes, int *w, int *h);
uint8_t *vrwb_jpeg_decode(const uint8_t *file, uint32_t bytes, int *w, int *h);
void vrwb_jpeg_free(uint8_t *pixels);
#endif
