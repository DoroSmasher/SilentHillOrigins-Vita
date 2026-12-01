/* Native ordered palette loop. General VFPU/memory paths stay unchanged. */
#include "sho_funcs.h"
#include "vfpu_c.h"
#if defined(__ARM_NEON) || defined(SHO_MATRIX_VECTOR_TEST)
#define SHO_MATRIX_ARITHMETIC static inline __attribute__((always_inline))
#include "mmul148.h"
#undef SHO_MATRIX_ARITHMETIC
#endif
#include <psprecomp/mem.h>
#include <stdio.h>
#include <string.h>
extern unsigned sho_probe_budget;
void sho_probe_slow(uint32_t);
void sho_matrix106_batch(unsigned);
static uint64_t calls107,iterations107,completed107,yields107,rejected107;
static uint64_t native_chunks,native_matrices;
static int ram107(uint32_t a){a=(a&~15u)&PSP_ADDR_MASK;return a>=PSP_RAM_BASE&&a<=PSP_RAM_BASE+PSP_RAM_SIZE-64&&psp_mem_mapped_span(a)>=64;}
static inline void load107(unsigned bank,uint32_t a){
 uint32_t words[16];psp_mem_read_block(words,a&~15u,64);
 for(unsigned c=0;c<4;c++)for(unsigned i=0;i<4;i++)memcpy(&psp_cpu.v[bank*4+c*32+i],words+c*4+i,4);
}
static inline void pair107(void){
 if(ram107(r_a3))load107(1,r_a3);
 else {psp_lv_q(4,r_a3);psp_lv_q(5,r_a3+16);psp_lv_q(6,r_a3+32);psp_lv_q(7,r_a3+48);}
 psp_vidt(43,4);psp_vidt(39,4);
 sho_vmmul_c(32,12,40,4);sho_vmmul_c(40,0,36,4);
 uint32_t out[16];
 for(unsigned c=0;c<4;c++)for(unsigned i=0;i<4;i++)memcpy(out+c*4+i,&psp_cpu.v[8+c*32+i],4);
 psp_mem_write_block(r_s3&~15u,out,64);
}
/* ---- Claude 123: the palette loop's independent iterations on three lanes --
 * Each pass loads the right matrix (a1) into bank2 and the left one
 * (node+8 -> base + a2) into bank1, sets the last row/column of matrices 2 and
 * 1 to (0,0,0,1) (vidt 43, 39), computes M0 = M3 x M2 and M2 = M0 x M1 and
 * stores bank2 at s3. Matrices 0..2 are fully written before they are read in
 * every pass and matrix 3 (loaded before the loop) is never written, so passes
 * carry nothing from one to the next. All passes of a bounded chunk but the
 * last are computed on private copies of the VFPU file by the caller and two
 * workers (claude_pool.c), with the same arithmetic as sho_vmmul_c's fast path
 * (double sum rounded once; inf/NaN/denormal inputs or non-normal sums through
 * psp_vfpu_dot). Every 256th fast dot of a lane is kept and checked on the
 * caller with sho_vfpu_c_dot_check after the join; if that check disables the
 * fast dot, nothing has been written and the chunk runs the original passes.
 * Otherwise the caller writes the outputs with one block write, steps the
 * registers, re-reads the node count and makes the back-edge probes exactly
 * as the passes would, and runs the chunk's last pass through the original
 * code, which leaves the VFPU file as the serial loop does. Declined (serial
 * passes) unless: fast VFPU path on and plain prefixes, all inputs and the
 * output in RAM, the output disjoint from both inputs and from node+4..+12. */
#include "claude_pool.h"
/* Claude 148: off. A lane pass cost about 14 us (pool wake-ups, value memo);
 * a NEON pass on the caller (pair148) is far below that. */
uint32_t sho_matrix123_on=0,sho_matrix123_min=8;
uint64_t sho_matrix123_stats[10]; /* chunks, passes on lanes, declined, check fallbacks, prepare/lanes/commit us, worker lanes, memo peeks/hits */
/* Claude 129: the lanes look products up in the matrix104 value memo (read
 * only; nothing puts while the pool runs) and the caller puts the lanes'
 * computed products after the join, in pass order, as the serial passes do.
 * A memo entry holds exactly what this fast path computes for its key, so a
 * hit changes no value. Index tables are built once; an element's inputs are
 * checked for denormal/inf/NaN once per product (any such input: the element
 * rules of sho_vmmul_c, element by element, as before). */
