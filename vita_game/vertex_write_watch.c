#define SHO_VERTEX_WATCH_IMPLEMENTATION
#include "vertex_write_watch.h"
#include <psprecomp/mem.h>
#include <psprecomp/cpu.h>
#include <psprecomp/hle.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <inttypes.h>
#include "prim_inputs161.h"

enum {BLOCK_CAPACITY=8192,GRANULE_SHIFT=8,GRANULE_COUNT=PSP_RAM_SIZE>>GRANULE_SHIFT};
typedef struct {uint32_t address,bytes;uint64_t id,call;int zone,point,live;} watched_block;
static watched_block blocks[BLOCK_CAPACITY];
static unsigned block_slots;
static _Atomic unsigned guards[GRANULE_COUNT],live_count;
static atomic_flag lock=ATOMIC_FLAG_INIT;
static uint64_t calls,marked,captured,partial,older,foreign,own_writes,writes,bulk_writes,older_distinct;
static unsigned high_live,older_max;
static int zone_id=-1,point_id=-1,points;
static const char *zone_name="boot";
static _Thread_local uint64_t producer_call;
static _Thread_local const char *hle_name,*saved_hle;
static uint64_t point_marked,point_captured,point_partial,point_older;
static void take(void){while(atomic_flag_test_and_set_explicit(&lock,memory_order_acquire)){} }
static void drop(void){atomic_flag_clear_explicit(&lock,memory_order_release);}
static uint32_t canonical(uint32_t a){return a&0x3fffffffu;}
static void guard(watched_block *b,int add){
 unsigned first=(b->address-PSP_RAM_BASE)>>GRANULE_SHIFT,last=(b->address-PSP_RAM_BASE+b->bytes-1)>>GRANULE_SHIFT;
 for(unsigned i=first;i<=last;i++)if(add)atomic_fetch_add(&guards[i],1);else atomic_fetch_sub(&guards[i],1);
 if(add){unsigned n=atomic_fetch_add(&live_count,1)+1;if(n>high_live)high_live=n;}
 else atomic_fetch_sub(&live_count,1);
 b->live=add;
}
static void report(const char *phase){
 fprintf(stderr,"W215 SUMMARY phase=%s points=%d calls=%"PRIu64" blocks=%"PRIu64" captured=%"PRIu64" foreign_writes=%"PRIu64" older_blocks_at_next_call=%"PRIu64" older_distinct=%"PRIu64" older_max=%u partial_overlap_draws=%"PRIu64" live=%u max_live=%u writes=%"PRIu64" bulk_writes=%"PRIu64" producer_own_writes=%"PRIu64"\n",phase,points,calls,marked,captured,foreign,older,older_distinct,older_max,partial,atomic_load(&live_count),high_live,writes,bulk_writes,own_writes);
 fflush(stderr);
}
static void hit(uint32_t address,uint32_t bytes,const char *kind,const char *file,unsigned line){
 if(!bytes||!atomic_load_explicit(&live_count,memory_order_relaxed))return;
 uint32_t a=canonical(address);uint64_t end=(uint64_t)a+bytes;
 if(a>=PSP_RAM_BASE+PSP_RAM_SIZE||end<=PSP_RAM_BASE)return;
 uint32_t lo=a<PSP_RAM_BASE?PSP_RAM_BASE:a,hi=end>PSP_RAM_BASE+PSP_RAM_SIZE?PSP_RAM_BASE+PSP_RAM_SIZE:(uint32_t)end;
 unsigned first=(lo-PSP_RAM_BASE)>>GRANULE_SHIFT,last=(hi-PSP_RAM_BASE-1)>>GRANULE_SHIFT,maybe=0;
 for(unsigned i=first;i<=last;i++)if(atomic_load_explicit(&guards[i],memory_order_relaxed)){maybe=1;break;}
 if(!maybe)return;
 take();
 for(unsigned i=0;i<block_slots;i++){
  watched_block *b=blocks+i;if(!b->live||end<=b->address||a>=(uint64_t)b->address+b->bytes)continue;
  if(producer_call&&psp_cpu.pc>=0x0886432Cu&&psp_cpu.pc<=0x088647A8u&&!hle_name){own_writes++;continue;}
  foreign++;
  fprintf(stderr,"W215 FOREIGN pc=%08X ra=%08X writer=%s hle=%s source=%s:%u address=%08X bytes=%u offset=%"PRId64" block=%08X block_bytes=%u block_id=%"PRIu64" producer_call=%"PRIu64" current_call=%"PRIu64" zone=%d zone_name=%s point=%d block_zone=%d block_point=%d\n",psp_cpu.pc,psp_cpu.r[31],kind,hle_name?hle_name:"none",file?file:"mem",line,a,bytes,(int64_t)a-b->address,b->address,b->bytes,b->id,b->call,producer_call,zone_id,zone_name,point_id,b->zone,b->point);
  report("foreign_write_stop");fflush(stderr);_Exit(42);
 }
 drop();
}
void sho_vertex_watch_write(uint32_t a,uint32_t bytes){writes++;hit(a,bytes,"store_or_mark",NULL,0);}
static void bulk(void *p,size_t n,const char *kind,const char *file,unsigned line){
 uintptr_t base=(uintptr_t)psp_mem.ram,at=(uintptr_t)p;
 if(!base||at<base||at-base>=PSP_RAM_SIZE||!n)return;
 bulk_writes++;if(n>UINT32_MAX)n=UINT32_MAX;
 hit(PSP_RAM_BASE+(uint32_t)(at-base),(uint32_t)n,kind,file,line);
}
void *sho_vertex_watch_memcpy(void *d,const void *s,size_t n,const char *f,unsigned l){void *p=memcpy(d,s,n);bulk(d,n,"memcpy",f,l);return p;}
void *sho_vertex_watch_memmove(void *d,const void *s,size_t n,const char *f,unsigned l){void *p=memmove(d,s,n);bulk(d,n,"memmove",f,l);return p;}
void *sho_vertex_watch_memset(void *d,int v,size_t n,const char *f,unsigned l){void *p=memset(d,v,n);bulk(d,n,"memset",f,l);return p;}
size_t sho_vertex_watch_fread(void *d,size_t s,size_t n,FILE *fp,const char *f,unsigned l){size_t got=fread(d,s,n,fp);bulk(d,got*s,"fread",f,l);return got;}
const char *sho_vertex_watch_hle(const char *name){const char *old=hle_name;hle_name=name;return old;}
void sho_vertex_watch_init(void){
 atexit(sho_vertex_watch_finish);fprintf(stderr,"W215 READY producer=0886432C requested_alias=0886CFAC store_observer=1 bulk_wrappers=1 retire_after_capture=1\n");
 const char *test=getenv("SHO_VERTEX_WATCH_SELFTEST");if(!test)return;
 const uint32_t a=PSP_RAM_BASE+0x10000;sho_vertex_watch_begin();psp_cpu.pc=0x08864714;
 sho_vertex_watch_mark(a,80);sho_vertex_watch_end();
 if(!strcmp(test,"store")){psp_cpu.pc=0x08800100;psp_write32(a+40,0x88776655);}
 else if(!strcmp(test,"mark")){
  psp_cpu.pc=0x08800110;*(uint32_t*)psp_mem_ptr(a+40,4)=0x88776655;psp_mem_mark_write(a+40,4);
 }
 else if(!strcmp(test,"dma")){
  psp_write32(a+256,0x44332211);psp_cpu.r[4]=a+40;psp_cpu.r[5]=a+256;psp_cpu.r[6]=4;psp_cpu.pc=0x08800200;
  psp_hle_call(0x617F3FE6);
 }
 else if(!strcmp(test,"lifecycle")){
  sho_vertex_watch_capture(a,80,6,20);psp_cpu.pc=0x08800300;psp_write32(a+40,0x1234);
  sho_vertex_watch_begin();psp_cpu.pc=0x08864714;sho_vertex_watch_mark(a,80);sho_vertex_watch_end();
  sho_vertex_watch_begin();sho_vertex_watch_end();sho_vertex_watch_capture(a,40,6,20);
  if(captured!=1||older!=1||partial!=1||foreign||atomic_load(&live_count))_Exit(44);
  fprintf(stderr,"W215 SELFTEST lifecycle PASS\n");exit(0);
 }
 fprintf(stderr,"W215 SELFTEST missed write kind=%s\n",test);fflush(stderr);_Exit(44);
}
void sho_vertex_watch_begin(void){
 take();unsigned n=atomic_load(&live_count);older+=n;if(n>older_max)older_max=n;
 if(n)fprintf(stderr,"W215 OLDER next_call=%"PRIu64" count=%u zone=%d point=%d\n",calls+1,n,zone_id,point_id);
 producer_call=++calls;saved_hle=hle_name;hle_name=NULL;
 /* Kept marked until actual capture. Count each block once as well as the
    sum of pending blocks seen at successive producer entries. */
 for(unsigned i=0;i<block_slots;i++)if(blocks[i].live&&blocks[i].call==calls-1)older_distinct++;
 drop();
}
void sho_vertex_watch_end(void){producer_call=0;hle_name=saved_hle;saved_hle=NULL;}
void sho_vertex_watch_mark(uint32_t address,uint32_t bytes){
 uint32_t a=canonical(address);
 if(!producer_call||!bytes||a<PSP_RAM_BASE||(uint64_t)a+bytes>PSP_RAM_BASE+PSP_RAM_SIZE){fprintf(stderr,"W215 INVALID_BLOCK address=%08X bytes=%u call=%"PRIu64"\n",a,bytes,producer_call);exit(43);}
 take();unsigned slot=0;for(;slot<block_slots;slot++)if(!blocks[slot].live)break;
 if(slot==BLOCK_CAPACITY){report("capacity_failure");fflush(stderr);_Exit(43);}
 if(slot==block_slots)block_slots++;
 blocks[slot]=(watched_block){a,bytes,++marked,producer_call,zone_id,point_id,0};guard(blocks+slot,1);drop();
}
/* The scratch desktop GE is synchronous and does not contain prim_front161.
 * Execute its RAM capture_span161 here, before the same draw's first vertex
 * read. Only retire a matching block after the real capture helper succeeds. */
