/* Claude 284 (diagnostic, SHO_VIS284): which draws cost the GPU its pixel
 * time. c283e/f mirror room: the main-frame depth pass of 0404C000 had about
 * 100 ms of fragment work per frame (truck: about 25 ms), with no per-draw
 * split in GPU205. Every eighth report window, each draw counts its visible
 * samples (GXM visibility test, INCREMENT) into a slot of its kind: target,
 * depth pass, packet kind, blend, depth test/write, alpha test, stencil,
 * texture. At the window's report the GPU is drained, the four per-core
 * counters are summed and the slots printed by samples. Samples are GPU
 * pixels (2x) that passed depth/stencil; alpha-tested or blended layers
 * shade every one of them. Read only; no rendering state besides the test. */
#ifdef SHO_VIS284
#define VIS284_SLOTS 1024u
#define VIS284_CORES 4u
typedef struct {
 uint32_t target,texture;unsigned tw,th;
 unsigned char ds,model,sprite,blend,ztest,zwrite,atest,stencil,light,colour,src,dst;
 uint64_t draws,vertices;
} vis284_slot;
static vis284_slot vis284_slots[VIS284_SLOTS];
static unsigned vis284_used,vis284_window;static uint64_t vis284_frames0;
static uint32_t *vis284_buffer;
static int vis284_active,vis284_enabled_now,vis284_failed;
static uint64_t vis284_overflow;
static unsigned vis284_slot_for(const vis284_slot *k){
 for(unsigned i=0;i<vis284_used;i++){const vis284_slot *s=&vis284_slots[i];
  if(s->target==k->target&&s->texture==k->texture&&s->tw==k->tw&&s->th==k->th&&s->ds==k->ds&&s->model==k->model&&s->sprite==k->sprite&&
     s->blend==k->blend&&s->ztest==k->ztest&&s->zwrite==k->zwrite&&s->atest==k->atest&&s->stencil==k->stencil&&s->light==k->light&&
     s->colour==k->colour&&s->src==k->src&&s->dst==k->dst)return i;}
 if(vis284_used>=VIS284_SLOTS-1){vis284_overflow++;return VIS284_SLOTS-1;}
 vis284_slots[vis284_used]=*k;return vis284_used++;
}
/* Before each sceGxmDraw of issue_packet_range (inside a scene). */
static void vis284_draw(const target *t,const live_packet *p,const sg_draw *d,unsigned vertices){
 if(!vis284_active)return;
 vis284_slot k={0};
 k.target=t->addr;k.texture=d->tex_enable?d->texture_addr:0;k.tw=d->tex_enable?p->tw:0;k.th=d->tex_enable?p->th:0;
 k.ds=(unsigned char)live_scene_ds;k.model=(unsigned char)p->model;k.sprite=p->sprite79!=0;
 k.blend=d->blend!=0;k.ztest=d->z_test!=0;k.zwrite=d->z_write!=0;k.atest=d->atest>=0;k.stencil=d->stencil!=0;
 k.light=d->light>0;k.colour=d->write_colour!=0;k.src=(unsigned char)d->src;k.dst=(unsigned char)d->dst;
 const unsigned i=vis284_slot_for(&k);vis284_slots[i].draws++;vis284_slots[i].vertices+=vertices;
 if(!vis284_enabled_now){
  sceGxmSetFrontVisibilityTestOp(ctx,SCE_GXM_VISIBILITY_TEST_OP_INCREMENT);sceGxmSetBackVisibilityTestOp(ctx,SCE_GXM_VISIBILITY_TEST_OP_INCREMENT);
  sceGxmSetFrontVisibilityTestEnable(ctx,SCE_GXM_VISIBILITY_TEST_ENABLED);sceGxmSetBackVisibilityTestEnable(ctx,SCE_GXM_VISIBILITY_TEST_ENABLED);
  vis284_enabled_now=1;
 }
 sceGxmSetFrontVisibilityTestIndex(ctx,i);sceGxmSetBackVisibilityTestIndex(ctx,i);
}
/* After the packet's draw: other passes (copies, stencil, present) uncounted. */
static void vis284_after(void){
 if(!vis284_enabled_now)return;
 sceGxmSetFrontVisibilityTestEnable(ctx,SCE_GXM_VISIBILITY_TEST_DISABLED);sceGxmSetBackVisibilityTestEnable(ctx,SCE_GXM_VISIBILITY_TEST_DISABLED);vis284_enabled_now=0;
}
static int vis284_cmp(const void *a,const void *b){
 const uint64_t x=((const uint64_t*)a)[0],y=((const uint64_t*)b)[0];return x<y?1:x>y?-1:0;
}
/* At an async report (worker joined, no scene open): close a window, open the
   next one every eighth report. */
static void vis284_report(uint64_t frame,uint64_t frames){
 if(vis284_failed)return;
 if(vis284_active){
  vis284_active=0;complete();
  static uint64_t order[VIS284_SLOTS][2];uint64_t total=0;
  for(unsigned i=0;i<vis284_used;i++){uint64_t s=0;
   for(unsigned c=0;c<VIS284_CORES;c++)s+=vis284_buffer[c*VIS284_SLOTS+i];
   order[i][0]=s;order[i][1]=i;total+=s;}
  qsort(order,vis284_used,sizeof order[0],vis284_cmp);
  const uint64_t n=frames>vis284_frames0?frames-vis284_frames0:1;
  fprintf(stderr,"PERF VIS284 frame=%llu window=%u frames=%llu slots=%u overflow=%llu samples_per_frame=%llu\n",
   (unsigned long long)frame,vis284_window,(unsigned long long)n,vis284_used,(unsigned long long)vis284_overflow,(unsigned long long)(total/n));
  for(unsigned j=0;j<vis284_used&&j<24;j++){const vis284_slot *s=&vis284_slots[order[j][1]];
   fprintf(stderr,"PERF VIS284_SLOT frame=%llu rank=%u samples_per_frame=%llu draws_per_frame=%.1f vertices_per_frame=%llu target=%08X ds=%u model=%u sprite=%u blend=%u src=%u dst=%u ztest=%u zwrite=%u atest=%u stencil=%u light=%u colour=%u texture=%08X tex=%ux%u\n",
    (unsigned long long)frame,j,(unsigned long long)(order[j][0]/n),(double)s->draws/n,(unsigned long long)(s->vertices/n),s->target,s->ds,s->model,s->sprite,s->blend,s->src,s->dst,
    s->ztest,s->zwrite,s->atest,s->stencil,s->light,s->colour,s->texture,s->tw,s->th);}
 }
 if(++vis284_window%8)return;
 if(!vis284_buffer){
  vis284_buffer=alloc_gpu(VIS284_SLOTS*VIS284_CORES*4u,0,0,NULL);
  if(sceGxmSetVisibilityBuffer(ctx,vis284_buffer,VIS284_SLOTS*4u)<0){vis284_failed=1;fprintf(stderr,"PERF VIS284 buffer=0\n");return;}
 }
 memset(vis284_buffer,0,VIS284_SLOTS*VIS284_CORES*4u);memset(vis284_slots,0,sizeof vis284_slots);
 vis284_used=0;vis284_overflow=0;vis284_frames0=frames;vis284_active=1;
}
#else
#define vis284_draw(t,p,d,n) ((void)0)
#define vis284_after() ((void)0)
#define vis284_report(f,n) ((void)0)
#endif
