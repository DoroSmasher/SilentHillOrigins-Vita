/* Renderer owns GXM submission. The display thread only waits for transfer
 * notifications and touches its immutable overlay and completed display copy.
 * Three slots avoid overwriting the buffer still being scanned out. */
#define PRESENT127_SLOTS 3
#define PRESENT127_PIXELS (1024u*544u)
/* SHO_FIX_PRESENT_LATE: publish switches the vertex and index banks at once, but the
 * wait for the slot's pixels and overlay moves to their first write, at the end of
 * the next frame (present127_claim). The render task used to stop there for up to
 * 27 ms with the frame already done, and the game behind it. Frames in flight do not
 * grow: ngx_async_frame_begin still waits for the frame two before. 0: wait at publish. */
#define SHO_FIX_PRESENT_LATE 1
typedef struct {
 uint32_t *pixels,*overlay;float *vertices;uint16_t *indices;
 SceUID free_sem;
 SceGxmNotification copied;
 target *source;
 unsigned generation;
 void *read_pixels193;unsigned read_pitch193,read_x193,read_y193,read_w193,read_h193;
 struct {volatile unsigned *address;unsigned value;} vertex_fences[END125_SLOTS];
 unsigned vertex_fence_count;
 unsigned y0,y1;   /* Claude 142: overlay rows drawn into this slot (HUD) */
 /* hud (Fable): GPU HUD. hud = this slot's HUD texture (GPU memory, 1024x544);
  * in that mode overlay is its exact CPU copy (never cleared), so a row is
  * uploaded only when it differs. scene_out: the frame reached pixels by a GXM
  * scene (ngx_async_show), so a HUD scene can follow it in order; hud_gpu: the
  * HUD of this frame is drawn by the GPU, the display thread leaves pixels alone. */
 uint32_t *hud;void *hud_verts;unsigned scene_out,hud_gpu,hud_synced;
} present127_slot;
/* Claude 142: rows of the current overlay touched by game_panel/game_text.
 * The HUD is a 25-row bar (plus the debug panel when open); clearing and
 * merging the whole 960x544 overlay cost ~2.2 MB of memset on the guest
 * thread and ~20 ms of the display thread on cores 1-2 every frame. */
/* Claude 89 (scale 1 experiment): the display stays 960x544 (the Vita display
 * rejected 480x272 at pitch 1024: the first CHECKed SetFrameBuf stopped the
 * game silently). The 480x272 image copied into the top-left of a pitch-1024
 * buffer is doubled in place, bottom row first; each source row is saved
 * before its two destination rows are written (row 0 overlaps itself). */
static void present89_expand2(uint32_t *p){
 static uint32_t row[480];
 for(int y=271;y>=0;y--){
  memcpy(row,p+(unsigned)y*1024u,sizeof row);
  uint32_t *d0=p+(unsigned)(2*y)*1024u,*d1=d0+1024;
  for(unsigned x=0;x<480;x++){const uint32_t q=row[x];d0[2*x]=d0[2*x+1]=d1[2*x]=d1[2*x+1]=q;}
 }
}
#include "overlay_native.h"
static int overlay142_y0=544,overlay142_y1=0;
static sho_overlay_rows overlay142_bits;   /* vrw140: every row touched, not only the bounding range (vrw_present.inc) */
static uint64_t present127_merged_rows;
static inline void overlay142_rows(int a,int b){if(a<0)a=0;if(b>544)b=544;if(a<b){if(a<overlay142_y0)overlay142_y0=a;if(b>overlay142_y1)overlay142_y1=b;sho_overlay_mark(&overlay142_bits,a,b);}}
/* hud (Fable, 2026-11-03): the HUD (FPS bar, debug menu) composited by the GPU.
 * fab51: the display thread merged the overlay rows into the GPU-written slot
 * pixels between "frame done" and SetFrameBuf, 1.86 ms per frame for the
 * 25-row bar (about half the frame rate with the ~450-row menu open), right on
 * the path from GPU completion to the flip. Now the HUD is drawn by the CPU
 * into one shared buffer (hud230_cur, the same game_panel/text raster); at
 * publish its rows are compared with the slot's CPU copy of its HUD texture and
 * only differing rows are uploaded; a scene after the frame's output scene
 * then draws the texture over rows y0..y1 of the slot (valid region up to y1),
 * replacing every pixel whose overlay value is not 0, exactly as the CPU merge
 * did (no blending), and its fragment notification becomes the slot's.
 * Frames whose output is a transfer (legacy present127_copy / copy148 / 150)
 * and scale 1 keep the CPU merge, from the slot's synced CPU copy.
 * ux0:data/sho_native/hud_gpu.txt "0": the old path; hud.txt "0": no HUD at all. */