static unsigned char capture_bytes[2*1024*1024];
static sho_prim161_span capture_spans[1];
static sho_prim161_bank capture_bank={.bytes=capture_bytes,.capacity=sizeof capture_bytes,.spans=capture_spans,.span_capacity=1};
#include "watch_capture_actual.inc"
void sho_vertex_watch_capture(uint32_t address,uint32_t bytes,unsigned primitive,unsigned stride){
 if(!bytes||!atomic_load(&live_count))return;
 uint32_t a=canonical(address);uint64_t end=(uint64_t)a+bytes;take();
 int overlaps=0;for(unsigned i=0;i<block_slots;i++)if(blocks[i].live&&end>blocks[i].address&&a<(uint64_t)blocks[i].address+blocks[i].bytes){overlaps=1;break;}
 if(!overlaps){drop();return;}
 sho_prim161_record r={0};int ok=capture_span161(&capture_bank,&r,a,bytes);
 if(!ok){fprintf(stderr,"W215 CAPTURE_FAILURE address=%08X bytes=%u\n",a,bytes);report("capture_failure");fflush(stderr);_Exit(43);}
 int partial_draw=0;
 for(unsigned i=0;i<block_slots;i++){
  watched_block *b=blocks+i;if(!b->live||end<=b->address||a>=(uint64_t)b->address+b->bytes)continue;
  if(a==b->address&&bytes==b->bytes)captured++;
  else{partial_draw=1;fprintf(stderr,"W215 PARTIAL primitive=%u stride=%u draw=%08X draw_bytes=%u block=%08X block_bytes=%u block_id=%"PRIu64" zone=%d point=%d\n",primitive,stride,a,bytes,b->address,b->bytes,b->id,zone_id,point_id);}
  guard(b,0);
 }
 if(partial_draw)partial++;sho_prim161_reset(&capture_bank);drop();
}
void sho_vertex_watch_zone(int zone,const char *name,int point){take();zone_id=zone;zone_name=name;point_id=point;drop();}
void sho_vertex_watch_point(const char *tag){
 take();points++;fprintf(stderr,"W215 POINT tag=%s zone=%d point=%d blocks=%"PRIu64" captured=%"PRIu64" older_blocks_at_next_call=%"PRIu64" partial_overlap_draws=%"PRIu64" foreign_writes=%"PRIu64" live=%u\n",tag,zone_id,point_id,marked-point_marked,captured-point_captured,older-point_older,partial-point_partial,foreign,atomic_load(&live_count));
 point_marked=marked;point_captured=captured;point_older=older;point_partial=partial;drop();fflush(stderr);
}
void sho_vertex_watch_finish(void){report("exit");}
