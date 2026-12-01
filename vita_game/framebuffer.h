#ifndef SHO_LIVE_FRAMEBUFFER_H
#define SHO_LIVE_FRAMEBUFFER_H
#include <stdint.h>

/* The display can start inside a wider row: x=480 in stride 1024 is valid. */
static inline int sho_display_crop(uint32_t base,uint32_t address,unsigned stride,
                                   unsigned bpp,unsigned width,unsigned height,
                                   unsigned *x,unsigned *y){
 if(!stride||!bpp||address<base||(address-base)%bpp)return 0;
 uint32_t offset=(address-base)/bpp;
 unsigned cx=offset%stride,cy=offset/stride;
 if(cx>width||cy>height||width-cx<480||height-cy<272)return 0;
 *x=cx;*y=cy;return 1;
}
/* Claude 170: several targets can contain the displayed bytes (Origins:
 * 040D43C0 is row 0 of 040D4000 and row 232 of 04060000). The owner is the
 * candidate whose GPU copy holds newer rows there (dirty over the crop),
 * then the one where the display starts highest. Taking the last match
 * presented through 04060000: export 040D4000, full Finish, import back. */
static inline int sho_display_better(int have,int best_dirty,unsigned best_y,int dirty,unsigned y){
 if(!have)return 1;
 if(dirty!=best_dirty)return dirty>best_dirty;
 return y<best_y;
}
#endif