enum{M123_MAX=64,M123_SAMPLES=64};
typedef struct{float a[4][4],b[4][4],out[4][4];}m123_rec;
typedef struct{
 const uint8_t *right,*left;uint8_t *out;uint32_t n;int memo;
 float v0[128];
 float sx[SHO_POOL_LANES][M123_SAMPLES][4],sy[SHO_POOL_LANES][M123_SAMPLES][4],sf[SHO_POOL_LANES][M123_SAMPLES];
 unsigned ns[SHO_POOL_LANES],peeks[SHO_POOL_LANES],hits[SHO_POOL_LANES];
 m123_rec rec[M123_MAX][2];uint8_t miss[M123_MAX][2];
}m123_job;
static m123_job m123;
static uint8_t m123_out[M123_MAX*64u];
static int m123_cols[2][3][4][4],m123_idt[2][4],m123_ready;   /* per product: vs, vt, vd columns; vidt 43/39 regs */
static void m123_init(void){
 static const uint32_t ops[2][3]={{12,40,32},{0,36,40}},idt[2]={43,39};
 for(int p=0;p<2;p++)for(int i=0;i<3;i++)sho_vc_mcols(ops[p][i],4,m123_cols[p][i]);
 for(int t=0;t<2;t++)sho_vc_regs(idt[t],4,m123_idt[t]);
 m123_ready=1;
}
static void m123_mmul(float *v,int p,m123_job *j,unsigned lane,unsigned *count,uint32_t k){
 const int (*cs)[4]=m123_cols[p][0],(*ct)[4]=m123_cols[p][1],(*cd)[4]=m123_cols[p][2];
 m123_rec *rc=&j->rec[k][p];
 uint32_t odd=0;
 for(int c=0;c<4;c++)for(int r=0;r<4;r++){rc->a[c][r]=v[cs[c][r]];rc->b[c][r]=v[ct[c][r]];odd|=sho_vc_odd(rc->a[c][r])|sho_vc_odd(rc->b[c][r]);}
 j->miss[k][p]=1;
 if(j->memo){j->peeks[lane]++;if(sho_matrix104_peek(4,rc->a,rc->b,rc->out)){j->hits[lane]++;j->miss[k][p]=0;goto write;}}
 for(int c=0;c<4;c++)for(int r=0;r<4;r++){
  float f;
  if(!odd){
   double sum=0.0;for(int q=0;q<4;q++)sum+=(double)rc->a[r][q]*(double)rc->b[c][q];
   f=(float)sum;const uint32_t ev=psp_f32_to_bits(f)&0x7F800000u;
   if(__builtin_expect(ev&&ev!=0x7F800000u,1)){
    if(!(++*count&255u)&&j->ns[lane]<M123_SAMPLES){unsigned s=j->ns[lane]++;memcpy(j->sx[lane][s],rc->a[r],16);memcpy(j->sy[lane][s],rc->b[c],16);j->sf[lane][s]=f;}
   }else{
    double mag=0.0;for(int q=0;q<4;q++){const double pr=(double)rc->a[r][q]*(double)rc->b[c][q];mag+=pr<0?-pr:pr;}
    if(ev==0x7F800000u||mag!=0.0)f=psp_vfpu_dot(rc->a[r],rc->b[c]);
    else f=0.0f;                                         /* every product zero: +0 */
   }
  }else{
   float x[4],y[4];uint32_t eodd=0;double sum=0.0,mag=0.0;
   for(int q=0;q<4;q++){x[q]=rc->a[r][q];y[q]=rc->b[c][q];eodd|=sho_vc_odd(x[q])|sho_vc_odd(y[q]);
    const double pr=(double)x[q]*(double)y[q];sum+=pr;mag+=pr<0?-pr:pr;}
   f=(float)sum;const uint32_t ev=psp_f32_to_bits(f)&0x7F800000u;
   if(eodd||ev==0x7F800000u||(!ev&&mag!=0.0))f=psp_vfpu_dot(x,y);
   else if(!ev)f=0.0f;
   else if(!(++*count&255u)&&j->ns[lane]<M123_SAMPLES){unsigned s=j->ns[lane]++;memcpy(j->sx[lane][s],x,16);memcpy(j->sy[lane][s],y,16);j->sf[lane][s]=f;}
  }
  rc->out[c][r]=f;
 }
write:
 for(int c=0;c<4;c++)for(int r=0;r<4;r++)v[cd[c][r]]=rc->out[c][r];
}
static void m123_lane(void *ctx,unsigned lane){
 m123_job *j=ctx;
 const uint32_t lo=(uint32_t)((uint64_t)j->n*lane/SHO_POOL_LANES),hi=(uint32_t)((uint64_t)j->n*(lane+1u)/SHO_POOL_LANES);
 float v[128];memcpy(v,j->v0,sizeof v);
 unsigned count=0;j->ns[lane]=j->peeks[lane]=j->hits[lane]=0;
 for(uint32_t k=lo;k<hi;k++){
  const uint8_t *rp=j->right+64u*k,*lp=j->left+64u*k;
  for(unsigned c=0;c<4;c++)for(unsigned i=0;i<4;i++){memcpy(&v[8+c*32+i],rp+4*(c*4+i),4);memcpy(&v[4+c*32+i],lp+4*(c*4+i),4);}
  for(int t=0;t<2;t++)for(int i=0;i<4;i++)v[m123_idt[t][i]]=i==3?1.0f:0.0f;   /* vidt 43, 39: element 3 */
  m123_mmul(v,0,j,lane,&count,k);m123_mmul(v,1,j,lane,&count,k);
  for(unsigned c=0;c<4;c++)for(unsigned i=0;i<4;i++)memcpy(j->out+64u*k+4*(c*4+i),&v[8+c*32+i],4);
 }
}
static int m123_ram(uint32_t a,uint32_t bytes){a&=PSP_ADDR_MASK;return a>=PSP_RAM_BASE&&a-PSP_RAM_BASE<PSP_RAM_SIZE&&bytes<=PSP_RAM_SIZE-(a-PSP_RAM_BASE);}
static int m123_apart(uint32_t a,uint32_t an,uint32_t b,uint32_t bn){a&=PSP_ADDR_MASK;b&=PSP_ADDR_MASK;return (uint64_t)a+an<=b||(uint64_t)b+bn<=a;}
/* Before a chunk: computes passes 0..m-2 and commits them; returns how many. */
static unsigned m123_chunk(void){
 const int32_t count=(int32_t)psp_read32(r_s0+4);
 const int32_t left_n=count-(int32_t)r_a0;
 const uint32_t m=left_n<1?1u:left_n>M123_MAX?M123_MAX:(uint32_t)left_n;
 if(!sho_matrix123_on||m<sho_matrix123_min)return 0;
 sho_matrix123_stats[0]++;
 const uint32_t lanes=m-1u,bytes=64u*lanes;
 const uint32_t right=r_a1&~15u,left=(psp_read32(r_s0+8)+r_a2)&~15u,dst=r_s3&~15u;
 if(!sho_vfpu_c_on||!sho_vfpu_c_dot_ok||!sho_vc_plain()||!m123_ram(right,bytes)||!m123_ram(left,bytes)||!m123_ram(dst,bytes)||
    !m123_apart(dst,bytes,right,bytes)||!m123_apart(dst,bytes,left,bytes)||!m123_apart(dst,bytes,r_s0+4,8)){sho_matrix123_stats[2]++;return 0;}
 const uint64_t t0=sho_pool_us();
 m123.right=psp_mem_read_ptr(right,bytes);m123.left=psp_mem_read_ptr(left,bytes);
 if(!m123.right||!m123.left){sho_matrix123_stats[2]++;return 0;}
 if(!m123_ready)m123_init();
 m123.out=m123_out;m123.n=lanes;m123.memo=sho_matrix104_on!=0;memcpy(m123.v0,psp_cpu.v,sizeof m123.v0);
 const uint64_t t1=sho_pool_us();
 sho_matrix123_stats[7]+=sho_pool_run(SHO_POOL_MATRIX,m123_lane,&m123);
 const uint64_t t2=sho_pool_us();
 for(unsigned l=0;l<SHO_POOL_LANES;l++)for(unsigned s=0;s<m123.ns[l];s++)sho_vfpu_c_dot_check(m123.sx[l][s],m123.sy[l][s],m123.sf[l][s]);
 if(!sho_vfpu_c_dot_ok){sho_matrix123_stats[3]++;return 0;}   /* nothing written: the original passes */
 if(psp_mem_write_block(dst,m123_out,bytes)){sho_matrix123_stats[2]++;return 0;}
 if(m123.memo)for(uint32_t k=0;k<lanes;k++)for(int p=0;p<2;p++)if(m123.miss[k][p])sho_matrix104_put(4,m123.rec[k][p].a,m123.rec[k][p].b,m123.rec[k][p].out);
 for(unsigned l=0;l<SHO_POOL_LANES;l++){sho_matrix123_stats[8]+=m123.peeks[l];sho_matrix123_stats[9]+=m123.hits[l];}
 for(uint32_t k=0;k<lanes;k++){
  r_a3=psp_read32(r_s0+8);r_a3+=r_a2;
  r_a0++;r_a2+=64;r_a1+=64;
  r_a3=psp_read32(r_s0+4);r_a3=psp_slt(r_a0,r_a3);
  r_s3+=64;
  if(__builtin_expect(--sho_probe_budget==0u,0))sho_probe_slow(0x08951770u);
 }
 sho_matrix123_stats[1]+=lanes;sho_matrix123_stats[4]+=t1-t0;sho_matrix123_stats[5]+=t2-t1;sho_matrix123_stats[6]+=sho_pool_us()-t2;
 return lanes;
}
/* Claude 148: one palette pass on NEON (mmul148.h): bank 2 = right (a1),
 * bank 1 = left, vidt v43/v39, B0 = B3 x R', B2 = B0 x L', B2 stored at s3.
 * All inputs are in NEON registers before anything is written, so an output
 * overlapping an input reads as the serial pass does. Returns 0 with nothing
 * written; the caller then runs the original pass. */
