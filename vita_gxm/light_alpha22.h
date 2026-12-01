/* Exact GREATER comparison for a full 8-bit mask. Keep the rounded float
 * expression; floor(x)>integer_ref iff x>=integer_ref+1 for finite x>=0.
 * No alpha-test removal, no precision narrowing, no changed depth policy. */
#ifndef SHO_LIGHT_ALPHA22_H
#define SHO_LIGHT_ALPHA22_H
#include "capture.h"
#define SHO_S_STATIC_GREATER (1u<<26)
static inline int sho22_static_greater_supported(const sg_draw *d){
 return d->target!=SG_SHADOW&&d->light&&d->atest==6&&d->amask==255&&d->aref>=0&&d->aref<=255;
}
#endif
