#ifndef SHO_CODEGEN_LOCKSTEP_H
#define SHO_CODEGEN_LOCKSTEP_H
#include <stdint.h>
#include <stdio.h>
void lockstep_initialize(void);
void lockstep_hle(uint32_t nid);
void lockstep_ge(uint32_t address,uint32_t word);
void lockstep_frame(void);
void lockstep_stage(unsigned stage);
uint32_t lockstep_pad(uint32_t buttons,uint32_t poll);
uint64_t lockstep_hash(const void *bytes,uint32_t count,uint64_t seed);
uint64_t lockstep_threads(FILE *dump);
#endif