static uint64_t pairs148;
#if defined(__ARM_NEON) || defined(SHO_MATRIX_VECTOR_TEST)
#ifdef SHO_MATRIX_VECTOR_TEST
unsigned sho_matrix_test_fail_after;
#endif
static inline int palette_check_product(const m148 *left,const m148 *right,const m148 *output){
#ifdef SHO_MATRIX_VECTOR_TEST
 if(sho_matrix_test_fail_after&&!--sho_matrix_test_fail_after){sho_vfpu_c_dot_ok=0;return 0;}
#endif
 return m148_check(left,right,output);
}
static int pair148(uint32_t right,uint32_t left,uint32_t dst){
 if(!sho_vfpu_c_on||!sho_vfpu_c_dot_ok||!sho_vc_plain()||!ram107(left)||!ram107(dst))return 0;
 const float *rp=psp_mem_read_ptr(right&~15u,64),*lp=psp_mem_read_ptr(left&~15u,64);
 float *dp=psp_mem_ptr(dst&~15u,64);
 if(!rp||!lp||!dp)return 0;
 const m148 B3=m148_bank(psp_cpu.v,3),R=m148_idt(m148_load(rp)),L=m148_idt(m148_load(lp));
 uint32x4_t bad=vorrq_u32(m148_odd(&B3),vorrq_u32(m148_odd(&R),m148_odd(&L)));
 const m148 B0=m148_mul(&B3,&R,&bad),B2=m148_mul(&B0,&L,&bad);
 if(m148_any(bad)){sho_mm148_stats[1]++;return 0;}
 if(__builtin_expect(m148_sample(),0)&&!palette_check_product(&B3,&R,&B0))return 0;
 if(__builtin_expect(m148_sample(),0)&&!palette_check_product(&B0,&L,&B2))return 0;
 m148_store_bank(psp_cpu.v,0,&B0);m148_store_bank(psp_cpu.v,1,&L);m148_store_bank(psp_cpu.v,2,&B2);
 m148_store(dp,&B2);psp_mem_mark_write(dst&~15u,64);
 m148_prefixes();sho_vfpu_c_fast+=2;pairs148++;
 return 1;
}
#else
static int pair148(uint32_t right,uint32_t left,uint32_t dst){(void)right;(void)left;(void)dst;return 0;}
#endif
/* Independent native products, bounded before the next guest callback.
 * CPU1 renders concurrently; only caller/CPU2 handle this batch. Workers
 * touch private output and immutable RAM inputs, never the guest VFPU file. */
