/* Packed, owned RGBA image -> native linear surface. No blend or state edits. */
#ifndef SHO_NGU_IMAGE_H
#define SHO_NGU_IMAGE_H
#include <stdint.h>
#include <stddef.h>
static inline int sho_ngu_image_bounds(unsigned dw,unsigned dh,unsigned scale,
    unsigned x,unsigned y,unsigned w,unsigned h){
    return (scale==1||scale==2)&&w&&h&&x<=dw&&w<=dw-x&&y<=dh&&h<=dh-y;
}
static inline int sho_ngu_image_write(uint32_t *dst,unsigned pitch,unsigned dw,unsigned dh,
    unsigned scale,unsigned x,unsigned y,unsigned w,unsigned h,const void *pixels,unsigned bytes){
    if(!dst||!pixels||!sho_ngu_image_bounds(dw,dh,scale,x,y,w,h)||
       (uint64_t)pitch<(uint64_t)dw*scale||(uint64_t)bytes<(uint64_t)w*h*4)return 0;
    const uint32_t *src=pixels;
    for(unsigned row=0;row<h;row++)for(unsigned ry=0;ry<scale;ry++){
        uint32_t *d=dst+((size_t)(y+row)*scale+ry)*pitch+(size_t)x*scale;
        for(unsigned col=0;col<w;col++)for(unsigned rx=0;rx<scale;rx++)d[col*scale+rx]=src[(size_t)row*w+col];
    }
    return 1;
}
#endif
