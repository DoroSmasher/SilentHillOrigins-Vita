"""Debug reset defaults, without changing retail predicates or zone queues."""

HELPER = r'''
#include "debug_story_defaults.inc"
static void origins_debug_initialize_story_conditions(void){
 /* Dictionary APIs hash each temporary name synchronously (088F7D0C and
  * 088F7BB8 -> 0889BD24). No pointer to this scratch name is retained. */
 const uint32_t root=psp_call_guest(0x088F84F8u,NULL,0);
 const uint32_t group_args[]={root,psp_read32(0x089EEDE8u),1};
 const uint32_t group=root?psp_call_guest(0x088F8004u,group_args,3):0;
 if(!group){fprintf(stderr,"DEBUG story_defaults failed=DataTriggers_group\n");return;}
 unsigned seeded=0,preserved=0;
 for(unsigned i=0;i<DEBUG_STORY_KEY_COUNT;i++){
  const char *key=debug_story_keys[i];const size_t bytes=strlen(key)+1;
  if(bytes>0x8000u){fprintf(stderr,"STOP debug_story_key_overflow\n");exit(41);}
  const uint32_t name=arena+0x8000u;
  psp_mem_write_block(name,key,bytes);
  const uint32_t find_args[]={group,name,1};
  if(psp_call_guest(0x088F7D0Cu,find_args,3)){preserved++;continue;}
  const uint32_t set_args[]={group,name,0};
  psp_call_guest(0x088F7BB8u,set_args,3);seeded++;
 }
 fprintf(stderr,"DEBUG story_defaults keys=%u seeded=%u preserved=%u source=retail_boolean_conditions existing_values_unchanged=1\n",
  (unsigned)DEBUG_STORY_KEY_COUNT,seeded,preserved);
}
'''

def prepare(body):
    anchor='uint32_t args[]={arena};psp_call_guest(0x088F7014,args,1);'
    assert body.count(anchor) == 1
    return body.replace(anchor, anchor+'\n   origins_debug_initialize_story_conditions();', 1)
