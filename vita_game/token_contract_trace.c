/* PC acceptance evidence only; no masking of arguments or return registers. */
#include "token_contract_trace.h"
#include "token_host_wait.h"
#include <psprecomp/hle.h>
#include <psprecomp/sched.h>
#include <psprecomp/clock.h>
#include <stdio.h>
#include <stdlib.h>
static FILE *calls,*words;
static struct {uint32_t uid;uint64_t count;} threads[1026];
static unsigned thread_count;
static void finish(void){if(calls)fclose(calls);if(words)fclose(words);token_host_report(0);}
static void initialize(void){
 if(calls)return;char path[1024];const char *dir=getenv("SHO_LOCKSTEP_DIR");if(!dir)abort();
 snprintf(path,sizeof path,"%s/hle-contract.bin",dir);calls=fopen(path,"wb");if(!calls)abort();setvbuf(calls,NULL,_IOFBF,1024*1024);
 snprintf(path,sizeof path,"%s/ge-contract.bin",dir);words=fopen(path,"wb");if(!words)abort();setvbuf(words,NULL,_IOFBF,1024*1024);atexit(finish);
}
token_contract_call token_contract_begin(uint32_t nid){
 initialize();token_contract_call c={0};c.uid=psp_sched_current();c.nid=nid;
 unsigned i;for(i=0;i<thread_count;i++)if(threads[i].uid==c.uid)break;
 if(i==thread_count){if(i==1026)abort();threads[thread_count++].uid=c.uid;}
 c.sequence=++threads[i].count;c.start=psp_clock_peek();
 for(unsigned a=0;a<8;a++)c.args[a]=psp_arg(a);return c;
}
void token_contract_end(token_contract_call *c){
 c->result[0]=psp_cpu.r[PSP_REG_V0];c->result[1]=psp_cpu.r[PSP_REG_V1];c->end=psp_clock_peek();
 if(fwrite(c,sizeof *c,1,calls)!=1)abort();
}
void token_contract_word(uint32_t list,uint32_t address,uint32_t word){
 initialize();uint32_t row[3]={list,address,word};if(fwrite(row,sizeof row,1,words)!=1)abort();
}
