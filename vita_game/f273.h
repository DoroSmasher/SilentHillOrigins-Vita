/* Claude 273 (D12 P4): the truck fog-mask scene at
 * 1x. Declarations needed before renderer.c's first scene; the code is
 * f273.inc (after derived_view.inc).
 *
 * The fog mask (target 04170000 8888/512, own depth 041C0000) is a depth
 * prepass plus ~1800 additive fog sprites, read back only as a texture by the
 * composite. Its scenes are drawn into a private 1x surface with a 1x depth;
 * the 2x target receives one bilinear upsample before anything else can
 * observe it. The 2x storage, its CPU paths and its formats stay as they were.
 * The 1x surface is the content of the target only while nothing else writes
 * the target's memory (scenes on any colour surface over it, CPU row imports,
 * transfers); otherwise only a scene that starts with a full clear may be
 * redirected again. */
#ifndef SHO_F273_H
#define SHO_F273_H
typedef struct {
 int made,active,pending,in_upsample,synced,ds_begun;
 target s;                       /* 1x colour surface, guest size */
 SceGxmDepthStencilSurface ds;   /* its 1x depth/stencil */
 void *depth,*stencil;float *quad;
 target *t;                      /* the 2x target it stands for */
 uint64_t scenes,upsamples,stale,declined[6];
} f273_state;
static f273_state f273;
#ifndef SHO_F273_ENABLED
#define SHO_F273_ENABLED 1
#endif
static int f273_enabled=SHO_F273_ENABLED;
static int f273_begin_scene(SceGxmContext *c,unsigned flags,const SceGxmRenderTarget *rt,const SceGxmValidRegion *vr,
 SceGxmSyncObject *vs,SceGxmSyncObject *fs,const SceGxmColorSurface *cs,const SceGxmDepthStencilSurface *ds);
#define sceGxmBeginScene(...) f273_begin_scene(__VA_ARGS__)
static void f273_flush(void);
static int f273_admit(target *t);
static void f273_begin(target *t,int needs_ds);
static int f273_overlaps(const void *base,unsigned bytes);
static void f273_note_write(const void *base,unsigned bytes);
#endif
