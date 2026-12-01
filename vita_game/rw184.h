#ifndef SHO_RW184_H
#define SHO_RW184_H
#include <stdint.h>
typedef struct {uint32_t previous;} sho_rw184_scope;
uint32_t sho_rw184_enter(uint32_t source);
void sho_rw184_leave(sho_rw184_scope *scope);
void sho_rw184_note(uint32_t packet,const uint32_t words[6]);
uint32_t sho_rw184_claim(uint32_t command,unsigned primitive,unsigned count,uint32_t vtype,uint32_t vertex);
void sho_rw184_report(unsigned long long frame);
#endif
