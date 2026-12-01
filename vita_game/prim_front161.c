/* Front register/control walking remains on the guest token. Only this module
 * publishes owned PRIM inputs. Real backend calls run on the one consumer or
 * after an explicit serial scope has drained it. */
#include "prim_front161.h"
#include "defer208.h"
#if defined(__vita__)||defined(SHO_DEFER208_LINKED)
#define DEFER208_FLUSH() do{if(sho_defer208_pending)sho_defer208_materialize_all();}while(0)
#else
#define DEFER208_FLUSH() do{}while(0)
#endif
#include "prim_executor161.h"
#include <psprecomp/hle.h>
#include <psprecomp/os.h>
#include <stdlib.h>
#include <stdio.h>
/* Claude 195: bank bytes are the fallback copy when span186 refuses a span.
 * Measured published high water (c94, hospital/town/apartment/motel, both
 * laps): 491,456 bytes, 337 spans, 441 records. 2 MiB per bank keeps 4x
 * margin; a full bank makes the capture fail, which rolls back and takes the
 * existing serial path (rejected counter), never drops geometry. Was 16 MiB. */
enum {PRIM161_RECORDS=512,PRIM161_RANGES=4096,PRIM161_BYTES=2*1024*1024};
static sho_prim161_queue front161;
static sho_span186_store spans186;
static const psp_render_backend *actual161;
static psp_render_backend proxy161;
static int enabled161,collecting161;
static void (*publish161)(sho_prim161_batch,uint64_t);
static void (*wait161)(void);
static struct {uint64_t calls,vertices,rejected,capture_ns,copied,reused,publishes,serial_scopes,drains,presentations,transfers,control_finishes;} stats161;
static struct {const char *caller;int line;uint64_t calls,ns;} drains161[24];
static unsigned drain_sites161;static uint64_t drain_overflow161;
static void no_scope161(void){}
static void no_target161(uint32_t a,uint32_t stride,int fmt){(void)a;(void)stride;(void)fmt;}
static void no_scissor161(int a,int b,int c,int d){(void)a;(void)b;(void)c;(void)d;}
static void no_texture161(const psp_tex_state *t){(void)t;}
static void no_clut161(uint32_t a,int f,int s,int m,int b){(void)a;(void)f;(void)s;(void)m;(void)b;}
static void no_depth161(int e,int f,int w){(void)e;(void)f;(void)w;}
static void no_depth_buffer(uint32_t a,uint32_t s){(void)a;(void)s;}
static void no_blend161(const psp_blend_state *b){(void)b;}
static void no_fog161(int e,uint32_t c){(void)e;(void)c;}
/* Claude 194: occupancy of each published input bank (bytes copied into the
 * bank, spans, records), per report interval and for the session. Sizing
 * evidence for PRIM161_BYTES/RANGES/RECORDS; nothing here changes capture. */
