#include "prim_executor161.h"
#include <stdio.h>
#include <stdlib.h>
static _Thread_local const sho_prim161_view *owned161_view;
static void ownership_error(uint32_t address,uint32_t bytes,const char *kind){
 fprintf(stderr,"FATAL PRIM161 uncaptured_%s address=%08X bytes=%u\n",kind,address,bytes);
 if(owned161_view&&owned161_view->bank&&owned161_view->record){
  const sho_prim161_record *r=owned161_view->record;
  fprintf(stderr,"PRIM161 FAILURE pc=%08X primitive=%u count=%u spans=%u\n",r->pc,r->primitive,r->count,r->spans);
  for(unsigned i=0;i<r->spans&&i<SHO_PRIM161_SPANS;i++){
   unsigned ref=r->refs[i];if(ref>=owned161_view->bank->span_count)break;
   const sho_prim161_span *s=&owned161_view->bank->spans[ref];
   fprintf(stderr,"PRIM161 FAILURE span=%u address=%08X bytes=%u generation=%llu\n",i,s->address,s->bytes,(unsigned long long)s->generation);
  }
 }
 fflush(stderr);
 abort();
}
void sho_prim161_view_bind(const sho_prim161_view *view){owned161_view=view;}
static const sho_prim161_view *view161(void){
 if(!owned161_view||!owned161_view->bank||!owned161_view->record){
  ownership_error(0,0,"view");
 }
 return owned161_view;
}
static int vram161(uint32_t address,uint32_t bytes){
 uint32_t a=address&SHO_PRIM161_ADDR_MASK;
 return a>=0x04000000u&&(uint64_t)a+bytes<=UINT64_C(0x04200000);
}
const psp_render_backend *sho_prim161_backend(void){
 const sho_prim161_view *v=view161();
 if(!v->backend)ownership_error(0,0,"backend");return v->backend;
}
void *sho_prim161_ptr(uint32_t address,uint32_t bytes){
 const sho_prim161_view *v=view161();
 if(!bytes)ownership_error(address,bytes,"empty_span");
 if(vram161(address,bytes)&&v->vram_ptr){
  void *p=v->vram_ptr(address,bytes);if(!p)ownership_error(address,bytes,"VRAM_lease");return p;
 }
 const void *p=sho_prim161_read(v->bank,v->record,address,bytes);
 if(!p)ownership_error(address,bytes,"span");
 return (void*)p; /* Legacy decoders use a mutable signature for read borrows. */
}
const void *sho_prim161_read_ptr(uint32_t address,uint32_t bytes){return sho_prim161_ptr(address,bytes);}
uint32_t sho_prim161_mapped_span(uint32_t address){
 const sho_prim161_view *v=view161();uint32_t a=address&SHO_PRIM161_ADDR_MASK;
 if(vram161(a,1)&&v->vram_ptr)return 0x04200000u-a;
 const sho_prim161_span *s=sho_prim161_find(v->bank,v->record,a,1);
 uint32_t available=s?s->bytes-(a-s->address):0;
 /* A short vertex/previous-mip capture can overlap a longer texture borrow.
  * ptr(address,n) selects a span that covers n; mapped_span must advertise
  * the largest such contiguous borrow, not merely the first matching byte. */
 if(s)for(unsigned i=0;i<v->record->spans;i++){
  unsigned ref=v->record->refs[i];if(ref>=v->bank->span_count)continue;
  const sho_prim161_span *next=v->bank->spans+ref;
  if(a<next->address||(uint64_t)a>=(uint64_t)next->address+next->bytes)continue;
  if(!next->owned&&!next->external&&(next->offset>v->bank->used||next->bytes>v->bank->used-next->offset))continue;
  uint32_t remaining=next->bytes-(a-next->address);if(remaining>available)available=remaining;
 }
 return available;
}
uint64_t sho_prim161_write_serial(void){const sho_prim161_view *v=view161();return v->serial_now?v->serial_now():v->serial;}
uint64_t sho_prim161_range_generation(uint32_t address,uint32_t bytes){
 const sho_prim161_view *v=view161();uint64_t generation=0;
 if(!bytes)return 0;
 /* Texture validation uses a conservative envelope, not a pointer borrow.
  * The ordinary memory backend skips its unmapped tail at VRAM's end.
  * Only query the mapped VRAM piece under this consumer's lease. Never
  * delegate a huge envelope that could reach live guest RAM. Actual reads,
  * writes and mapped_span keep their strict contiguous physical bounds. */
 uint32_t a=address&SHO_PRIM161_ADDR_MASK;
 if(a>=0x04000000u&&a<0x04200000u&&v->vram_generation){
  uint32_t mapped=0x04200000u-a;
  return v->vram_generation(a,bytes<mapped?bytes:mapped);
 }
 if(!sho_prim161_generation(v->bank,v->record,address,bytes,&generation))ownership_error(address,bytes,"generation");
 return generation;
}
void sho_prim161_mark_write(uint32_t address,uint32_t bytes){
 const sho_prim161_view *v=view161();
 if(!bytes)return;
 if(!vram161(address,bytes)||!v->vram_mark)ownership_error(address,bytes,"write");
 v->vram_mark(address,bytes);
}
#define OWNED161_READ(type,name) type name(uint32_t address){ \
 type value;memcpy(&value,sho_prim161_read_ptr(address,sizeof value),sizeof value);return value;}
OWNED161_READ(uint8_t,sho_prim161_read8)
OWNED161_READ(uint16_t,sho_prim161_read16)
OWNED161_READ(uint32_t,sho_prim161_read32)
OWNED161_READ(float,sho_prim161_read_f32)
#define OWNED161_WRITE(type,name) void name(uint32_t address,type value){ \
 if(!vram161(address,sizeof value))ownership_error(address,sizeof value,"store"); \
 memcpy(sho_prim161_ptr(address,sizeof value),&value,sizeof value);sho_prim161_mark_write(address,sizeof value);}
OWNED161_WRITE(uint8_t,sho_prim161_write8)
OWNED161_WRITE(uint16_t,sho_prim161_write16)
OWNED161_WRITE(uint32_t,sho_prim161_write32)
OWNED161_WRITE(float,sho_prim161_write_f32)
