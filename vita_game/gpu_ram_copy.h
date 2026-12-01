/* Claude 210: layout arithmetic of GE block transfers kept on the GPU
 * (gpu_ram_copy.inc). No Vita API: tests/gpu_ram_copy_test.c checks it.
 *
 * A transfer copies `rows` rows of `row_bytes` bytes from a render target to
 * guest RAM at `dst`, `pitch` bytes apart. The GPU keeps those bytes in a
 * "RAM image": one RGBA8 texel per 4 bytes, row r of the image = RAM row r. */
#ifndef SHO_GPU_RAM_COPY_H
#define SHO_GPU_RAM_COPY_H
#include <stdint.h>
typedef struct {uint32_t dst,pitch,row_bytes,rows;} sho_ram_image_layout;
/* Bytes the transfer wrote end before this address. */
static inline uint64_t sho_ram_image_end(const sho_ram_image_layout *l){
 return l->rows?(uint64_t)l->dst+(uint64_t)(l->rows-1)*l->pitch+l->row_bytes:l->dst;
}
/* Does [addr, addr+bytes) touch bytes the transfer wrote (row gaps excluded)? */
static inline int sho_ram_image_touches(const sho_ram_image_layout *l,uint32_t addr,uint32_t bytes){
 if(!bytes||!l->rows||(uint64_t)addr+bytes<=l->dst||addr>=sho_ram_image_end(l))return 0;
 if(l->pitch==l->row_bytes)return 1;
 /* first and last rows the range can reach; any of them hit within row_bytes */
 const uint64_t lo=addr>l->dst?addr-l->dst:0,hi=(uint64_t)addr+bytes-l->dst;   /* [lo,hi) relative */
 const uint64_t r0=lo/l->pitch,r1=(hi-1)/l->pitch;
 if(r1>r0)return 1;                                  /* spans a row start */
 const uint64_t c0=lo-r0*l->pitch,c1=hi-r0*l->pitch; /* same row */
 return c0<l->row_bytes&&c1>0;
}
/* A CLUT8 texture (one byte per texel, unswizzled) whose rows [r0,r1) all lie
 * in the image, starting at column 0 with the image's pitch: the image row of
 * texture row 0 in *first_row. */
static inline int sho_ram_image_holds_clut8(const sho_ram_image_layout *l,uint32_t addr,uint32_t stride,uint32_t width,unsigned r0,unsigned r1,unsigned *first_row){
 if(!l->rows||!l->pitch||addr<l->dst||stride!=l->pitch||width>l->row_bytes||r0>=r1)return 0;
 const uint32_t off=addr-l->dst;
 if(off%l->pitch)return 0;
 const uint32_t row=off/l->pitch;
 if((uint64_t)row+r1>l->rows)return 0;
 *first_row=row;return 1;
}
/* The source of a transfer inside a render target of byte pitch tp and
 * pixel size tb: starting byte offset `off` from the target's start, rows of
 * row_bytes. On success the first target pixel column/row. */
static inline int sho_ram_copy_source(uint32_t off,uint32_t tp,uint32_t tb,uint32_t target_w,uint32_t target_h,uint32_t src_pitch,uint32_t row_bytes,uint32_t rows,unsigned *col,unsigned *row){
 if(!tp||!tb||src_pitch!=tp||!rows||!row_bytes||row_bytes%4)return 0;
 const uint32_t r=off/tp,cb=off%tp;
 if(cb%tb||cb+row_bytes>tp||cb/tb+row_bytes/tb>target_w||(uint64_t)r+rows>target_h)return 0;
 *col=cb/tb;*row=r;return 1;
}
#endif