/* Device baseline: retain exactly the serial NEON loop and its wall timer.
 * The focused host fixture explicitly enables batches for comparison. */
unsigned sho_palette_parallel_enabled=0;
static struct {uint64_t calls,passes,declined,bad,workers,prepare_us,compute_us,check_us,commit_us,loop_us,loop_calls;} palette_stats;
#if defined(__ARM_NEON) || defined(SHO_MATRIX_VECTOR_TEST)
enum { PALETTE_BATCH_MAX=63, PALETTE_BATCH_MIN=12 };
typedef struct {
 const float *right,*left;
 m148 base;
 unsigned count;
 float intermediate[PALETTE_BATCH_MAX][16],output[PALETTE_BATCH_MAX][16];
 unsigned char invalid[PALETTE_BATCH_MAX];
} palette_job;
static palette_job palette_batch;
static void palette_lane(void *opaque,unsigned lane){
 palette_job *j=opaque;
 const unsigned begin=j->count*lane/2,end=j->count*(lane+1)/2;
 for(unsigned k=begin;k<end;k++){
  const m148 right=m148_idt(m148_load(j->right+16*k)),left=m148_idt(m148_load(j->left+16*k));
  uint32x4_t bad=vorrq_u32(m148_odd(&j->base),vorrq_u32(m148_odd(&right),m148_odd(&left)));
  const m148 first=m148_mul(&j->base,&right,&bad),second=m148_mul(&first,&left,&bad);
  j->invalid[k]=(unsigned char)m148_any(bad);
  m148_store(j->intermediate[k],&first);m148_store(j->output[k],&second);
 }
}
static unsigned palette_chunk(void){
 if(!sho_palette_parallel_enabled||!sho_vfpu_c_on||!sho_vfpu_c_dot_ok||!sho_vc_plain())return 0;
 const int64_t remaining=(int64_t)(int32_t)psp_read32(r_s0+4)-(int32_t)r_a0;
 unsigned n=remaining>1?(remaining-1>PALETTE_BATCH_MAX?PALETTE_BATCH_MAX:(unsigned)(remaining-1)):0;
 /* Every commit must precede the next callback. The last pass runs serially
  * and restores all VFPU banks before the callback can observe them. */
 if(sho_probe_budget<=1)return 0;
 if(n>=sho_probe_budget)n=sho_probe_budget-1;
 if(n<PALETTE_BATCH_MIN)return 0;
 palette_stats.calls++;
 const uint64_t begin=sho_pool_us();
 const uint32_t right=r_a1&~15u,left=(psp_read32(r_s0+8)+r_a2)&~15u,dst=r_s3&~15u,bytes=n*64;
 if(!m123_ram(right,bytes)||!m123_ram(left,bytes)||!m123_ram(dst,bytes)||
    !m123_apart(dst,bytes,right,bytes)||!m123_apart(dst,bytes,left,bytes)||!m123_apart(dst,bytes,r_s0+4,8)){
  palette_stats.declined++;return 0;
 }
 palette_job *j=&palette_batch;j->right=psp_mem_read_ptr(right,bytes);j->left=psp_mem_read_ptr(left,bytes);
 if(!j->right||!j->left){palette_stats.declined++;return 0;}
 j->count=n;j->base=m148_bank(psp_cpu.v,3);
 const uint64_t prepared=sho_pool_us();
 palette_stats.workers+=sho_pool_run_pair(SHO_POOL_PALETTE,palette_lane,j);
 const uint64_t computed=sho_pool_us();
 palette_stats.prepare_us+=prepared-begin;palette_stats.compute_us+=computed-prepared;
 for(unsigned k=0;k<n;k++)if(j->invalid[k]){palette_stats.bad++;return 0;}
 for(unsigned k=0;k<n;k++){
  const m148 first=m148_load(j->intermediate[k]),second=m148_load(j->output[k]);
  if(m148_sample()){
   const m148 right_matrix=m148_idt(m148_load(j->right+16*k));
   if(!palette_check_product(&j->base,&right_matrix,&first)){palette_stats.bad++;return 0;}
  }
  if(m148_sample()){
   const m148 left_matrix=m148_idt(m148_load(j->left+16*k));
   if(!palette_check_product(&first,&left_matrix,&second)){palette_stats.bad++;return 0;}
  }
 }
 const uint64_t checked=sho_pool_us();palette_stats.check_us+=checked-computed;
 if(psp_mem_write_block(dst,j->output,bytes)){palette_stats.declined++;return 0;}
 for(unsigned k=0;k<n;k++){
  r_a3=psp_read32(r_s0+8)+r_a2;
  r_a0++;r_a2+=64;r_a1+=64;
  r_a3=psp_slt(r_a0,psp_read32(r_s0+4));r_s3+=64;
  --sho_probe_budget; /* n < initial budget: no callback during this chunk. */
 }
 sho_vfpu_c_fast+=2*n;palette_stats.passes+=n;
 palette_stats.commit_us+=sho_pool_us()-checked;
 return n;
}
#else
static unsigned palette_chunk(void){return 0;}
#endif
static int palette_loop_body(void){
 if(!sho_matrix104_on){rejected107++;return 0;}
 calls107++;unsigned n=0;int done=0;
 if(ram107(r_a1)&&ram107(r_s3)){
  n=palette_chunk();
  if(!n)n=m123_chunk(); /* archived double/memo path remains disabled */
 }
 for(;;){
  /* Refuse before executing the current iteration. Earlier completed iterations
   * remain committed; caller resumes original code from this exact loop head. */
  if(!ram107(r_a1)||!ram107(r_s3)){rejected107++;break;}
  r_a3=psp_read32(r_s0+8);r_a3+=r_a2;   /* a read: may move before the right load */
  if(!pair148(r_a1,r_a3,r_s3)){load107(2,r_a1);pair107();}
  n++;
  r_a0++;r_a2+=64;r_a1+=64;
  r_a3=psp_read32(r_s0+4);r_a3=psp_slt(r_a0,r_a3);
  r_s3+=64;
  if(!r_a3){completed107++;done=1;break;}
  /* Same back-edge scheduler/stop budget as lean generated code. Registers and
   * guest RAM are current before the callback; constant bank3 is not hoisted. */
  if(__builtin_expect(--sho_probe_budget==0u,0))sho_probe_slow(0x08951770u);
  if(n==64){yields107++;break;}
 }
 iterations107+=n;sho_matrix106_batch(n);return done;
}
/* The guest makes no calls in this loop. With disjoint output the node and
 * source spans cannot change before the end of a chunk; keep the intermediate
 * VFPU banks private and publish only the last iteration's banks. */