static int hud230_on=1,hud230_requested=1,hud230_ready,hud230_mode;
static uint32_t *hud230_cur;
static uint64_t hud230_draws,hud230_rows,hud230_uploads,hud230_fallbacks,hud230_sync_us;
static int hud230_compose(present127_slot *s,unsigned a,unsigned b);   /* hud230.inc (ngx side) */
static int hud230_flag(const char *path){
 int v=0;FILE *f=fopen(path,"r");if(f){if(fscanf(f,"%d",&v)!=1)v=0;fclose(f);}return v!=0;   /* vrw283: no file = no bar (no debug bars) */
}
static uint64_t present127_clear_us;
/* Start of a frame's present (after its output is queued): the HUD buffer of
 * this frame is empty. The mode latches here, so one frame never mixes both. */
static void hud230_reset(present127_slot *s){
 uint64_t c=sceKernelGetProcessTimeWide();
 const int was=hud230_mode;hud230_mode=hud230_ready;
 if(was&&overlay142_y1>overlay142_y0)   /* rows drawn into the shared buffer since its last reset */
  memset(hud230_cur+(unsigned)overlay142_y0*1024u,0,(size_t)(overlay142_y1-overlay142_y0)*1024u*4);
 if(!hud230_mode&&s->y1>s->y0)memset(s->overlay+s->y0*1024u,0,(size_t)(s->y1-s->y0)*1024u*4);
 s->y0=s->y1=0;s->scene_out=s->hud_gpu=0;overlay142_y0=544;overlay142_y1=0;
 present127_clear_us+=sceKernelGetProcessTimeWide()-c;
}
/* Publish: rows a..b of the shared buffer into the slot's CPU copy and texture,
 * only the rows that differ. The slot is acquired: its last HUD scene is done. */
static void hud230_sync(present127_slot *s,unsigned a,unsigned b){
 if(!s->hud_synced){   /* first use in this mode: copy and texture agree (zero) */
  memset(s->overlay,0,PRESENT127_PIXELS*4);s->hud_synced=1;   /* the texture is zero since alloc_gpu_try */
 }
 for(unsigned y=a;y<b;y++){
  const uint32_t *c=hud230_cur+y*1024u;uint32_t *o=s->overlay+y*1024u;
  if(memcmp(c,o,960*4)){memcpy(o,c,960*4);memcpy(s->hud+y*1024u,c,960*4);hud230_uploads++;}
 }
}
static present127_slot present127_slots[PRESENT127_SLOTS];
static SceGxmSyncObject *present127_sync[MAX_TARGET];
static SceUID present127_work,present127_progress,present127_thread;
static unsigned present127_current;
static unsigned present127_done;
static uint64_t present127_copy_calls,present127_barriers,present195_drains;
static uint64_t present127_acquire_us,present127_barrier_us;
static uint64_t present127_slot_us,present127_preserve_us,present127_vertex_us;
static uint64_t present127_acquires,present127_vertex_drains;
static uint64_t present127_writer_us,present127_writer_waits;
static unsigned present127_worker_wait_us,present127_worker_hud_us;
static SceGxmSyncObject *present127_target_sync(target *t){
 if(!present127_enabled)return NULL;
 uintptr_t a=(uintptr_t)t,b=(uintptr_t)targets;
 if(a<b||a>=b+sizeof targets||(a-b)%sizeof *t)return NULL;
 unsigned i=(unsigned)((a-b)/sizeof *t);
 if(!present127_sync[i])CHECK(sceGxmSyncObjectCreate(&present127_sync[i]));
 return present127_sync[i];
}
static void present127_before_target_write(target *t){
 if(!present127_enabled){probe167_before_write(t,1);return;}
 for(unsigned i=0;i<PRESENT127_SLOTS;i++){
  present127_slot *s=&present127_slots[i];
  if(s->source==t&&s->generation&&*s->copied.address!=s->copied.value){
   uint64_t at=sceKernelGetProcessTimeWide();CHECK(sceGxmNotificationWait(&s->copied));
   present127_writer_us+=sceKernelGetProcessTimeWide()-at;present127_writer_waits++;
  }
 }
 probe167_before_write(t,1); /* After existing transfer fence, before BeginScene. */
}
/* Only COPY146's single, no-depth rectangle may use this proof. Both
 * rectangles must end on 32-pixel tile boundaries, so a colour tile store
 * cannot touch bytes being read by the independent transfer engine. Unknown
 * geometry, unaligned edges, metadata changes and overlap keep the old wait. */
