/* Conservative attachment liveness for the capture replay, not guest memory. */
#ifndef SHO_PASS_PLAN_H
#define SHO_PASS_PLAN_H
#include "capture.h"
#include <limits.h>
#include <string.h>
enum {SHO_PLAN_MAX=2048};
typedef struct {unsigned target,first,end,reads_ds,discard_ds,load_ds,store_ds,color_version,color_consumers;} sho_pass;
typedef struct {unsigned count,map[SHO_PLAN_MAX];sho_pass passes[SHO_PLAN_MAX];} sho_pass_plan;
static int sho_draw_reads_ds(const sg_draw *d){return d->stencil||(d->z_test&&(d->z_func&7)!=1);}
static int sho_plan_passes(sho_pass_plan *p,const sg_draw *const *records,unsigned count,int shadow){
 if(count>SHO_PLAN_MAX)return 0;
 memset(p,0,sizeof *p);for(unsigned i=0;i<count;i++)p->map[i]=UINT_MAX;
 unsigned current=UINT_MAX;
 for(unsigned i=0;i<count;i++){
  const sg_draw *d=records[i];
  if(!d){current=UINT_MAX;continue;}
  if(d->target==SG_SHADOW&&!shadow)continue;
  if(current==UINT_MAX||p->passes[current].target!=d->target){
   if(p->count==SHO_PLAN_MAX)return 0;
   current=p->count++;p->passes[current]=(sho_pass){.target=d->target,.first=i,.end=i};
  }
  p->map[i]=current;p->passes[current].end=i;
  p->passes[current].reads_ds|=sho_draw_reads_ds(d);
 }
 for(unsigned i=0;i<p->count;i++){
  sho_pass *a=&p->passes[i];int later=0;
  /* Retain writes even across unknown overwrite/clear patterns if a later
   * target use tests DS. Conservative: do not try to prove full overwrites. */
  for(unsigned j=i+1;j<p->count;j++)if(p->passes[j].target==a->target&&p->passes[j].reads_ds)later=1;
  a->discard_ds=!a->reads_ds&&!later;
  a->store_ds=!a->discard_ds&&later;
  unsigned previous=UINT_MAX;
  for(unsigned j=0;j<i;j++)if(p->passes[j].target==a->target){previous=j;a->color_version++;}
  a->color_version++;
  a->load_ds=!a->discard_ds&&previous!=UINT_MAX;
  /* Read-only DS is conservatively retained across unproven partial writes.
   * Captured aliases are immutable snapshots, not dynamic CPU consumers. */
  for(unsigned j=a->end+1;j<count;j++)if(records[j]){
   const sg_draw *d=records[j];
   if(d->target==a->target)break;
   if((d->tex_enable&&d->texture_addr==a->target)||(a->target==SG_SHADOW&&d->light&&d->shadows&&shadow))a->color_consumers++;
  }
 }
 return 1;
}
#endif
