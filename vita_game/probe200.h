#ifndef SHO_PROBE200_H
#define SHO_PROBE200_H
#include <stdint.h>
#include <string.h>
#define SHO_PROBE201_PASSES 16u
#define SHO_PROBE201_MATERIALS 8u
typedef struct {unsigned key,normal,state,kind,calls,vertices;} sho_probe201_material;
typedef struct {
 volatile unsigned *word[2];unsigned value[2],known,ready;
 uint64_t pending[2],seen[2],submit,sequence;
 uint32_t target;int site;unsigned w,h,tiles,ds,calls,vertices,count,overflow;
 sho_probe201_material material[SHO_PROBE201_MATERIALS];
} sho_probe201_pass;
static inline void sho_probe201_observe(sho_probe201_pass *p,uint64_t now){
 for(unsigned i=0;i<2;i++)if((p->known&(1u<<i))&&!(p->ready&(1u<<i))){
  if(*p->word[i]>=p->value[i]){p->seen[i]=now;p->ready|=1u<<i;}else p->pending[i]=now;
 }
}
static inline void sho_probe201_material_add(sho_probe201_pass *p,unsigned key,unsigned normal,unsigned state,unsigned kind,unsigned vertices){
 p->calls++;p->vertices+=vertices;
 unsigned i=0;for(;i<p->count;i++)if(p->material[i].key==key&&p->material[i].kind==kind)break;
 if(i==p->count){if(i==SHO_PROBE201_MATERIALS){p->overflow++;return;}p->material[i]=(sho_probe201_material){key,normal,state,kind,0,0};p->count++;}
 p->material[i].calls++;p->material[i].vertices+=vertices;
}
/* Fixed notification words increase during play. A newer generation proves
 * an old one completed; observation bounds are not GPU timestamps. */
typedef struct {
 volatile unsigned *word[4];unsigned value[4],known,ready;
 uint64_t pending[4],seen[4],last_observation,max_gap;
 uint64_t producer_submit,copy_begin,copy_end;
 uint32_t source;int site;
 unsigned passes;sho_probe201_pass pass[SHO_PROBE201_PASSES];
} sho_probe200_trace;
static inline void sho_probe200_observe(sho_probe200_trace *t,uint64_t now){
 if(t->last_observation&&now-t->last_observation>t->max_gap)t->max_gap=now-t->last_observation;
 t->last_observation=now;
 for(unsigned i=0;i<4;i++)if((t->known&(1u<<i))&&!(t->ready&(1u<<i))){
  if(*t->word[i]>=t->value[i]){t->seen[i]=now;t->ready|=1u<<i;}
  else t->pending[i]=now;
 }
 for(unsigned i=0;i<t->passes;i++)sho_probe201_observe(t->pass+i,now);
}
#endif
