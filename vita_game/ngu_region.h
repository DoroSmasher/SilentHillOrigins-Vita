/* Native fog target: conservative frame-wide scissor union.  No game or
 * render state changes.  Unexpected record types or alias layouts disable
 * the optimisation for the entire frame. */
#ifndef SHO_NGU_REGION_H
#define SHO_NGU_REGION_H
#include <stdint.h>
#include "ngu.h"
#include "region197.h"

static inline uint32_t sho_ngu_region_vram(uint32_t a){
 a&=0x0fffffffu;
 return a<0x00200000u||(a&0x0f000000u)==0x04000000u?0x04000000u|(a&0x001fffffu):a;
}
static inline int sho_ngu_region_fog(const ngu_record *records,unsigned n,
 uint32_t target,unsigned stride,unsigned psm,unsigned width,unsigned height,unsigned scale,
 unsigned *xmax,unsigned *ymax){
 if(!records||!n||sho_ngu_region_vram(target)!=0x04170000u||stride!=512||psm!=3||!width||!height||!scale)return 0;
 uint64_t xe=0,ye=0;unsigned matched=0;
 for(unsigned i=0;i<n;i++){
  const ngu_record *r=records+i;
  /* CopyImage creates a synthetic draw with its own no-scissor view; its
     destination can be any alias, so do not limit any target in that frame. */
  if(r->kind==NGU_REC_COPY||r->kind==NGU_REC_CALL)return 0;
  if(r->kind==NGU_REC_LIGHT||r->kind==NGU_REC_PTX||r->kind==NGU_REC_PROBE)continue;   /* g2: probes write nothing */   /* s1b: particles draw into the main scene */
  /* f1d2: an F1 sector marker (NATIVE prim 1) draws with its record's raster and scissor
     (ngx_f1_draw -> ngx_raster_state) like a draw; f1d1 let it end the plan for the whole
     frame (DH_1_Room: fog target drawn full 5.5 times a frame with F1 on, 0 with it off) */
  if(r->kind!=NGU_REC_DRAW&&r->kind!=NGU_REC_CLEAR&&!(r->kind==NGU_REC_NATIVE&&r->prim==1))return 0;
  const ngu_raster *ra=r->blk[NGU_BLK_RASTER];const ngu_view *v=r->blk[NGU_BLK_VIEW];
  if(!ra||!v)return 0;
  if(sho_ngu_region_vram(ra->fbp)!=0x04170000u)continue;
  if(ra->fbw!=stride||(unsigned)ra->psm!=psm)return 0;
  int x0=v->scissor[0],y0=v->scissor[1],x1=v->scissor[2],y1=v->scissor[3];
  /* Invalid scissor falls back to a full draw in ngx_pixel_state/ngx_clear. */
  if(x1<x0||y1<y0||x1<0||y1<0)return 0;
  uint64_t x=(uint64_t)(unsigned)x1+1u,y=(uint64_t)(unsigned)y1+1u;
  if(x>xe)xe=x;if(y>ye)ye=y;matched++;
 }
 return matched&&sho_region197_extent(width,height,xe*scale,ye*scale,xmax,ymax);
}
#endif
