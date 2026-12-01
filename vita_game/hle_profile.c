/* Diagnostic desktop counter build; never linked into the device binary. */
#include "hle_profile.h"
#include "wall44.h"
#include "watch.h"
#include <psprecomp/os.h>
#include <stdio.h>
#include <stdlib.h>
enum { BUCKETS=1024, STAGES=5 };
static struct {uint32_t nid;int used;uint64_t calls[STAGES],events[STAGES][HLE_METRICS];} rows[BUCKETS];
static _Thread_local hle_profile_scope *current;
static unsigned stage;static uint64_t frames[STAGES];
void hle_profile_stage(unsigned value){stage=value<STAGES?value:STAGES-1;}
void hle_profile_frame(void){frames[stage]++;}
void hle_profile_enter(hle_profile_scope *scope,uint32_t nid){
 unsigned bucket=(nid*2654435761u)>>22;
 while(rows[bucket].used&&rows[bucket].nid!=nid)bucket=(bucket+1)&(BUCKETS-1);
 rows[bucket].used=1;rows[bucket].nid=nid;
 *scope=(hle_profile_scope){current,bucket,stage};current=scope;
 __atomic_add_fetch(&rows[bucket].calls[scope->stage],1,__ATOMIC_RELAXED);
}
void hle_profile_leave(hle_profile_scope *scope){current=scope->previous;}
void hle_profile_note(unsigned metric){if(current)__atomic_add_fetch(&rows[current->bucket].events[current->stage][metric],1,__ATOMIC_RELAXED);}
static void report(void){
 for(unsigned s=0;s<STAGES;s++){
  fprintf(stderr,"HLE_PROFILE_FRAMES stage=%u frames=%llu\n",s,(unsigned long long)frames[s]);
  for(unsigned b=0;b<BUCKETS;b++)if(rows[b].used&&rows[b].calls[s]){
   char line[1024];int n=snprintf(line,sizeof line,"HLE_PROFILE stage=%u nid=%08X calls=%llu",s,rows[b].nid,(unsigned long long)rows[b].calls[s]);
   for(unsigned k=0;k<HLE_METRICS;k++)n+=snprintf(line+n,sizeof line-n," m%u=%llu",k,(unsigned long long)rows[b].events[s][k]);
   line[n++]='\n';line[n]=0;fputs(line,stderr);
  }
 }
 wall44_result r;wall44_snapshot(&r);fprintf(stderr,"HLE_PROFILE_WALL errors=%llu transitions=%llu\n",(unsigned long long)r.errors,(unsigned long long)r.transitions);
}
void hle_profile_init(void){wall44_start(1);atexit(report);}
void hle_profile_work(uint32_t nid,uint64_t elapsed){(void)nid;(void)elapsed;}
/* Desktop counterparts for the scheduler's device diagnostic hooks. */
void game_watch_note(unsigned phase,uint32_t detail,uint32_t pc){(void)phase;(void)detail;(void)pc;}
void game_watch_token(int slot,uint32_t uid,unsigned a,unsigned b,unsigned c,unsigned d){(void)slot;(void)uid;(void)a;(void)b;(void)c;(void)d;}
