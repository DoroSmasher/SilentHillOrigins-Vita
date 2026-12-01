#ifndef SHO_A2_HOST_H
#define SHO_A2_HOST_H
#include "sho_funcs.h"
#include "guest_preemption.h"
#include <psprecomp/mem.h>
#include <psprecomp/hle.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
static inline void *a2_span(uint32_t address,unsigned bytes){
 void *p=psp_mem_ptr(address&PSP_ADDR_MASK,bytes);
 if(!p)psp_unimplemented(address,"native A2 invalid object span");
 return p;
}
static inline uint32_t a2_word(uint32_t a){return *(uint32_t*)a2_span(a,4);}
static inline float a2_float(uint32_t a){return *(float*)a2_span(a,4);}
static inline void a2_mark(uint32_t a,unsigned n){if(n)psp_mem_mark_write(a&PSP_ADDR_MASK,n);}
static inline void a2_store_word(uint32_t a,uint32_t x){*(uint32_t*)a2_span(a,4)=x;a2_mark(a,4);}
static inline void a2_store_float(uint32_t a,float x){*(float*)a2_span(a,4)=x;a2_mark(a,4);}
/* Conversion used for packed colours; define exceptional values as the PSP's
 * saturating truncation, without an undefined C float-to-integer conversion. */
static inline uint32_t a2_colour_integer(float x){
 if(isnan(x)||x>=2147483648.0f)return 0x7fffffffu;
 if(x< -2147483648.0f)return 0x80000000u;
 return (uint32_t)(int32_t)x;
}
static inline uint32_t a2_engine(uint32_t fn,const uint32_t *args,int count){
 /* Only unchanged RenderWare resource/plugin and GE/ngu emitter boundaries
  * enter guest dispatch. Native arithmetic never calls through this adapter. */
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 extern volatile uint32_t sho_prof_fn;
 const uint32_t owner=sho_prof_fn;
#endif
 const uint32_t result=psp_call_guest(fn,args,count);
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 sho_prof_fn=owner;
#endif
 return result;
}
static inline void a2_begin(uint32_t pc){
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 extern volatile uint32_t sho_prof_fn;
 extern unsigned sho_probe_budget;
 void sho_probe_slow(uint32_t);
 sho_prof_fn=pc;
 if(__builtin_expect(--sho_probe_budget==0u,0))sho_probe_slow(pc);
#endif
 GUEST_PREEMPT_CHECK(pc);
}
#endif
