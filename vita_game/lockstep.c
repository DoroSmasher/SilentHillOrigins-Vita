/* Desktop-only equivalence oracle. Observations never advance guest time. */
#include "lockstep.h"
#include <psprecomp/hle.h>
#include <psprecomp/clock.h>
#include <psprecomp/sched.h>
#include <psprecomp/dispatch.h>
#include <stdlib.h>
#include <string.h>
#include <inttypes.h>
#ifdef SHO_SAS_ASYNC
#include "sas_async.h"
#endif

typedef struct {
 uint64_t index,hle_index,frame,clock,registers,threads,ram,vram,ge,ge_commands;
 uint32_t kind,uid,pc,function,nid,stage,args[8];
} checkpoint;
static FILE *trace,*reference;
static uint64_t index,hle_index,frames,ge_hash=0x9e3779b97f4a7c15ull,ge_commands,stop_index;
static unsigned stage;
static uint64_t stage_frame;
static const char *directory;
static int checking;
static uint64_t mix(uint64_t x){x^=x>>30;x*=0xbf58476d1ce4e5b9ull;x^=x>>27;x*=0x94d049bb133111ebull;return x^(x>>31);}
uint64_t lockstep_hash(const void *data,uint32_t bytes,uint64_t seed){
 const uint8_t *p=data;uint64_t a=seed^bytes,b=0x243f6a8885a308d3ull;
 while(bytes>=16){uint64_t x,y;memcpy(&x,p,8);memcpy(&y,p+8,8);a=mix(a^x);b=mix(b^y);p+=16;bytes-=16;}
 while(bytes--){a=mix(a^*p++);}return mix(a^b);
}
static FILE *open_output(const char *name){char path[1024];snprintf(path,sizeof path,"%s/%s",directory,name);FILE *f=fopen(path,"wb");if(!f){perror(path);exit(70);}return f;}
static void dump_state(const checkpoint *c,const char *why){
 FILE *f=open_output("divergence.json");
 fprintf(f,"{\"reason\":\"%s\",\"index\":%llu,\"hle_index\":%llu,\"frame\":%llu,\"kind\":%u,\"stage\":%u,\"uid\":%u,\"pc\":%u,\"function\":%u,\"nid\":%u,\"clock\":%llu}\n",
 why,(unsigned long long)c->index,(unsigned long long)c->hle_index,(unsigned long long)c->frame,c->kind,c->stage,c->uid,c->pc,c->function,c->nid,(unsigned long long)c->clock);fclose(f);
 f=open_output("cpu.bin");fwrite(&psp_cpu,sizeof psp_cpu,1,f);fclose(f);
 f=open_output("threads.bin");lockstep_threads(f);fclose(f);
 f=open_output("ram.bin");fwrite(psp_mem_ptr(PSP_RAM_BASE,PSP_RAM_SIZE),1,PSP_RAM_SIZE,f);fclose(f);
 f=open_output("vram.bin");fwrite(psp_mem_ptr(PSP_VRAM_BASE,PSP_VRAM_SIZE),1,PSP_VRAM_SIZE,f);fclose(f);
 f=open_output("checkpoint.bin");fwrite(c,sizeof *c,1,f);fclose(f);
 fprintf(stderr,"LOCKSTEP DIVERGENCE reason=%s index=%llu hle=%llu frame=%llu pc=%08X function=%08X nid=%08X stage=%u\n",why,(unsigned long long)c->index,(unsigned long long)c->hle_index,(unsigned long long)c->frame,c->pc,c->function,c->nid,c->stage);
}
static const char *difference(const checkpoint *a,const checkpoint *b){
 if(a->kind!=b->kind||a->uid!=b->uid||a->nid!=b->nid||memcmp(a->args,b->args,sizeof a->args))return "hle_sequence_or_arguments";
 if(a->pc!=b->pc||a->function!=b->function||a->registers!=b->registers)return "guest_registers";
 if(a->threads!=b->threads)return "thread_contexts";
 if(a->clock!=b->clock)return "guest_clock";
 if(a->ram!=b->ram)return "ram";
 if(a->vram!=b->vram)return "vram";
 if(a->ge!=b->ge||a->ge_commands!=b->ge_commands)return "ge_commands";
 if(memcmp(a,b,sizeof *a))return "checkpoint_metadata";return NULL;
}
static void observe(unsigned kind,uint32_t nid){
 if(!trace||checking)return;
#ifdef SHO_SAS_ASYNC
 /* A checkpoint is an observer, including HLE entries which only hash CPU
  * registers. Publish pending synchronous-visible memory before any hash. */
 #ifdef SAS_NATURAL_WINDOW
 /* Measurement run: HLE records hash only CPU/thread state, never RAM.
  * Keep natural waits until a memory/SAS access or a full-memory snapshot.
  * The mandatory acceptance mode above remains the default. */
 if(kind!=1)sas_async_barrier(SAS_BARRIER_OBSERVER);
 #else
 sas_async_barrier(SAS_BARRIER_OBSERVER);
 #endif
#endif
 checking=1;
 checkpoint c={0};c.index=++index;c.hle_index=hle_index;c.frame=frames;c.clock=psp_clock_peek();
 c.kind=kind;c.uid=psp_sched_current();c.pc=psp_cpu.pc;c.function=psp_trace_last();c.nid=nid;c.stage=stage;
 memcpy(c.args,psp_cpu.r+PSP_REG_A0,sizeof c.args);
 c.registers=lockstep_hash(&psp_cpu,sizeof psp_cpu,0);c.threads=lockstep_threads(NULL);c.ge=ge_hash;c.ge_commands=ge_commands;
 if(kind!=1){c.ram=lockstep_hash(psp_mem_ptr(PSP_RAM_BASE,PSP_RAM_SIZE),PSP_RAM_SIZE,0);c.vram=lockstep_hash(psp_mem_ptr(PSP_VRAM_BASE,PSP_VRAM_SIZE),PSP_VRAM_SIZE,0);}
 if(fwrite(&c,sizeof c,1,trace)!=1)exit(70);
 if(reference){checkpoint expected;
  if(fread(&expected,sizeof expected,1,reference)!=1){dump_state(&c,"reference_ended");exit(72);}
  const char *why=difference(&expected,&c);if(why){dump_state(&c,why);FILE *f=open_output("reference-checkpoint.bin");fwrite(&expected,sizeof expected,1,f);fclose(f);exit(71);}
 }
 if(stop_index&&index==stop_index){dump_state(&c,"requested_reference_dump");exit(0);}
 if(kind==3){
  if(reference&&fgetc(reference)!=EOF){dump_state(&c,"candidate_ended");exit(73);}
  fprintf(stderr,"LOCKSTEP PASS checkpoints=%llu hle=%llu frames=%llu ge=%llu stage=%u\n",(unsigned long long)index,(unsigned long long)hle_index,(unsigned long long)frames,(unsigned long long)ge_commands,stage);
#ifdef SHO_SAS_ASYNC
  sas_async_report(1);
#endif
  fclose(trace);trace=NULL;exit(0);
 }
 checking=0;
}
void lockstep_initialize(void){
 directory=getenv("SHO_LOCKSTEP_DIR");if(!directory){fprintf(stderr,"LOCKSTEP missing output directory\n");exit(70);}
 trace=open_output("trace.bin");setvbuf(trace,NULL,_IOFBF,1024*1024);
 const char *path=getenv("SHO_LOCKSTEP_REFERENCE");if(path){reference=fopen(path,"rb");if(!reference)exit(70);}
 path=getenv("SHO_LOCKSTEP_STOP");if(path)stop_index=strtoull(path,NULL,10);
 fprintf(stderr,"LOCKSTEP READY checkpoint_bytes=%zu cpu_bytes=%zu virtual_clock=1 audio=virtual replay_live=0\n",sizeof(checkpoint),sizeof psp_cpu);
}
void lockstep_hle(uint32_t nid){hle_index++;observe(1,nid);}
void lockstep_ge(uint32_t address,uint32_t word){ge_hash=mix(ge_hash^((uint64_t)address<<32|word));ge_commands++;}
uint32_t lockstep_pad(uint32_t buttons,uint32_t poll){
 extern int origins_movie_asset_index(void),origins_movie_active(void);
 extern unsigned origins_movie_local_frame(void);
 /* Skip gesture. Preserve the recorded boot/menu route; once
  * SCENE01 has actually decoded 30 frames, skip by a deterministic pad pulse.
  * No wall-time polling, clock jump, forced movie finish or RAM edit. */
 if(origins_movie_active()&&origins_movie_asset_index()==7&&origins_movie_local_frame()>=30)
  return poll%8<2?0x2008u:0;
 return buttons;
}
/* fab27: SHO_LOCKSTEP_PLAY frames in the zone before the end (default 8, the route) */
static unsigned long long play_frames(void){static long long v=-1;if(v<0){const char *e=getenv("SHO_LOCKSTEP_PLAY");v=e?atoll(e):8;}return (unsigned long long)v;}
void lockstep_frame(void){frames++;observe(2,0);if(stage==2&&frames-stage_frame>=play_frames())lockstep_stage(3);}
void lockstep_stage(unsigned value){stage=value;stage_frame=frames;
#ifdef SHO_SAS_ASYNC
 sas_async_profile_stage=value;
#endif
 fprintf(stderr,"LOCKSTEP STAGE stage=%u frame=%llu clock=%llu\n",stage,(unsigned long long)frames,(unsigned long long)psp_clock_peek());observe(value==3?3:4,0);}
