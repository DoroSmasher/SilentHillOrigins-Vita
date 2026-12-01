/* Desktop proof only. Local call envelopes survive nested guest scheduling.
 * Compare each audio thread's own SAS sequence, not the global HLE order. */
#include "sas_result_trace.h"
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>
#include <psprecomp/os.h>
#include <psprecomp/sched.h>
#include <psprecomp/clock.h>
#include "guest_preemption.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static FILE *results;
static unsigned stage;
static uint64_t counts[5],wall_ns[5],held_ns[5];
static uint64_t audio_counts[5],audio_first[5],audio_last[5];
#ifdef SHO_SAS_GUEST_WAIT
uint64_t sas_guest_parked_ns(void);
#else
static uint64_t sas_guest_parked_ns(void){return 0;}
#endif
static uint64_t hash(const void *data,uint32_t bytes){
 const uint8_t *p=data;uint64_t h=14695981039346656037ull;
 while(bytes--){h^=*p++;h*=1099511628211ull;}return h;
}
static void finish(void){
 if(!results)return;
 for(unsigned i=0;i<5;i++)if(counts[i])fprintf(stderr,"SAS_COST stage=%u mixes=%llu caller_wall_us=%.3f token_held_us=%.3f\n",
  i,(unsigned long long)counts[i],wall_ns[i]/(double)counts[i]/1000.,held_ns[i]/(double)counts[i]/1000.);
 for(unsigned i=0;i<5;i++)if(audio_counts[i])fprintf(stderr,"AUDIO_PROOF stage=%u pushes=%llu first_guest_us=%llu last_guest_us=%llu virtual_time=1\n",i,
  (unsigned long long)audio_counts[i],(unsigned long long)audio_first[i],(unsigned long long)audio_last[i]);
 fclose(results);results=NULL;
}
void sas_result_stage(unsigned s){stage=s<5?s:4;
#ifdef SHO_SAS_GUEST_WAIT
 extern unsigned sas_async_profile_stage;sas_async_profile_stage=stage;
#endif
#ifdef SHO_GUEST_PREEMPT_PROFILE
 guest_probe_stage(stage);
#endif
}
sas_result_call sas_result_begin(uint32_t nid,const char *name){
 sas_result_call c={0};if((!name||strncmp(name,"__sceSas",8))&&nid!=0x2D53F36Eu)return c;
 if(!results){
  const char *directory=getenv("SHO_LOCKSTEP_DIR");char path[1024];
  if(!directory)abort();snprintf(path,sizeof path,"%s/sas-results.bin",directory);
  results=fopen(path,"wb");if(!results)abort();atexit(finish);
 }
 c.active=nid==0x2D53F36Eu?2:1;c.nid=nid;c.uid=psp_sched_current();c.stage=stage;
 for(unsigned i=0;i<8;i++)c.args[i]=psp_arg(i);
 c.park=sas_guest_parked_ns();c.start=psp_os_mono_ns();return c;
}
void sas_result_end(const sas_result_call *c){
 if(!c->active)return;
 uint64_t wall=psp_os_mono_ns()-c->start,off=sas_guest_parked_ns()-c->park;
 uint32_t result=psp_cpu.r[PSP_REG_V0];
 if(c->active==2 && !result){unsigned s=c->stage;uint64_t now=psp_clock_peek();
  if(!audio_counts[s])audio_first[s]=now;audio_counts[s]++;audio_last[s]=now;}
 int mix=c->nid==0xA3589D81u||c->nid==0x50A14DFCu;
 if(mix){unsigned i=c->stage;counts[i]++;wall_ns[i]+=wall;held_ns[i]+=wall>=off?wall-off:0;}
 uint64_t output_hash=0;
 if(mix&&!result&&c->args[1]){
  uint32_t format=psp_read32(c->args[0]+8),grain=(format&255u)*32u,mode=(format>>8)&1u;
  uint32_t bytes=grain*(mode?8u:4u);const void *p=psp_mem_read_ptr(c->args[1],bytes);
  if(!p||!bytes||bytes>2048u*8u)abort();output_hash=hash(p,bytes);
 }
 /* Ignore unused argument registers. SetADSR consumes stack parameters too:
  * they affect subsequent output hashes and return codes in this proof. */
 uint32_t header[12]={c->uid,c->nid,result};memcpy(header+3,c->args,sizeof c->args);header[11]=c->stage;
 if(fwrite(header,sizeof header,1,results)!=1||fwrite(&output_hash,8,1,results)!=1)abort();
}
