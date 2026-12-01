#ifndef SHO_TOKEN_CONTRACT_TRACE_H
#define SHO_TOKEN_CONTRACT_TRACE_H
#include <stdint.h>
typedef struct {uint32_t uid,nid,args[8],result[2];uint64_t sequence,start,end;} token_contract_call;
token_contract_call token_contract_begin(uint32_t nid);
void token_contract_end(token_contract_call *call);
void token_contract_word(uint32_t list,uint32_t address,uint32_t word);
#endif