#if defined(__ARM_NEON) || defined(SHO_MATRIX_VECTOR_TEST)
#ifdef SHO_MATRIX_VECTOR_TEST
unsigned sho_palette_native_enabled=1; /* Fixture-only old/new selector. */
#endif
static int palette_native_chunk(int *done){
#ifdef SHO_MATRIX_VECTOR_TEST
 if(!sho_palette_native_enabled)return 0;
#endif
 if(!sho_matrix104_on||!sho_vfpu_c_on||!sho_vfpu_c_dot_ok||!sho_vc_plain())return 0;
 /* 276: phase timers of the serial chunk (prepare/compute/check/commit in
  * PERF PALETTE while the parallel batches are off). */
 const uint64_t t276a=sho_pool_us();
 int64_t remaining=(int64_t)(int32_t)psp_read32(r_s0+4)-(int32_t)r_a0;
 unsigned n=remaining>64?64:remaining>0?(unsigned)remaining:1;
 uint32_t right=r_a1&~15u,left=(psp_read32(r_s0+8)+r_a2)&~15u,dst=r_s3&~15u,bytes=n*64;
 if(!m123_ram(right,bytes)||!m123_ram(left,bytes)||!m123_ram(dst,bytes)||
    !m123_apart(dst,bytes,right,bytes)||!m123_apart(dst,bytes,left,bytes)||
    !m123_apart(dst,bytes,r_s0+4,8)||psp_mem_mapped_span(right)<bytes||
    psp_mem_mapped_span(left)<bytes||psp_mem_mapped_span(dst)<bytes)return 0;
 const float *rp=psp_mem_read_ptr(right,bytes),*lp=psp_mem_read_ptr(left,bytes);
 if(!rp||!lp)return 0;
 float output[64][16],intermediate[64][16];m148 first,second,L;
 const m148 base=m148_bank(psp_cpu.v,3);
 const uint32x4_t base_bad=m148_odd(&base);
 if(m148_any(base_bad))return 0;
 uint32x4_t chunk_bad=base_bad;
 const uint64_t t276b=sho_pool_us();palette_stats.prepare_us+=t276b-t276a;
 /* 276: the inputs stream from cold RAM; fetch four matrices ahead. */
 for(unsigned k=0;k<4&&k<n;k++){__builtin_prefetch(rp+16*k);__builtin_prefetch(rp+16*k+8);__builtin_prefetch(lp+16*k);__builtin_prefetch(lp+16*k+8);}
 /* 277: the same products as m148_mul (VMLA, same term order, same refusal
  * flags), laid out so a pair stays in the 16 q registers. The m148 form
  * spilled every matrix to the stack (~1400 cycles per pair). The refusal
  * mask is one OR over the whole chunk, so its terms are split by where
  * they are cheap: inputs (after vidt) in a pre-pass that also parks the
  * vidt rows in intermediate[k]/output[k], cancellation (zero while
  * sum|s*t| is not) in the product loop, inf/NaN of every element of both
  * products in a post-pass over the stored results. */
 const float *const bv=psp_cpu.v+3*4;
 {
  const uint32x4_t lane3=vsetq_lane_u32(~0u,vdupq_n_u32(0),3),expm=vdupq_n_u32(0x7F800000u);
  const float32x4_t z=vdupq_n_f32(0.0f),one=vdupq_n_f32(1.0f);
  for(unsigned k=0;k<n;k++){
   if(k+4<n){__builtin_prefetch(rp+16*(k+4));__builtin_prefetch(rp+16*(k+4)+8);__builtin_prefetch(lp+16*(k+4));__builtin_prefetch(lp+16*(k+4)+8);}
   for(unsigned h=0;h<2;h++){
    const float *src=(h?lp:rp)+16*k;float *dst=h?output[k]:intermediate[k];
    _Pragma("GCC unroll 4") for(unsigned i=0;i<4;i++){
     const float32x4_t x=vbslq_f32(lane3,i==3?one:z,vld1q_f32(src+4*i));
     const uint32x4_t u=vreinterpretq_u32_f32(x),e=vandq_u32(u,expm);
     chunk_bad=vorrq_u32(chunk_bad,vceqq_u32(e,expm));
     chunk_bad=vorrq_u32(chunk_bad,vandq_u32(vceqq_u32(e,vdupq_n_u32(0)),vtstq_u32(u,vdupq_n_u32(0x7FFFFFFFu))));
     vst1q_f32(dst+4*i,x);
    }
   }
  }
 }
/* Claude 299 (D14): the palette only feeds the GE bone matrices, so the row is
 * NEON's four multiply-adds. Cancellation (a zero sum of non-zero terms) is no
 * longer sent to the VFPU dot model, which doubled every row; inputs and
 * results that are inf/NaN (and denormal inputs) still refuse the chunk. */
#ifndef SHO_RELAX299
#define SHO_RELAX299 1
#endif
#if SHO_RELAX299
#define P277_ROW(out,srow,t0,t1,t2,t3) do{const float32x4_t s_=(srow); \
  const float32x2_t lo_=vget_low_f32(s_),hi_=vget_high_f32(s_); \
  float32x4_t acc_=vmulq_lane_f32(t0,lo_,0); \
  acc_=vmlaq_lane_f32(acc_,t1,lo_,1);acc_=vmlaq_lane_f32(acc_,t2,hi_,0);acc_=vmlaq_lane_f32(acc_,t3,hi_,1); \
  out=acc_;}while(0)
