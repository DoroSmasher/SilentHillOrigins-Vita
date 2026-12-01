/* Retire scene-owned bindings before releasing their programs/mapped storage.
 * Caller must first wait for all submitted GPU work. No draw is issued here. */
#ifndef SHO_GXM_BINDINGS_H
#define SHO_GXM_BINDINGS_H
#include <psp2/gxm.h>
static int sho_gxm_park_bindings(SceGxmContext *ctx,const SceGxmVertexProgram *vp,
 const SceGxmFragmentProgram *fp,const SceGxmTexture *white,const void *vertices){
 sceGxmSetVertexProgram(ctx,vp);sceGxmSetFragmentProgram(ctx,fp);
 int rc=sceGxmSetFragmentTexture(ctx,0,white);if(rc<0)return rc;
 rc=sceGxmSetFragmentTexture(ctx,1,white);if(rc<0)return rc;
 rc=sceGxmSetFragmentTexture(ctx,2,white);if(rc<0)return rc;
 rc=sceGxmSetVertexStream(ctx,0,vertices);if(rc<0)return rc;
 sceGxmSetRegionClip(ctx,SCE_GXM_REGION_CLIP_NONE,0,0,0,0);return 0;
}
#endif
