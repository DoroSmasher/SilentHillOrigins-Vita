#ifndef SHO_DIAGNOSTIC202_H
#define SHO_DIAGNOSTIC202_H
#include <math.h>
/* 01.97: only the state observed in every selected truck draw. Other
 * alpha functions, references or masks retain diagnostic202's exact fallback. */
static inline int sho_alpha203_supported(int func,int ref,int mask){return func==6&&ref==128&&mask==255;}
/* Semantic identity, not the run-dependent interned key474. */
static inline int sho_diagnostic202_selected(unsigned target,unsigned model,unsigned normal,unsigned state,int consumer){
 return consumer&&target==0x0404c000u&&(model==2||model==4)&&normal==2&&state==0x4851au;
}
#endif
