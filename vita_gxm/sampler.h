#ifndef SHO_GXM_SAMPLER_H
#define SHO_GXM_SAMPLER_H
#include <psp2/gxm.h>
/* LINEAR_STRIDED shares the mag filter for both sampling scales. Its min
 * filter bits encode the stride; SetMinFilter rejects even POINT with
 * SCE_GXM_ERROR_UNSUPPORTED. Do not suppress errors from other setters. */
static inline int sho_gxm_sampler_configure(SceGxmTexture *texture,
                                           SceGxmTextureFilter filter) {
 int rc;
 if (sceGxmTextureGetType(texture) != SCE_GXM_TEXTURE_LINEAR_STRIDED) {
  rc = sceGxmTextureSetMinFilter(texture, filter);
  if (rc < 0) return rc;
 }
 rc = sceGxmTextureSetMagFilter(texture, filter);
 if (rc < 0) return rc;
 rc = sceGxmTextureSetUAddrMode(texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
 if (rc < 0) return rc;
 return sceGxmTextureSetVAddrMode(texture, SCE_GXM_TEXTURE_ADDR_CLAMP);
}
#endif
