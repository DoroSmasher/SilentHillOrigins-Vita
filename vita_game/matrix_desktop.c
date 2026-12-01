/* P225 route adapter. Timings are desktop evidence, not Vita estimates. */
#include "sho_funcs.h"
#include "vfpu_c.h"
#include "matrix_profile.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
unsigned sho_probe_budget=64;
volatile uint32_t sho_prof_fn;
void origins_probe_tick(uint32_t);
void sho_probe_slow(uint32_t pc){sho_probe_budget=64;origins_probe_tick(pc);}
static uint64_t elapsed[MATRIX_COSTS],counts[MATRIX_COSTS],children[16];
static unsigned depth;
static uint64_t now(void){LARGE_INTEGER t;QueryPerformanceCounter(&t);return t.QuadPart;}
uint64_t matrix_profile_begin(unsigned category){(void)category;children[depth++]=0;return now();}
void matrix_profile_end(unsigned category,uint64_t start){uint64_t dt=now()-start;elapsed[category]+=dt-children[--depth];counts[category]++;if(depth)children[depth-1]+=dt;}
static struct {uint64_t start,total,calls,before[MATRIX_COSTS],cost[MATRIX_COSTS],ops[MATRIX_COSTS],before_ops[MATRIX_COSTS];} functions[2];
void matrix_profile_enter(unsigned f){functions[f].start=now();memcpy(functions[f].before,elapsed,sizeof elapsed);memcpy(functions[f].before_ops,counts,sizeof counts);}
void matrix_profile_leave(unsigned f){functions[f].total+=now()-functions[f].start;functions[f].calls++;for(unsigned i=0;i<MATRIX_COSTS;i++){functions[f].cost[i]+=elapsed[i]-functions[f].before[i];functions[f].ops[i]+=counts[i]-functions[f].before_ops[i];}
 char line[768];int used=snprintf(line,sizeof line,"MATRIX_CALL fn=%u pc=%08X ticks=%llu",f,sho_prof_fn,(unsigned long long)(now()-functions[f].start));
 for(unsigned i=0;i<MATRIX_COSTS;i++)used+=snprintf(line+used,sizeof line-used," c%u=%llu/%llu",i,(unsigned long long)(elapsed[i]-functions[f].before[i]),(unsigned long long)(counts[i]-functions[f].before_ops[i]));
 line[used++]='\n';line[used]=0;fputs(line,stderr);
}
void matrix_profile_report(void){LARGE_INTEGER freq;QueryPerformanceFrequency(&freq);for(unsigned f=0;f<2;f++){fprintf(stderr,"MATRIX_TOTAL fn=%u calls=%llu total_us=%.3f freq=%llu",f,(unsigned long long)functions[f].calls,1e6*functions[f].total/freq.QuadPart,(unsigned long long)freq.QuadPart);for(unsigned i=0;i<MATRIX_COSTS;i++)fprintf(stderr," c%u_us=%.3f c%u_ops=%llu",i,1e6*functions[f].cost[i]/freq.QuadPart,i,(unsigned long long)functions[f].ops[i]);fputc('\n',stderr);}}
void matrix_profile_init(void){sho_matrix104_on=1;atexit(matrix_profile_report);}
