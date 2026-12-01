/* Two CPU groups, one ordered GXM context and one append-only GPU arena.
 * A bank can be reused after CPU submission; GPU keeps its own immutable
 * range until complete(). No GPU Finish is introduced on a bank rotation. */
#include "backend_diag15.inc"
typedef struct {
 target *destination;
 uint32_t depth_address,depth_stride;
 float *vertices;
 live_packet draws[2048];
 unsigned count,first_vertex,end_vertex,end_index;
} render157_group;
static render157_group render157_banks[2];
static unsigned render157_front_bank,render157_job_bank;
static uint32_t render157_job_target(void){
 const target *t=render157_banks[render157_job_bank].destination;
 return t?t->addr:0;
}
static render157_group *render157_current(void){
 return &render157_banks[render155_consumer&&!render155_job.probe?render157_job_bank:render157_front_bank];
}
#define active_target (render157_current()->destination)
static float *render157_vertices(void){   /* mem1: both CPU staging banks on first use */
 render157_group *g=render157_current();
 if(!g->vertices){
  const unsigned staging_bytes=(STREAM_VERTICES*52+65535)&~65535u;
  for(unsigned bank=0;bank<2;bank++)if(!render157_banks[bank].vertices){
   SceUID staging_uid=sceKernelAllocMemBlock("sho_vertex_cpu",SCE_KERNEL_MEMBLOCK_TYPE_USER_RW,staging_bytes,NULL);
   if(staging_uid<0)game_fatal("cached vertex staging",staging_uid);
   CHECK(sceKernelGetMemBlockBase(staging_uid,(void**)&render157_banks[bank].vertices));
   memset(render157_banks[bank].vertices,0,staging_bytes);legacy_alloc_note("sho_vertex_cpu",staging_bytes);
  }
 }
 return g->vertices;
}
#define stream (render157_vertices())
#define packets (render157_current()->draws)
#define packet_count (render157_current()->count)
static unsigned render157_index_limit(void){
 return render155_consumer&&!render155_job.probe?render157_current()->end_index:resident_index_used95;
}
static unsigned render157_stream_limit(void){
 return render155_consumer&&!render155_job.probe?render157_current()->end_vertex:stream_used;
}
static void render157_detach(void){
 /* Called after joining the older consumer and before releasing this one. */
 render157_group *g=&render157_banks[render157_front_bank];
 g->end_vertex=stream_used;g->end_index=resident_index_used95;
 render157_job_bank=render157_front_bank;render157_front_bank^=1;
 render157_group *next=&render157_banks[render157_front_bank];
 if(next->count||next->destination)game_fatal("render157 bank still owned",render157_front_bank);
 next->first_vertex=stream_used;
}
static void stream_reset(void){
 render155_join();stream_used=stream_uploaded=0;
 render157_banks[0].first_vertex=render157_banks[1].first_vertex=0;
}
static void stream_upload(unsigned end){
 B15_SCOPE(B15_UPLOAD);
 if(end<=stream_uploaded)return;
 render157_group *g=render157_current();
 if((render155_consumer&&!render155_job.probe&&end>render157_stream_limit())||stream_uploaded<g->first_vertex)
  game_fatal("render157 stream range",end);
 unsigned first=stream_uploaded,bytes=(end-first)*52;
 B15_BYTES(bytes);
 uint64_t at=sceKernelGetProcessTimeWide();
 memcpy(gpu_stream+first*13,stream+first*13,bytes);
 __sync_synchronize();
 stream_copy_us+=sceKernelGetProcessTimeWide()-at;
 stream_copy_bytes+=bytes;stream_copy_calls++;stream_uploaded=end;
}