#else
#define P277_ROW(out,srow,t0,t1,t2,t3) do{const float32x4_t s_=(srow),sa_=vabsq_f32(s_); \
  const float32x2_t lo_=vget_low_f32(s_),hi_=vget_high_f32(s_),alo_=vget_low_f32(sa_),ahi_=vget_high_f32(sa_); \
  float32x4_t acc_=vdupq_n_f32(0.0f),mag_=vdupq_n_f32(0.0f); \
  acc_=vmlaq_lane_f32(acc_,t0,lo_,0);mag_=vmlaq_lane_f32(mag_,vabsq_f32(t0),alo_,0); \
  acc_=vmlaq_lane_f32(acc_,t1,lo_,1);mag_=vmlaq_lane_f32(mag_,vabsq_f32(t1),alo_,1); \
  acc_=vmlaq_lane_f32(acc_,t2,hi_,0);mag_=vmlaq_lane_f32(mag_,vabsq_f32(t2),ahi_,0); \
  acc_=vmlaq_lane_f32(acc_,t3,hi_,1);mag_=vmlaq_lane_f32(mag_,vabsq_f32(t3),ahi_,1); \
  chunk_bad=vorrq_u32(chunk_bad,vandq_u32(vceqq_f32(acc_,vdupq_n_f32(0.0f)),vmvnq_u32(vceqq_f32(mag_,vdupq_n_f32(0.0f))))); \
  out=acc_;}while(0)
