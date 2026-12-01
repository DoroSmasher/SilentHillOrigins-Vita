#ifndef SAS_RESULT_TRACE_H
#define SAS_RESULT_TRACE_H
#include <stdint.h>
typedef struct {
 uint32_t nid,uid,args[8];
 uint64_t start,park;
 unsigned stage;
 int active;
} sas_result_call;
sas_result_call sas_result_begin(uint32_t nid,const char *name);
void sas_result_end(const sas_result_call *call);
void sas_result_stage(unsigned stage);
#endif
