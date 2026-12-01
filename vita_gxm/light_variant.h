/* Mode 3 uses the previous fast material, changing only light interpolation. */
#ifndef SHO_GXM_LIGHT_VARIANT_H
#define SHO_GXM_LIGHT_VARIANT_H
#include "capture.h"
enum { SHO_BASE_SHADER_COUNT=56, SHO_SHADER_COUNT=112 };
static unsigned sho_light_variant(const sg_draw *d,unsigned material_variant){
 return d->light&&d->target!=SG_SHADOW?material_variant+SHO_BASE_SHADER_COUNT:material_variant;
}
#endif
