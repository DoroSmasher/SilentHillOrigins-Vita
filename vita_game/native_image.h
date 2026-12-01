#ifndef SHO_NATIVE_IMAGE_H
#define SHO_NATIVE_IMAGE_H
#include <stddef.h>
#include <stdint.h>
enum {NATIVE_IMAGE_RGBA8,NATIVE_IMAGE_RGB565,NATIVE_IMAGE_RGBA5551,NATIVE_IMAGE_RGBA4444,NATIVE_IMAGE_INDEX4,NATIVE_IMAGE_INDEX8};
typedef struct {
 const void *bytes;size_t byte_count;
 unsigned width,height,row_bytes,format,swizzled;
 const uint32_t *palette;unsigned palette_count;
} native_image_source;
/* Asset loader only. A bounded, immutable file/raster span is converted once
   per resource revision; draw uses the resulting native RGBA texture. */
int native_image_decode(const native_image_source *,uint32_t *,size_t pixel_capacity);
#endif