static struct {uint32_t used,spans,records;} high161,life161;
static void publish_bank161(void *host,sho_prim161_batch batch){
 if(batch.bank->used>high161.used)high161.used=batch.bank->used;
 if(batch.bank->span_count>high161.spans)high161.spans=batch.bank->span_count;
 if(batch.count>high161.records)high161.records=batch.count;
 if(high161.used>life161.used)life161.used=high161.used;
 if(high161.spans>life161.spans)life161.spans=high161.spans;
 if(high161.records>life161.records)life161.records=high161.records;
 (void)host;uint64_t first=sho_mem161_reserve(SHO_PRIM161_STAMPS);
 if(!first){fprintf(stderr,"FATAL PRIM161 stamp reservation\n");abort();}
 stats161.publishes++;publish161(batch,first);
}
static void wait_bank161(void *host){(void)host;wait161();}
static void publish_front161(void){
 if(sho_prim161_queue_publish(&front161)<0){fprintf(stderr,"FATAL PRIM161 input queue\n");abort();}
}
static void finish_front161(void){
 /* An already published batch closes its list in order. Empty/repeated
    FINISH needs no new job, fence or immediate join. */
 if(!front161.count)return;
 sho_prim161_record *last=front161.records[front161.producer]+front161.count-1;
 if(last->primitive==SHO_PRIM161_FINISH)return;
 sho_prim161_record *r=sho_prim161_queue_record(&front161);
 if(!r){publish_front161();return;}
 memset(r,0,sizeof *r);r->primitive=SHO_PRIM161_FINISH;sho_prim161_queue_commit(&front161);
}
int sho_prim161_front_init(const psp_render_backend *backend,void (*publish)(sho_prim161_batch,uint64_t),void (*wait)(void)){
 if(!backend||!publish||!wait||!sho_mem161_ready())return 0;
 if(psp_ge_state_size()!=sho_prim161_executor_state_size()||psp_ge_state_size()>SHO_PRIM161_STATE_BYTES)return 0;
 for(unsigned i=0;i<2;i++){
  front161.banks[i].bytes=malloc(PRIM161_BYTES);
  front161.banks[i].spans=calloc(PRIM161_RANGES,sizeof(sho_prim161_span));
  front161.records[i]=calloc(PRIM161_RECORDS,sizeof(sho_prim161_record));
  if(!front161.banks[i].bytes||!front161.banks[i].spans||!front161.records[i])goto refused;
  front161.banks[i].capacity=PRIM161_BYTES;front161.banks[i].span_capacity=PRIM161_RANGES;
 }
 /* Claude 195: 16 MiB, was 32. c94 live bytes per frame 2.7 MB (max 4.7),
  * per 30 frames 6.4 MB (median); eviction now takes the oldest first. */
 spans186.limit=16u*1024*1024;
 for(unsigned i=0;i<2;i++)front161.banks[i].store=&spans186;
 actual161=backend;publish161=publish;wait161=wait;
 front161.record_capacity=PRIM161_RECORDS;front161.publish=publish_bank161;front161.wait=wait_bank161;
 proxy161=*backend;
 proxy161.set_target=no_target161;proxy161.set_scissor=no_scissor161;proxy161.set_texture=no_texture161;
 proxy161.set_clut=no_clut161;proxy161.set_depth=no_depth161;proxy161.set_blend=no_blend161;proxy161.set_fog=no_fog161;
 proxy161.set_depth_buffer=no_depth_buffer;
 proxy161.begin_list=proxy161.end_list=no_scope161;proxy161.finish=finish_front161;
 enabled161=1;
 fprintf(stderr,"PRIM161 FRONT READY enabled=1 input_banks=2 records=%u RAM_bank_bytes=%u real_PRIM_preparation=1 control_walk_serial=1\n",PRIM161_RECORDS,PRIM161_BYTES);
 return 1;
refused:
 for(unsigned i=0;i<2;i++){free(front161.banks[i].bytes);free(front161.banks[i].spans);free(front161.records[i]);}
 memset(&front161,0,sizeof front161);return 0;
}
int sho_prim161_front_enabled(void){return enabled161;}
uint64_t sho_prim161_front_result_ticket(void){
 return enabled161&&front161.pending&&!front161.count?front161.next_ticket:0;
}
uint64_t sho_prim161_front_collecting_ticket(void){
 return enabled161&&front161.count?front161.next_ticket:0;
}
int sho_prim161_front_begin(void){
 int previous=collecting161;if(enabled161)collecting161=1;return previous;
}
void sho_prim161_front_end(int previous){
 if(enabled161&&!previous){collecting161=0;}
 else collecting161=previous;
}
const psp_render_backend *sho_prim161_front_backend(void){return collecting161?&proxy161:psp_render_current();}
int sho_prim161_front_submit(unsigned primitive,unsigned count){
 /* Claude 208: a direct (uncaptured) draw reads guest RAM: deferred bytes first */
 if(!collecting161){DEFER208_FLUSH();return 0;}
 uint64_t at=psp_os_mono_ns();
 sho_prim161_record *r=sho_prim161_queue_record(&front161);
 if(!r){publish_front161();r=sho_prim161_queue_record(&front161);}
 sho_prim161_bank *bank=front161.banks+front161.producer;
 sho_prim161_checkpoint checkpoint=sho_prim161_checkpoint_take(bank);
 if(!sho_ge_capture161(bank,r,primitive,count)){
  sho_prim161_rollback(bank,checkpoint);stats161.rejected++;stats161.capture_ns+=psp_os_mono_ns()-at;
  DEFER208_FLUSH();   /* Claude 208: the draw now reads RAM */
  return 0;
 }
 stats161.copied+=bank->copied_bytes-checkpoint.copied_bytes;
 stats161.reused+=bank->reused_bytes-checkpoint.reused_bytes;
 sho_prim161_queue_commit(&front161);stats161.calls++;stats161.vertices+=count;
 if(primitive==SHO_PRIM161_TRANSFER)stats161.transfers++;
 stats161.capture_ns+=psp_os_mono_ns()-at;return 1;
}
int sho_prim161_front_control_finish(void){
 if(!enabled161)return 0;
 /* FINISH callbacks notify guest code about control-list completion. RAM
    inputs are already owned; merely entering that callback needs no pixels.
    Keep FINISH in the frame bank. Publishing geometry here would make the
    following PRESENT-only publication wait for that geometry's ticket.
    Frame presentation publishes geometry+FINISH+PRESENT together. Real
    pixel access, serial fallback and capacity pressure can still publish
    and fence earlier when needed. */
 stats161.control_finishes++;finish_front161();return 1;
}
static uint64_t drain220_calls,drain220_ns;   /* Claude 220 */
void sho_prim161_front_drain_at(const char *caller,int line){
 if(!enabled161)return;
 uint64_t at=psp_os_mono_ns();
 stats161.drains++;publish_front161();sho_prim161_queue_wait(&front161);
 /* A serial fallback may have used the legacy resolved-packet handoff. */
 wait161();
 unsigned i;for(i=0;i<drain_sites161;i++)
  if(drains161[i].line==line&&!strcmp(drains161[i].caller,caller))break;
 if(i==drain_sites161&&i<24){drain_sites161++;drains161[i].caller=caller;drains161[i].line=line;}
 const uint64_t took=psp_os_mono_ns()-at;drain220_calls++;drain220_ns+=took;
 if(i<24){drains161[i].calls++;drains161[i].ns+=took;}
 else drain_overflow161++;
}
void (sho_prim161_front_drain)(void){sho_prim161_front_drain_at("legacy",0);}
int sho_prim161_front_present(const sho_prim161_present *present){
 if(!enabled161)return 0;
 sho_prim161_record *r=sho_prim161_queue_record(&front161);
 if(!r){publish_front161();r=sho_prim161_queue_record(&front161);}
 memset(r,0,sizeof *r);r->primitive=SHO_PRIM161_PRESENT;
 r->state_bytes=sizeof *present;memcpy(r->state,present,sizeof *present);
 sho_prim161_queue_commit(&front161);stats161.presentations++;spans186.frame++;publish_front161();return 1;
}
int sho_prim161_front_light(const void *light,unsigned bytes){
 if(!enabled161||!light||!bytes||bytes>SHO_PRIM161_STATE_BYTES)return 0;
 sho_prim161_record *r=sho_prim161_queue_record(&front161);
 if(!r){publish_front161();r=sho_prim161_queue_record(&front161);}
 memset(r,0,sizeof *r);r->primitive=SHO_PRIM161_LIGHT;
 r->state_bytes=bytes;memcpy(r->state,light,bytes);
 sho_prim161_queue_commit(&front161);return 1;
}
/* Claude 220. Written only on CPU0; the report reads integers (a slot's
   reason is stored before the count that publishes it) and resets counts. */