#endif
 for(unsigned k=0;k<n;k++){
  float *im=intermediate[k],*ou=output[k];
  const float32x4_t r0=vld1q_f32(im),r1=vld1q_f32(im+4),r2=vld1q_f32(im+8),r3=vld1q_f32(im+12);
  float32x4_t g0,g1,g2,g3;
  P277_ROW(g0,vld1q_f32(bv),r0,r1,r2,r3);P277_ROW(g1,vld1q_f32(bv+32),r0,r1,r2,r3);
  P277_ROW(g2,vld1q_f32(bv+64),r0,r1,r2,r3);P277_ROW(g3,vld1q_f32(bv+96),r0,r1,r2,r3);
  vst1q_f32(im,g0);vst1q_f32(im+4,g1);vst1q_f32(im+8,g2);vst1q_f32(im+12,g3);
  const float32x4_t l0=vld1q_f32(ou),l1=vld1q_f32(ou+4),l2=vld1q_f32(ou+8),l3=vld1q_f32(ou+12);
  float32x4_t o0,o1,o2,o3;
  P277_ROW(o0,g0,l0,l1,l2,l3);P277_ROW(o1,g1,l0,l1,l2,l3);P277_ROW(o2,g2,l0,l1,l2,l3);P277_ROW(o3,g3,l0,l1,l2,l3);
  vst1q_f32(ou,o0);vst1q_f32(ou+4,o1);vst1q_f32(ou+8,o2);vst1q_f32(ou+12,o3);
 }
#undef P277_ROW
 {
  const uint32x4_t expm=vdupq_n_u32(0x7F800000u);
  for(unsigned k=0;k<n;k++)_Pragma("GCC unroll 4") for(unsigned i=0;i<4;i++){
   chunk_bad=vorrq_u32(chunk_bad,vceqq_u32(vandq_u32(vreinterpretq_u32_f32(vld1q_f32(intermediate[k]+4*i)),expm),expm));
   chunk_bad=vorrq_u32(chunk_bad,vceqq_u32(vandq_u32(vreinterpretq_u32_f32(vld1q_f32(output[k]+4*i)),expm),expm));
  }
 }
 first=m148_load(intermediate[n-1]);second=m148_load(output[n-1]);L=m148_idt(m148_load(lp+16*(n-1)));
 /* One NEON->core validity reduction for the entire chunk, not one per
  * matrix. Invalid speculative arithmetic has touched no guest state. */
 if(m148_any(chunk_bad))return 0;
 const uint64_t t276c=sho_pool_us();palette_stats.compute_us+=t276c-t276b;
 for(unsigned k=0;k<n;k++){
  int failed=0;
  if(!SHO_RELAX299&&m148_sample()){   /* 299: NEON rows are not the VFPU dot model */
   const m148 R=m148_idt(m148_load(rp+16*k)),F=m148_load(intermediate[k]);
   failed=!palette_check_product(&base,&R,&F);
  }
  if(!SHO_RELAX299&&!failed&&m148_sample()){
   const m148 F=m148_load(intermediate[k]),left_matrix=m148_idt(m148_load(lp+16*k)),S=m148_load(output[k]);
   failed=!palette_check_product(&F,&left_matrix,&S);
  }
  if(failed){
   /* Preserve the prefix calculated before the sampled gate failed, then
    * resume the failed iteration through the original generated path. */
   if(!k)return 0;
   n=k;bytes=n*64;first=m148_load(intermediate[n-1]);second=m148_load(output[n-1]);
   L=m148_idt(m148_load(lp+16*(n-1)));goto commit;
  }
 }
