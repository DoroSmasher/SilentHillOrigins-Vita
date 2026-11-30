/* Debug-reset map events must observe the completed ZoneActivate state.
 * Guest execution holds the guest token; this queue has one guest owner.
 * Ordinary transitions never arm this transaction. */
#include "debug_map_activation.h"
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/hle.h>
#include <stdio.h>
#include <stdlib.h>
typedef struct map_event {
 struct map_event *next;
 uint32_t manager,item,kind;
} map_event;
static map_event *head,*tail;
static unsigned armed,depth,queued,applied,cancelled;
static void fail(const char *why){fprintf(stderr,"STOP debug_map_activation %s\n",why);abort();}
void sho_debug_map_arm(void){
 if(depth||head)fail("reset_during_activation");
 armed=1;
}
int sho_debug_map_begin(void){
 if(!armed&&!depth)return 0;
 armed=0;depth++;return 1;
}
int sho_debug_map_defer(uint32_t manager,uint32_t item){
 if(!depth)return 0;
 map_event *event=malloc(sizeof *event);
 if(!event)fail("allocation_failed");
 *event=(map_event){NULL,manager,item,psp_read32(item+0xbc)};
 if(tail)tail->next=event;else head=event;
 tail=event;queued++;return 1;
}
void sho_debug_map_destroy(uint32_t item){
 map_event **link=&head;tail=NULL;
 while(*link){
  map_event *event=*link;
  if(event->item==item){*link=event->next;free(event);cancelled++;}
  else {tail=event;link=&event->next;}
 }
}
void sho_debug_map_end(int entered){
 if(!entered)return;
 if(!depth)fail("unbalanced_activation");
 if(--depth)return;
 while(head){
  map_event *event=head;head=event->next;if(!head)tail=NULL;
  /* CMapItem's handler already selected +BC at event time. Preserve each
   * event's selection, and the final selection left by all original sends. */
  const uint32_t final_kind=psp_read32(event->item+0xbc);
  psp_write32(event->item+0xbc,event->kind);
  const uint32_t args[]={event->manager,event->item};
  psp_call_guest(0x08891CFCu,args,2);
  psp_write32(event->item+0xbc,final_kind);
  free(event);applied++;
 }
 fprintf(stderr,"DEBUG map_activation queued=%u applied=%u destroyed=%u pending=0\n",queued,applied,cancelled);
 queued=applied=cancelled=0;
}
