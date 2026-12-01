/* P236 prerequisite census only: never parks a thread or acquires a domain. */
#ifndef SHO_PRODUCER_ADMISSION_H
#define SHO_PRODUCER_ADMISSION_H
#include <stdint.h>
typedef struct {unsigned active,previous_depth;uint32_t previous_nid;} producer_admission_scope;
producer_admission_scope producer_admission_enter(const char *site);
producer_admission_scope producer_admission_hle(uint32_t nid);
void producer_admission_leave(producer_admission_scope *scope);
void producer_admission_hle_leave(producer_admission_scope *scope);
void producer_admission_stage(unsigned stage);
void producer_admission_observer(int active);
void producer_admission_memory(uint32_t address,uint32_t bytes,int kind);
uint32_t producer_admission_callback(uint32_t function,const uint32_t *arguments,int count);
uint32_t producer_admission_context(void);
uint32_t producer_admission_uid(void);
int host_wait_owns_token(void);
#define PRODUCER_ADMISSION_SCOPE(site) producer_admission_scope producer_admission_local __attribute__((cleanup(producer_admission_leave)))=producer_admission_enter(site)
#endif
