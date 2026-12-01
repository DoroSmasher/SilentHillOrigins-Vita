#ifndef SHO_TOKEN_HOST_WAIT_H
#define SHO_TOKEN_HOST_WAIT_H
#include <stdint.h>
typedef struct {unsigned active;uint32_t previous_nid;} token_host_scope;
typedef struct {unsigned submitted,completed;} token_host_completion;
#ifdef SHO_TOKEN_HOST_WAIT
int token_host_enabled(void);
token_host_scope token_host_enter(const char *site);
void token_host_leave(token_host_scope *scope);
token_host_scope token_host_hle(uint32_t nid);
void token_host_hle_leave(token_host_scope *scope);
int token_host_tick_defer(void);
unsigned token_host_callback_active(void);
uint32_t token_host_call_callback(uint32_t function,const uint32_t *arguments,int count);
int token_host_join(token_host_completion *completion,unsigned generation);
unsigned token_host_submit(token_host_completion *completion);
void token_host_complete(token_host_completion *completion,unsigned generation);
void token_host_join_reaped(unsigned long long elapsed_ns);
void token_host_report(unsigned long long frame);
uint32_t psp_sched_host_uid(void);
int psp_sched_host_owned(void);
unsigned psp_sched_host_context(void);
#define TOKEN_HOST_DOMAIN() token_host_scope token_host_domain_scope __attribute__((cleanup(token_host_leave)))=token_host_enter(__func__)
#define TOKEN_HOST_HLE(nid) token_host_scope token_host_hle_scope __attribute__((cleanup(token_host_hle_leave)))=token_host_hle(nid)
#define TOKEN_HOST_VRAM_RANGE(addr,bytes) token_host_scope token_host_memory_scope __attribute__((cleanup(token_host_leave)))=(((addr)&0x3fffffffu)<0x04800000u&&(uint64_t)((addr)&0x3fffffffu)+(bytes)>0x04000000u&&(bytes)?token_host_enter("VRAM access"):(token_host_scope){0})
#define TOKEN_HOST_VRAM(addr) TOKEN_HOST_VRAM_RANGE(addr,1u)
#else
#define TOKEN_HOST_DOMAIN() ((void)0)
#define TOKEN_HOST_HLE(nid) ((void)0)
#define TOKEN_HOST_VRAM(addr) ((void)0)
#define TOKEN_HOST_VRAM_RANGE(addr,bytes) ((void)0)
#define token_host_tick_defer() 0
#define token_host_report(frame) ((void)0)
#define token_host_join_reaped(elapsed_ns) ((void)0)
#endif
#endif
