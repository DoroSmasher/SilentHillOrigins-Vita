/* Semantic pipeline selection/execution. Nodes and resource callbacks remain
 * engine-owned and run in exactly the original order. */
#include "a2_host.h"

static uint32_t call_pipeline_engine(uint32_t function,const uint32_t *arguments,unsigned count){
 const uint32_t saved_return=r_ra;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 extern volatile uint32_t sho_prof_fn;const uint32_t owner=sho_prof_fn;
#endif
 for(unsigned i=0;i<count;i++)psp_cpu.r[4+i]=arguments[i];
 r_ra=0;psp_dispatch(function);const uint32_t result=r_v0;r_ra=saved_return;
#ifdef PSPRECOMP_VITA_NATIVE_SYNC
 sho_prof_fn=owner;
#endif
 return result;
}

static uint32_t execute_selected_pipeline(uint32_t pipeline,uint32_t object){
 uint32_t resources=a2_word(0x08cf8e3cu);
 if(a2_word(resources+0x18))call_pipeline_engine(0x0898fe00u,&resources,1);
 a2_store_word(0x08d8d440u,1);
 a2_store_word(0x08d8d438u,pipeline);
 a2_store_word(0x08d8d448u,object);
 a2_store_word(0x08d8d44cu,a2_word(0x08cf8e3cu));
 const uint32_t node=a2_word(pipeline+8);
 a2_store_word(pipeline+0x10,0);
 const uint32_t callback=a2_word(a2_word(node)+4),args[]={node,0x08d8d448u};
 if(!call_pipeline_engine(callback,args,2))a2_store_word(0x08d8d440u,0);
 if(a2_word(pipeline+0x10)>1){
  const uint32_t entry=a2_word(pipeline+0x14);
  a2_store_word(pipeline+0x10,2);call_pipeline_engine(0x0898c170u,&entry,1);
 }
 const int success=a2_word(0x08d8d440u)!=0;
 a2_store_word(0x08d8d438u,0);a2_store_word(0x08d8d448u,0);a2_store_word(0x08d8d44cu,0);
 return success?object:0;
}

void sho_attach_object_to_selected_pipeline(void){
 const uint32_t object=r_a0;a2_begin(0x0895a32cu);
 uint32_t pipeline=a2_word(object+0x6c);
 if(!pipeline)pipeline=a2_word(a2_word(0x08cf8634u)+a2_word(0x08d8d468u)+0x3c);
 r_v0=execute_selected_pipeline(pipeline,object);
}