static unsigned present193_gate;
static uint64_t present193_disjoint,present193_overlap,present193_unknown;
static void present193_before_copy(target *t,unsigned x,unsigned y,unsigned w,unsigned h){
 if(!present127_enabled||!present193_gate||!w||!h||x>t->w||y>t->h||w>t->w-x||h>t->h-y||((x|y|w|h)&31)){
  present193_unknown++;present127_before_target_write(t);return;
 }
 for(unsigned i=0;i<PRESENT127_SLOTS;i++){
  present127_slot *s=&present127_slots[i];
  if(s->source==t&&s->generation&&*s->copied.address!=s->copied.value){
   int known=s->read_pixels193==t->pixels&&s->read_pitch193==((t->w+7)&~7)&&s->read_w193&&s->read_h193&&
    !((s->read_x193|s->read_y193|s->read_w193|s->read_h193)&31);
   if(known&&(x+w<=s->read_x193||s->read_x193+s->read_w193<=x||y+h<=s->read_y193||s->read_y193+s->read_h193<=y)){
    present193_disjoint++;continue;
   }
   if(known)present193_overlap++;else present193_unknown++;
   uint64_t at=sceKernelGetProcessTimeWide();CHECK(sceGxmNotificationWait(&s->copied));
   present127_writer_us+=sceKernelGetProcessTimeWide()-at;present127_writer_waits++;
  }
 }
 probe167_before_write(t,1);
}
static void present127_transfer_barrier(void){
 if(!present127_enabled)return;
 uint64_t at=sceKernelGetProcessTimeWide();unsigned waited=0;
 for(unsigned i=0;i<PRESENT127_SLOTS;i++){
  present127_slot *s=&present127_slots[i];
  if(s->generation&&*s->copied.address!=s->copied.value){
   CHECK(sceGxmNotificationWait(&s->copied));waited++;
  }
 }
 if(waited){present127_barriers++;present127_barrier_us+=sceKernelGetProcessTimeWide()-at;}
}
static void present127_idle(void){
 if(!present127_enabled)return;
 while(__atomic_load_n(&present127_done,__ATOMIC_ACQUIRE)<present127_submitted)
  CHECK(sceKernelWaitEventFlag(present127_progress,1,SCE_EVENT_WAITOR|SCE_EVENT_WAITCLEAR_PAT,NULL,NULL));
}
static unsigned present127_unclaimed;   /* render thread only */
/* Before anything writes the current slot's pixels or overlay. */
static void present127_claim(void){
 if(!present127_unclaimed)return;
 present127_unclaimed=0;
 const uint64_t at=sceKernelGetProcessTimeWide();
 CHECK(sceKernelWaitSema(present127_slots[present127_current].free_sem,1,NULL));
 const uint64_t waited=sceKernelGetProcessTimeWide()-at;
 present127_acquire_us+=waited;present127_slot_us+=waited;
}
static int present127_worker(SceSize size,void *arg){
 (void)size;(void)arg;int front=-1;unsigned sequence=0;
 for(;;){
  CHECK(sceKernelWaitSema(present127_work,1,NULL));
  unsigned index=(unsigned)(sequence%PRESENT127_SLOTS);
  present127_slot *s=&present127_slots[index];__sync_synchronize();
  uint64_t at=sceKernelGetProcessTimeWide();CHECK(sceGxmNotificationWait(&s->copied));
  __atomic_fetch_add(&present127_worker_wait_us,sceKernelGetProcessTimeWide()-at,__ATOMIC_RELAXED);
  at=sceKernelGetProcessTimeWide();
  if(scale==1)present89_expand2(s->pixels);   /* Claude 89: 480x272 copy -> 960x544 display */
  if(!s->hud_gpu){   /* hud: GPU-drawn HUD rows are already in pixels */
   for(unsigned y=s->y0;y<s->y1;y++)for(unsigned x=0;x<960;x++){
    unsigned k=y*1024+x;uint32_t q=s->overlay[k];if(q)s->pixels[k]=q;
   }
   __atomic_fetch_add(&present127_merged_rows,s->y1-s->y0,__ATOMIC_RELAXED);
  }
  __sync_synchronize();
  __atomic_fetch_add(&present127_worker_hud_us,sceKernelGetProcessTimeWide()-at,__ATOMIC_RELAXED);
  SceDisplayFrameBuf fb={.size=sizeof fb,.base=s->pixels,.pitch=1024,
   .pixelformat=SCE_DISPLAY_PIXELFORMAT_A8B8G8R8,.width=960,.height=544};
  CHECK(sceDisplaySetFrameBuf(&fb,SCE_DISPLAY_SETBUF_NEXTFRAME));
  CHECK(sceDisplayWaitVblankStart());{extern void psp_clock_vblank_seen(void);extern uint64_t psp_clock_vblank_period_q16(void);psp_clock_vblank_seen();static unsigned vs1;if(++vs1%1800u==2u)fprintf(stderr,"VSYNC1 vblanks=%u period_us=%.3f\n",vs1,psp_clock_vblank_period_q16()/65536.0);}   /* vsync1: the guest vblank grid follows the real one */
  /* Previous front is reusable only after the new flip has taken effect. */
  if(front>=0)CHECK(sceKernelSignalSema(present127_slots[front].free_sem,1));
  front=(int)index;sequence++;
  __atomic_store_n(&present127_done,sequence,__ATOMIC_RELEASE);
  CHECK(sceKernelSetEventFlag(present127_progress,1));
 }
 return 0;
}
static void present127_acquire(unsigned index){
 present127_slot *s=&present127_slots[index];uint64_t at=sceKernelGetProcessTimeWide();
#if SHO_FIX_PRESENT_LATE
 present127_unclaimed=1;
#else
 CHECK(sceKernelWaitSema(s->free_sem,1,NULL));
#endif
 uint64_t slot_done=sceKernelGetProcessTimeWide();
 copy148_slot_reuse(s->pixels); /* preserve a lazy converted target before reuse */
 uint64_t preserve_done=sceKernelGetProcessTimeWide();
 /* Diagnostic EndScene slots use monotonically increasing values and are
  * never cleared/reused before both stages complete. A later value therefore
  * proves this older vertex generation completed too. Copies already drain. */
 int pending=0;for(unsigned i=0;i<s->vertex_fence_count;i++)
  pending|=*s->vertex_fences[i].address<s->vertex_fences[i].value;
 if(pending){complete();present127_vertex_drains++;} /* original lifetime fallback */
 uint64_t done=sceKernelGetProcessTimeWide();
 present127_acquire_us+=done-at;present127_slot_us+=slot_done-at;
 present127_preserve_us+=preserve_done-slot_done;present127_vertex_us+=done-preserve_done;
 present127_acquires++;
 present127_current=index;gpu_stream_=s->vertices;gpu_stream_owner=&s->vertices;resident_index_gpu95=s->indices;
 resident_index_used95=resident_index_uploaded95=0;stream_reset();
}
static void present127_capture_vertices(void){
 end_scene();present127_slot *s=&present127_slots[present127_current];
 /* If observation slots were exhausted, a full drain supplies the missing
  * vertex lifetime proof; correctness never depends on an untracked pass. */
 if(end125_missed!=end125_drained){complete();present195_drains++;}
 s->vertex_fence_count=0;
 for(unsigned i=0;i<END125_SLOTS;i++)if(end125_slots[i].active){
  unsigned k=s->vertex_fence_count++;
  s->vertex_fences[k].address=end125_region+2*i;
  s->vertex_fences[k].value=end125_slots[i].value;
 }
}
static void present127_prepare(target *t){
 present127_claim();present127_capture_vertices();present127_slot *s=&present127_slots[present127_current];
 /* More than one early copy before SetFrameBuf must not replace the source
    lease or notification generation of an unfinished transfer. */
 if(s->generation&&*s->copied.address!=s->copied.value){
  uint64_t at=sceKernelGetProcessTimeWide();CHECK(sceGxmNotificationWait(&s->copied));
  present127_barriers++;present127_barrier_us+=sceKernelGetProcessTimeWide()-at;
 }
 if(s->generation==UINT_MAX)game_fatal("present127 notification generation",s->generation);
 s->copied.value=++s->generation;
 s->source=t;s->read_pixels193=NULL;s->read_pitch193=s->read_x193=s->read_y193=s->read_w193=s->read_h193=0;
 hud230_reset(s);
}
static void present127_copy(target *t,unsigned pitch,unsigned x,unsigned y){
 present127_prepare(t);present127_slot *s=&present127_slots[present127_current];
 const unsigned dw=480u*scale,dh=272u*scale;   /* Claude 89: 960x544 at the default scale 2 */
 if(x<=t->w&&y<=t->h&&dw<=t->w-x&&dh<=t->h-y&&pitch==((t->w+7)&~7)){
  s->read_pixels193=t->pixels;s->read_pitch193=pitch;s->read_x193=x;s->read_y193=y;s->read_w193=dw;s->read_h193=dh;
 }
 CHECK(sceGxmTransferCopy(dw,dh,0,0,SCE_GXM_TRANSFER_COLORKEY_NONE,
  SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR,SCE_GXM_TRANSFER_LINEAR,t->pixels,x,y,pitch*4,
  SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR,SCE_GXM_TRANSFER_LINEAR,s->pixels,0,0,4096,
  present127_target_sync(t),SCE_GXM_TRANSFER_FRAGMENT_SYNC,&s->copied));
 present127_copy_calls++;
}
static uint32_t *present127_overlay(void){present127_claim();return hud230_mode?hud230_cur:present127_slots[present127_current].overlay;}
static void present127_publish(void){
 present127_claim();copy148_before_publish();
 {present127_slot *s=&present127_slots[present127_current];
  if(overlay142_y1>overlay142_y0){s->y0=(unsigned)overlay142_y0;s->y1=(unsigned)overlay142_y1;}else s->y0=s->y1=0;
  s->hud_gpu=0;
  if(hud230_mode&&s->y1>s->y0){
   const uint64_t at=sceKernelGetProcessTimeWide();
   hud230_sync(s,s->y0,s->y1);
   s->hud_gpu=s->scene_out&&scale==2&&hud230_compose(s,s->y0,s->y1);
   if(s->hud_gpu){hud230_draws++;hud230_rows+=s->y1-s->y0;}else hud230_fallbacks++;
   hud230_sync_us+=sceKernelGetProcessTimeWide()-at;
  }}
 __sync_synchronize();CHECK(sceKernelSignalSema(present127_work,1));
 present127_submitted++;present127_acquire((present127_current+1)%PRESENT127_SLOTS);
 /* Do not advance gpu_epoch here: texture versions remain conservatively
  * in-flight until an actual complete() drains render AND pending transfers. */
}
static void present127_report(uint64_t frame){
 fprintf(stderr,"PERF PRESENT127 frame=%llu enabled=%d submitted=%llu displayed=%llu copy_calls=%llu acquire_ms=%.3f RAM_barriers=%llu RAM_barrier_ms=%.3f target_writer_waits=%llu target_writer_ms=%.3f worker_wait_ms=%.3f clear_ms=%.3f merged_rows=%llu worker_overlay_ms=%.3f slots=3 GPU_stream_banks=3 texture_epoch_conservative=1 hud=%d hud_gpu=%d hud_gpu_draws=%llu hud_gpu_rows=%llu hud_gpu_uploads=%llu hud_gpu_fallbacks=%llu hud_sync_ms=%.3f\n",
  (unsigned long long)frame,present127_enabled,(unsigned long long)present127_submitted,
  (unsigned long long)__atomic_load_n(&present127_done,__ATOMIC_ACQUIRE),
  (unsigned long long)present127_copy_calls,present127_acquire_us/1000.,
  (unsigned long long)present127_barriers,present127_barrier_us/1000.,
  (unsigned long long)present127_writer_waits,present127_writer_us/1000.,
  __atomic_exchange_n(&present127_worker_wait_us,0,__ATOMIC_RELAXED)/1000.,
  present127_clear_us/1000.,(unsigned long long)__atomic_exchange_n(&present127_merged_rows,0,__ATOMIC_RELAXED),
  __atomic_exchange_n(&present127_worker_hud_us,0,__ATOMIC_RELAXED)/1000.,
  hud230_on,hud230_mode,(unsigned long long)hud230_draws,(unsigned long long)hud230_rows,(unsigned long long)hud230_uploads,
  (unsigned long long)hud230_fallbacks,hud230_sync_us/1000.);
 hud230_draws=hud230_rows=hud230_uploads=hud230_fallbacks=hud230_sync_us=0;
 present127_copy_calls=present127_acquire_us=present127_barriers=present127_barrier_us=present127_clear_us=0;
 fprintf(stderr,"PERF PRESENT_ACQUIRE frame=%llu calls=%llu slot_ms=%.3f preserve_ms=%.3f vertex_ms=%.3f vertex_drains=%llu partition_of_acquire=1 waits_unchanged=1\n",
  (unsigned long long)frame,(unsigned long long)present127_acquires,present127_slot_us/1000.,
  present127_preserve_us/1000.,present127_vertex_us/1000.,(unsigned long long)present127_vertex_drains);
 present127_acquires=present127_slot_us=present127_preserve_us=present127_vertex_us=present127_vertex_drains=0;
 fprintf(stderr,"PERF PRESENT193 frame=%llu enabled=%u disjoint=%llu overlap=%llu unknown=%llu tile_aligned_regions=1 feedback_unchanged=1\n",(unsigned long long)frame,present193_gate,(unsigned long long)present193_disjoint,(unsigned long long)present193_overlap,(unsigned long long)present193_unknown);
 present193_disjoint=present193_overlap=present193_unknown=0;
 fprintf(stderr,"PERF NOTIFY195 frame=%llu missed_total=%llu drained_total=%llu untracked_pending=%u lifetime_drains=%llu historical_misses_do_not_fence=1\n",(unsigned long long)frame,(unsigned long long)end125_missed,(unsigned long long)end125_drained,end125_missed!=end125_drained,(unsigned long long)present195_drains);
 present195_drains=0;
 present127_writer_waits=present127_writer_us=0;
}
static void present127_init(void){
 hud230_on=hud230_flag("ux0:data/sho_native/hud.txt");{FILE *hf=fopen("ux0:data/sho_native/hud_gpu.txt","r");int hv=0;if(hf){if(fscanf(hf,"%d",&hv)!=1)hv=0;fclose(hf);}hud230_requested=hv==1;}   /* fab55: off by default: fab53 no FPS gain, ~11 MB of GPU memory (3 textures + unfreed gate) ran the inventory out of memory (fab54 crash) */
 fprintf(stderr,"HUD CONFIG hud=%d gpu_requested=%d present127=%d files=ux0:data/sho_native/hud.txt,hud_gpu.txt off_value=0 gpu_ready_at=ngx_init\n",
  hud230_on,hud230_requested,end125_gate&&present127_gate);
 if(!end125_gate||!present127_gate){fprintf(stderr,"PRESENT127 GATE enabled=0 reason=hardware_gate\n");return;}
 if(!resident_index_gpu95)resident_index_gpu95=alloc_gpu(RESIDENT_INDEX_CAPACITY95*2,0,0,NULL);
 for(unsigned i=0;i<PRESENT127_SLOTS;i++){
  present127_slot *s=&present127_slots[i];
  s->pixels=alloc_gpu(PRESENT127_PIXELS*4,1,0,NULL);s->overlay=calloc(PRESENT127_PIXELS,4);
  if(!s->overlay)game_fatal("present127 overlay allocation",i);
  s->vertices=NULL;   /* mem1: on first use, legacy_gpu_stream() */
  s->indices=i?alloc_gpu(RESIDENT_INDEX_CAPACITY95*2,0,0,NULL):resident_index_gpu95;
  s->copied.address=end125_region+END125_SLOTS*2+i;*s->copied.address=0;
  s->free_sem=sceKernelCreateSema("sho_present_free",0,1,1,NULL);if(s->free_sem<0)game_fatal("present127 free semaphore",s->free_sem);
 }
 present127_work=sceKernelCreateSema("sho_present_work",0,0,PRESENT127_SLOTS,NULL);
 present127_progress=sceKernelCreateEventFlag("sho_present_progress",0,0,NULL);
 if(present127_work<0||present127_progress<0)game_fatal("present127 work semaphore",present127_work);
 present127_thread=sho_thread183_create("sho_present",present127_worker,0x10000100,64*1024,SCE_KERNEL_CPU_MASK_USER_2);
 if(present127_thread<0)game_fatal("present127 display thread",present127_thread);
 CHECK(sceKernelStartThread(present127_thread,0,NULL));present127_enabled=1;present127_acquire(0);
 fprintf(stderr,"PRESENT127 GATE enabled=1 errors=0 slots=3 stream_banks=3 index_banks=3 notification_transfer=1 full_finish_at_present=0 CPU_RAM_barriers_retained=1\n");
}