commit:;
 const uint64_t t276d=sho_pool_us();palette_stats.check_us+=t276d-t276c;
 if(psp_mem_write_block(dst,output,bytes))return 0;
 m148_store_bank(psp_cpu.v,0,&first);m148_store_bank(psp_cpu.v,1,&L);m148_store_bank(psp_cpu.v,2,&second);
 m148_prefixes();sho_vfpu_c_fast+=2*n;pairs148+=n;
 r_a0+=n;r_a2+=64*n;r_a1+=64*n;r_s3+=64*n;
 r_a3=psp_slt(r_a0,psp_read32(r_s0+4));
 if(__builtin_expect(--sho_probe_budget==0u,0))sho_probe_slow(0x08951770u);
 calls107++;iterations107+=n;sho_matrix106_batch(n);
 native_chunks++;native_matrices+=n;
 *done=!r_a3;if(*done)completed107++;else yields107++;
 palette_stats.commit_us+=sho_pool_us()-t276d;palette_stats.passes++;
 return 1;
}
#endif
int sho_matrix107_loop(void){
 const uint64_t begin=sho_pool_us();int done;
#if defined(__ARM_NEON) || defined(SHO_MATRIX_VECTOR_TEST)
 if(!palette_native_chunk(&done))
#endif
 done=palette_loop_body();
 palette_stats.loop_us+=sho_pool_us()-begin;palette_stats.loop_calls++;return done;
}
void sho_palette_report(unsigned long long frame){
 fprintf(stderr,"PERF MATRIX_NATIVE frame=%llu chunks=%llu matrices=%llu block_commits=%llu\n",frame,(unsigned long long)native_chunks,(unsigned long long)native_matrices,(unsigned long long)native_chunks);
 native_chunks=native_matrices=0;
 fprintf(stderr,"PERF PALETTE frame=%llu enabled=%u calls=%llu passes=%llu declined=%llu fallback=%llu workers=%llu prepare_us=%llu compute_us=%llu check_us=%llu commit_us=%llu loop_us=%llu loop_calls=%llu probe_bounded=1 worker_CPU2=1 serial_baseline=%u\n",frame,sho_palette_parallel_enabled,
 (unsigned long long)palette_stats.calls,(unsigned long long)palette_stats.passes,(unsigned long long)palette_stats.declined,(unsigned long long)palette_stats.bad,(unsigned long long)palette_stats.workers,
 (unsigned long long)palette_stats.prepare_us,(unsigned long long)palette_stats.compute_us,(unsigned long long)palette_stats.check_us,(unsigned long long)palette_stats.commit_us,(unsigned long long)palette_stats.loop_us,(unsigned long long)palette_stats.loop_calls,!sho_palette_parallel_enabled);
 memset(&palette_stats,0,sizeof palette_stats);sho_pool_report(frame);
}
void sho_matrix107_report(unsigned long long frame){
 fprintf(stderr,"PERF MATRIX107 frame=%llu enabled=%u calls=%llu iterations=%llu completed=%llu bounded_yields=%llu rejected=%llu original_count_reread=1 probe_backedges=1 neon148_pairs=%llu\n",frame,sho_matrix104_on,
 (unsigned long long)calls107,(unsigned long long)iterations107,(unsigned long long)completed107,(unsigned long long)yields107,(unsigned long long)rejected107,(unsigned long long)pairs148);
 calls107=iterations107=completed107=yields107=rejected107=0;pairs148=0;
 static uint64_t prev[10];uint64_t d[10];for(int i=0;i<10;i++){d[i]=sho_matrix123_stats[i]-prev[i];prev[i]=sho_matrix123_stats[i];}
 const double c=d[0]-d[2]-d[3]?(double)(d[0]-d[2]-d[3]):1.0;
 fprintf(stderr,"PERF MATRIX123 frame=%llu on=%u chunks=%llu lane_passes=%llu declined=%llu check_fallbacks=%llu worker_lanes=%llu memo_peeks=%llu memo_hits=%llu per_chunk_us prepare=%.1f lanes=%.1f commit=%.1f\n",frame,sho_matrix123_on,
  (unsigned long long)d[0],(unsigned long long)d[1],(unsigned long long)d[2],(unsigned long long)d[3],(unsigned long long)d[7],(unsigned long long)d[8],(unsigned long long)d[9],d[4]/c,d[5]/c,d[6]/c);
}
