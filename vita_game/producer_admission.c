#include "producer_admission.h"
#include <psprecomp/hle.h>
#include <psprecomp/os.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
enum {MAX_ROWS=8192};
static struct {
 const char *site;unsigned stage,flags,nested;uint32_t pc,nid,uid;
 uint64_t calls;
} protected_rows[MAX_ROWS];
static struct {const char *site;unsigned stage;uint64_t calls,outer;} totals[128];
static unsigned protected_count,total_count,stage,initialized;
static PSP_THREAD_LOCAL unsigned domain_depth,callback_depth,observer;
static PSP_THREAD_LOCAL uint32_t current_nid;
static void report(void){
 for(unsigned i=0;i<total_count;i++)fprintf(stderr,
  "PRODUCER_ADMISSION stage=%u site=%s calls=%llu outer=%llu\n",totals[i].stage,totals[i].site,
  (unsigned long long)totals[i].calls,(unsigned long long)totals[i].outer);
 for(unsigned i=0;i<protected_count;i++)fprintf(stderr,
  "PRODUCER_PROTECTED stage=%u site=%s flags=%u nested=%u pc=%08X nid=%08X uid=%08X calls=%llu\n",
  protected_rows[i].stage,protected_rows[i].site,protected_rows[i].flags,protected_rows[i].nested,
  protected_rows[i].pc,protected_rows[i].nid,protected_rows[i].uid,(unsigned long long)protected_rows[i].calls);
 fprintf(stderr,"PRODUCER_ADMISSION_COMPLETE rows=%u protected_rows=%u overflow=0 observation_only=1\n",total_count,protected_count);
}
static void initialize(void){if(!initialized){initialized=1;atexit(report);}}
void producer_admission_stage(unsigned value){initialize();stage=value;}
void producer_admission_observer(int active){observer=(unsigned)active;}
producer_admission_scope producer_admission_enter(const char *site){
 producer_admission_scope scope={0};
 if(observer||!host_wait_owns_token())return scope;
 initialize();scope.active=1;scope.previous_depth=domain_depth++;
 unsigned i=0;for(;i<total_count;i++)if(totals[i].stage==stage&&!strcmp(totals[i].site,site))break;
 if(i==total_count){if(i==128)abort();totals[i].stage=stage;totals[i].site=site;total_count++;}
 totals[i].calls++;totals[i].outer+=scope.previous_depth==0;
 unsigned flags=producer_admission_context()|(callback_depth?16u:0u);
 if(!flags)return scope;
 uint32_t pc=psp_cpu.pc,uid=producer_admission_uid();
 for(i=0;i<protected_count;i++)if(protected_rows[i].stage==stage&&protected_rows[i].flags==flags&&
  protected_rows[i].pc==pc&&protected_rows[i].nid==current_nid&&protected_rows[i].uid==uid&&
  protected_rows[i].nested==(scope.previous_depth!=0)&&!strcmp(protected_rows[i].site,site))break;
 if(i==protected_count){
  if(i==MAX_ROWS){fprintf(stderr,"PRODUCER_ADMISSION overflow\n");abort();}
  protected_rows[i].stage=stage;protected_rows[i].flags=flags;protected_rows[i].pc=pc;
  protected_rows[i].nid=current_nid;protected_rows[i].uid=uid;protected_rows[i].site=site;
  protected_rows[i].nested=scope.previous_depth!=0;protected_count++;
 }
 protected_rows[i].calls++;return scope;
}
void producer_admission_leave(producer_admission_scope *scope){if(scope->active)domain_depth=scope->previous_depth;}
producer_admission_scope producer_admission_hle(uint32_t nid){
 producer_admission_scope scope={.previous_nid=current_nid};current_nid=nid;return scope;
}
void producer_admission_hle_leave(producer_admission_scope *scope){current_nid=scope->previous_nid;}
void producer_admission_memory(uint32_t address,uint32_t bytes,int kind){
 if(domain_depth||observer||!bytes)return;
 uint32_t a=address&0x3fffffffu;
 if(a<0x04000000u||a>=0x04800000u)return;
 PRODUCER_ADMISSION_SCOPE(kind==1?"cpu_vram_read":kind==2?"cpu_vram_write":"cpu_vram_borrow");
}
uint32_t producer_admission_callback(uint32_t function,const uint32_t *arguments,int count){
 callback_depth++;uint32_t result=psp_call_guest(function,arguments,count);callback_depth--;return result;
}
