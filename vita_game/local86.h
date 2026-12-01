#ifndef SHO_LOCAL86_H
#define SHO_LOCAL86_H
#include "local85.h"
extern uint32_t sho_local86_reasons[9];
void sho_local86_reject(uint32_t address,unsigned bytes,int write,uint32_t base,uint32_t size);
#endif
