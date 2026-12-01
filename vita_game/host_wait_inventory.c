#include "host_wait_inventory.h"
#include <psprecomp/os.h>
#include <psprecomp/hle.h>
#include <psprecomp/sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#ifndef _WIN32
#include <time.h>
#endif

enum { MAX_ROWS=512 };
static struct {
 const char *name; unsigned stage; uint32_t nid;
 uint64_t calls,ns,max_ns,cpu_ns;
} rows[MAX_ROWS];
static unsigned row_count,stage,initialized;
static uint64_t stage_at,stage_ns[5];
static PSP_THREAD_LOCAL host_wait_scope *hle_top;
static PSP_THREAD_LOCAL int in_hook;

static uint64_t cpu_time(void){
#ifdef _WIN32
 FILETIME created,ended,kernel,user;
 if(!GetThreadTimes(GetCurrentThread(),&created,&ended,&kernel,&user))abort();
 ULARGE_INTEGER k,u;k.LowPart=kernel.dwLowDateTime;k.HighPart=kernel.dwHighDateTime;
 u.LowPart=user.dwLowDateTime;u.HighPart=user.dwHighDateTime;
 return (k.QuadPart+u.QuadPart)*100ull;
#else
 struct timespec t;if(clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t))abort();
 return (uint64_t)t.tv_sec*1000000000ull+t.tv_nsec;
#endif
}
static void add(const char *name,unsigned s,uint32_t nid,uint64_t ns,uint64_t cpu){
 unsigned i=0;for(;i<row_count;i++)if(rows[i].stage==s&&rows[i].nid==nid&&!strcmp(rows[i].name,name))break;
 assert(i<MAX_ROWS);
 if(i==row_count){rows[i].stage=s;rows[i].nid=nid;rows[i].name=name;row_count++;}
 rows[i].calls++;rows[i].ns+=ns;rows[i].cpu_ns+=cpu;
 if(ns>rows[i].max_ns)rows[i].max_ns=ns;
}
static void report(void){
 stage_ns[stage]+=psp_os_mono_ns()-stage_at;
 for(unsigned i=0;i<row_count;i++)fprintf(stderr,
  "HOST_WAIT_INVENTORY stage=%u kind=%s nid=%08X calls=%llu ns=%llu max_ns=%llu cpu_ns=%llu window_ns=%llu\n",
  rows[i].stage,rows[i].name,rows[i].nid,(unsigned long long)rows[i].calls,
  (unsigned long long)rows[i].ns,(unsigned long long)rows[i].max_ns,
  (unsigned long long)rows[i].cpu_ns,(unsigned long long)stage_ns[rows[i].stage]);
}
static void initialize(void){
 if(initialized)return;
 initialized=1;stage_at=psp_os_mono_ns();atexit(report);
}
void host_wait_stage(unsigned s){
 initialize();uint64_t now=psp_os_mono_ns();stage_ns[stage]+=now-stage_at;
 stage=s<5?s:4;stage_at=now;
}
host_wait_scope host_wait_begin(const char *name){
 host_wait_scope s={0};
 if(in_hook||!host_wait_owns_token())return s;
 in_hook=1;initialize();s.active=1;s.name=name;s.stage=stage;
 s.parent=hle_top;s.nid=hle_top?hle_top->nid:0;s.start=psp_os_mono_ns();in_hook=0;
 return s;
}
void host_wait_end(host_wait_scope *s){
 if(!s->active)return;
 uint64_t ns=psp_os_mono_ns()-s->start;
 add(s->name,s->stage,s->nid,ns,0);
 if(s->parent)s->parent->wait_ns+=ns;
}
host_wait_scope host_hle_begin(uint32_t nid){
 host_wait_scope s={0};
 if(!host_wait_owns_token())return s;
 in_hook=1;initialize();s.active=1;s.name="hle";s.stage=stage;s.nid=nid;
 s.uid=psp_sched_current();s.pc=psp_cpu.pc;s.cpu=cpu_time();s.start=psp_os_mono_ns();in_hook=0;
 return s;
}
/* The returned structure cannot publish its own stack address. Set hle_top
 * at the call site after initialization, via this small explicit binder. */
void host_hle_bind(host_wait_scope *s){if(s->active){s->parent=hle_top;hle_top=s;}}
host_wait_scope host_function_begin(const char *name){
 host_wait_scope s=host_hle_begin(hle_top?hle_top->nid:0);s.name=name;return s;
}
void host_hle_end(host_wait_scope *s){
 if(!s->active)return;
 uint64_t ns=psp_os_mono_ns()-s->start,cpu=cpu_time()-s->cpu;
 hle_top=s->parent;add(s->name,s->stage,s->nid,ns,cpu);
 if(s->parent)s->parent->wait_ns+=s->wait_ns;
 if(ns>=5000000ull)fprintf(stderr,
  "HOST_WAIT_LONG stage=%u kind=%s uid=%08X pc=%08X nid=%08X wall_ns=%llu thread_cpu_ns=%llu os_wait_ns=%llu\n",
  s->stage,s->name,s->uid,s->pc,s->nid,(unsigned long long)ns,(unsigned long long)cpu,(unsigned long long)s->wait_ns);
}
