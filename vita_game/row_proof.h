#ifndef SHO_ROW_PROOF_H
#define SHO_ROW_PROOF_H
#include <stdint.h>
/* A proof concerns guest bytes AND dirty GPU owners. A new write to either
 * invalidates it. One interval keeps the hot query constant-time; disjoint
 * preparations replace it instead of accidentally proving their gap. */
typedef struct {
 uint64_t ram_serial,gpu_serial;
 unsigned first,last,valid;
} sho_row_proof;
static inline int sho_rows_proved(const sho_row_proof *p,uint64_t ram,
 uint64_t gpu,unsigned first,unsigned last){
 return p->valid&&p->ram_serial==ram&&p->gpu_serial==gpu&&
        first>=p->first&&last<=p->last;
}
static inline void sho_rows_prove(sho_row_proof *p,uint64_t ram,
 uint64_t gpu,unsigned first,unsigned last){
 if(first>=last)return;
 if(p->valid&&p->ram_serial==ram&&p->gpu_serial==gpu&&
    first<=p->last&&last>=p->first){
  if(first<p->first)p->first=first;
  if(last>p->last)p->last=last;
 }else *p=(sho_row_proof){ram,gpu,first,last,1};
}
static inline void sho_rows_prove_stable(sho_row_proof *p,uint64_t ram,
 uint64_t gpu,uint64_t end_ram,uint64_t end_gpu,unsigned first,unsigned last){
 if(ram==end_ram&&gpu==end_gpu)sho_rows_prove(p,ram,gpu,first,last);
 else p->valid=0;
}
/* A GPU write changes this owner's contents, not the RAM/other-owner inputs
 * already checked for it. Carry ONLY its current proof across one own-write
 * event. Other owners may carry a proof only for a disjoint byte envelope. */
static inline int sho_rows_own_write98(sho_row_proof *p,uint64_t ram,
 uint64_t before_gpu,uint64_t after_gpu){
 if(!p->valid||p->ram_serial!=ram||p->gpu_serial!=before_gpu||
    before_gpu==UINT64_MAX||after_gpu!=before_gpu+1)return 0;
 p->gpu_serial=after_gpu;return 1;
}
/* Conservative half-open envelope, including row padding between rows.
 * A gap can therefore reject a useful carry, but never certify an alias.
 * Reject malformed geometry and 32-bit guest address wrap before comparing. */
static inline int sho_rows_byte_envelope(uint32_t address,unsigned stride,
 unsigned bpp,unsigned x0,unsigned x1,unsigned y0,unsigned y1,
 uint64_t *first,uint64_t *last){
 if(!stride||(bpp!=2&&bpp!=4)||x0>=x1||x1>stride||y0>=y1)return 0;
 uint64_t pitch=(uint64_t)stride*bpp;
 /* Check before multiplying the possibly malformed row count. */
 if(pitch>UINT32_MAX||y1>UINT32_MAX/pitch)return 0;
 uint64_t lo=(uint64_t)address+(uint64_t)y0*pitch+(uint64_t)x0*bpp;
 uint64_t hi=(uint64_t)address+(uint64_t)(y1-1)*pitch+(uint64_t)x1*bpp;
 if(lo>=hi||hi>UINT64_C(0x100000000))return 0;
 *first=lo;*last=hi;return 1;
}
static inline int sho_rows_disjoint_write(sho_row_proof *p,uint64_t ram,
 uint64_t before_gpu,uint64_t after_gpu,uint32_t address,unsigned stride,
 unsigned width,unsigned bpp,uint64_t write_first,uint64_t write_last){
 if(!p->valid||p->ram_serial!=ram||p->gpu_serial!=before_gpu||
    write_first>=write_last)return 0;
 uint64_t first,last;
 if(!sho_rows_byte_envelope(address,stride,bpp,0,width,p->first,p->last,&first,&last))return 0;
 if(first<write_last&&write_first<last)return 0;
 return sho_rows_own_write98(p,ram,before_gpu,after_gpu);
}
#endif