unsigned sho_serial220_reason;
static struct {unsigned reason;uint64_t calls,ns;} serial220[24];
static unsigned serial220_n;
static uint64_t serial220_overflow;
int sho_prim161_serial_begin(void){
 const unsigned reason=sho_serial220_reason;sho_serial220_reason=0;
 if(!collecting161)return 0;
 const uint64_t at=psp_os_mono_ns();
 sho_prim161_front_drain();collecting161=0;stats161.serial_scopes++;
 psp_ge_sync_backend();
 unsigned i;for(i=0;i<serial220_n;i++)if(serial220[i].reason==reason)break;
 if(i==serial220_n&&i<24){serial220[i].reason=reason;serial220[i].calls=serial220[i].ns=0;__sync_synchronize();serial220_n++;}
 if(i<24){serial220[i].calls++;serial220[i].ns+=psp_os_mono_ns()-at;}else serial220_overflow++;
 return 1;
}
void sho_prim161_report220(unsigned long long frame){
 static uint64_t seen_calls[24],seen_ns[24];
 fprintf(stderr,"PERF SERIAL220 frame=%llu drains=%llu drain_ms=%.3f overflow=%llu",frame,(unsigned long long)drain220_calls,drain220_ns/1e6,(unsigned long long)serial220_overflow);
 drain220_calls=drain220_ns=0;serial220_overflow=0;
 const unsigned n=serial220_n;
 for(unsigned i=0;i<n;i++){const uint64_t c=serial220[i].calls,t=serial220[i].ns;
  if(c!=seen_calls[i])fprintf(stderr," r%03X=%llu/%.3f",serial220[i].reason,(unsigned long long)(c-seen_calls[i]),(t-seen_ns[i])/1e6);
  seen_calls[i]=c;seen_ns[i]=t;}
 fprintf(stderr," units=calls/ms includes_join=1\n");
 static uint64_t site_calls[24],site_ns[24];
 const unsigned m=drain_sites161<24?drain_sites161:24;
 fprintf(stderr,"PERF DRAIN220 frame=%llu",frame);
 for(unsigned i=0;i<m;i++){const char *c=drains161[i].caller;if(!c)continue;const uint64_t k=drains161[i].calls,t=drains161[i].ns;
  if(k<site_calls[i]){site_calls[i]=site_ns[i]=0;}
  if(k!=site_calls[i])fprintf(stderr," %s:%d=%llu/%.3f",c,drains161[i].line,(unsigned long long)(k-site_calls[i]),(t-site_ns[i])/1e6);
  site_calls[i]=k;site_ns[i]=t;}
 fprintf(stderr,"\n");
}
void sho_prim161_serial_end(int restore){if(restore)collecting161=1;}
void sho_prim161_front_report(uint64_t frame){
 sho_prim161_front_drain();
 fprintf(stderr,"PERF PRIM161_FRONT frame=%llu calls=%llu vertices=%llu rejected=%llu capture_ms=%.3f copied_bytes=%llu reused_bytes=%llu publications=%llu serial_scopes=%llu drains=%llu async_presentations=%llu transfers=%llu control_finishes=%llu enabled=%d bank_used_max=%u bank_spans_max=%u bank_records_max=%u life_used_max=%u life_spans_max=%u life_records_max=%u bank_bytes=%u\n",
  (unsigned long long)frame,(unsigned long long)stats161.calls,(unsigned long long)stats161.vertices,(unsigned long long)stats161.rejected,
  stats161.capture_ns/1e6,(unsigned long long)stats161.copied,(unsigned long long)stats161.reused,
  (unsigned long long)stats161.publishes,(unsigned long long)stats161.serial_scopes,(unsigned long long)stats161.drains,
  (unsigned long long)stats161.presentations,(unsigned long long)stats161.transfers,(unsigned long long)stats161.control_finishes,enabled161,
  high161.used,high161.spans,high161.records,life161.used,life161.spans,life161.records,(unsigned)PRIM161_BYTES);
 memset(&high161,0,sizeof high161);
 for(unsigned i=0;i<drain_sites161;i++)
  fprintf(stderr,"PERF PRIM161_DRAIN frame=%llu caller=%s line=%d calls=%llu wall_ms=%.3f includes_join=1\n",
   (unsigned long long)frame,drains161[i].caller,drains161[i].line,
   (unsigned long long)drains161[i].calls,drains161[i].ns/1e6);
 if(drain_overflow161)fprintf(stderr,"PERF PRIM161_DRAIN_OVERFLOW frame=%llu calls=%llu\n",(unsigned long long)frame,(unsigned long long)drain_overflow161);
 memset(drains161,0,sizeof drains161);drain_sites161=0;drain_overflow161=0;
 memset(&stats161,0,sizeof stats161);
}

void sho_prim161_store_report186(uint64_t frame){
 {extern void sho_visibility_report(unsigned long long) __attribute__((weak));if(sho_visibility_report)sho_visibility_report((unsigned long long)frame);}
 {extern void sho_point_transform_report(unsigned long long) __attribute__((weak));if(sho_point_transform_report)sho_point_transform_report((unsigned long long)frame);}
 /* Claude 194: resident bytes by age (store frames since the last hit or
  * copy): live within 1, 30 and 300 presented frames, and older. Read-only
  * scan; ages are CPU0 stamps, so a concurrent update only shifts a bucket. */
 uint64_t live1=0,live30=0,live300=0,older=0;unsigned entries=0;
 for(unsigned i=0;i<4096;i++){const sho_span186_entry *e=spans186.entries+i;if(!e->data)continue;
  uint64_t age=spans186.frame-e->last;entries++;
  if(age<=1)live1+=e->bytes;if(age<=30)live30+=e->bytes;if(age<=300)live300+=e->bytes;else older+=e->bytes;
 }
 fprintf(stderr,"PERF SPAN186 frame=%llu hits=%llu hit_bytes=%llu misses=%llu copies=%llu copied_bytes=%llu pinned_conflicts=%llu capacity_fallbacks=%llu resident_bytes=%u peak_bytes=%u limit_bytes=%u indexed_bank=1 immutable=1 entries=%u live1_bytes=%llu live30_bytes=%llu live300_bytes=%llu older_bytes=%llu store_frame=%llu evicted_age300=%llu evicted_age30=%llu evicted_age2=%llu evicted_any=%llu\n",
 (unsigned long long)frame,(unsigned long long)spans186.hits,(unsigned long long)spans186.hit_bytes,
 (unsigned long long)spans186.misses,(unsigned long long)spans186.copies,(unsigned long long)spans186.copied_bytes,
 (unsigned long long)spans186.pinned_conflicts,(unsigned long long)spans186.capacity_fallbacks,
 spans186.used,spans186.peak,spans186.limit,entries,(unsigned long long)live1,(unsigned long long)live30,(unsigned long long)live300,(unsigned long long)older,(unsigned long long)spans186.frame,
 (unsigned long long)spans186.evicted[0],(unsigned long long)spans186.evicted[1],(unsigned long long)spans186.evicted[2],(unsigned long long)spans186.evicted[3]);
 fprintf(stderr,"PERF EVICT203 frame=%llu scans=%llu examined=%llu freed_entries=%llu freed_bytes=%llu single_classification=1 reserve_max_bytes=262144 limit_bytes=%u\n",
 (unsigned long long)frame,(unsigned long long)spans186.reclaim_scans,
 (unsigned long long)spans186.reclaim_examined,(unsigned long long)spans186.reclaim_entries,
 (unsigned long long)spans186.reclaim_bytes,spans186.limit);
 spans186.reclaim_scans=spans186.reclaim_examined=spans186.reclaim_entries=spans186.reclaim_bytes=0;
 memset(spans186.evicted,0,sizeof spans186.evicted);
 spans186.hits=spans186.hit_bytes=spans186.misses=spans186.copies=spans186.copied_bytes=spans186.pinned_conflicts=spans186.capacity_fallbacks=0;
}
