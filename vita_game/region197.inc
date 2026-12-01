extern int sho_ge_region197_describe(const sho_prim161_view*,sho_region197_desc*);
static sho_region197_plan region197_plan;
static sho_region198_plan region198_plan;
static unsigned region198_record_index=UINT32_MAX;
static sho_region198_owner region198_scene;
static uint64_t region198_selected,region198_bank_fallback,region198_segments,region198_owner_splits,region198_deferred_selected;
static void region198_record(unsigned i){region198_record_index=i;}
static void region198_clear(void){memset(&region198_scene,0,sizeof region198_scene);}
static void region198_claim(target *t){
 region198_clear();if(!render161_consumer||!region197_plan.valid)return;
 unsigned j=target_index(t);sho_region198_claim(&region198_scene,&region198_plan,region198_record_index,t->addr,live_info[j].stride,live_info[j].fmt);
}
static int region198_split(target *t){
 if(!render161_consumer)return 0;
 unsigned j=target_index(t);
 int split=sho_region198_split(&region198_scene,&region198_plan,region198_record_index,t->addr,live_info[j].stride,live_info[j].fmt);
 region198_owner_splits+=split;return split;
}
static unsigned region197_gate,region197_testing;
static struct {uint64_t plans,records,limited,full,tiles_before,tiles_after,prepare_us;} region197_stats;
static void region197_prepare(const sho_prim161_batch *b){
 memset(&region197_plan,0,sizeof region197_plan);sho_region198_init(&region198_plan,b->count);region198_record_index=UINT32_MAX;
 if(!region197_gate||b->count>512)return;
 uint64_t at=sceKernelGetProcessTimeWide();region197_stats.plans++;region197_plan.valid=1;
 sho_prim161_view v={.bank=b->bank};
 for(unsigned i=0;i<b->count;i++){
  if(b->records[i].primitive>6)continue;
  v.record=b->records+i;sho_region197_desc d;
  if(!sho_ge_region197_describe(&v,&d)||!sho_region197_add(&region197_plan,&d)||!sho_region198_add(&region198_plan,i,&d)){region197_plan.valid=0;break;}
  region197_stats.records++;
 }
 region198_segments+=region198_plan.count;
 region197_stats.prepare_us+=sceKernelGetProcessTimeWide()-at;
}
static const SceGxmValidRegion *region197_exact(target *t,uint64_t xe,uint64_t ye,SceGxmValidRegion *r){
 unsigned x,y;region197_stats.tiles_before+=(uint64_t)((t->w+31)/32)*((t->h+31)/32);
 if(!(region197_gate||region197_testing)||!sho_region197_extent(t->w,t->h,xe,ye,&x,&y)){
  region197_stats.full++;region197_stats.tiles_after+=(uint64_t)((t->w+31)/32)*((t->h+31)/32);return NULL;
 }
 r->xMax=x;r->yMax=y;region197_stats.limited++;
 region197_stats.tiles_after+=(uint64_t)((x+32)/32)*((y+32)/32);return r;
}
static const SceGxmValidRegion *region197_live(target *t,SceGxmValidRegion *r){
 if(render161_consumer&&region197_plan.valid&&t->addr!=SG_SHADOW){
  unsigned ti=target_index(t);
  const sho_region197_entry *chosen=region198_scene.valid?&region198_scene.entry:NULL;
  if(chosen&&(chosen->d.address!=t->addr||chosen->d.stride!=live_info[ti].stride||chosen->d.fmt!=(unsigned)live_info[ti].fmt))chosen=NULL;
  if(chosen){region198_selected++;region198_deferred_selected+=!sho_region198_select(&region198_plan,region198_record_index,t->addr,live_info[ti].stride,live_info[ti].fmt);return region197_exact(t,((uint64_t)chosen->d.x1+1)*scale,((uint64_t)chosen->d.y1+1)*scale,r);}
  region198_bank_fallback++;
  for(unsigned i=0;i<region197_plan.count;i++){
   const sho_region197_entry *e=region197_plan.entries+i;
   if(e->valid&&e->d.address==t->addr){
    unsigned j=target_index(t);
    if(e->d.stride==live_info[j].stride&&e->d.fmt==(unsigned)live_info[j].fmt)
     return region197_exact(t,((uint64_t)e->d.x1+1)*scale,((uint64_t)e->d.y1+1)*scale,r);
   }
  }
 }
 return region197_exact(t,0,0,r);
}
static void region197_report(unsigned long long frame){
 fprintf(stderr,"PERF REGION197 frame=%llu enabled=%u plans=%llu records=%llu limited=%llu full=%llu tiles_before=%llu tiles_after=%llu prepare_ms=%.3f bank_target_scissor_union=1 tile_extent_estimate_not_GPU_time=1\n",frame,region197_gate,(unsigned long long)region197_stats.plans,(unsigned long long)region197_stats.records,(unsigned long long)region197_stats.limited,(unsigned long long)region197_stats.full,(unsigned long long)region197_stats.tiles_before,(unsigned long long)region197_stats.tiles_after,region197_stats.prepare_us/1000.);
 fprintf(stderr,"PERF REGION198 frame=%llu segments=%llu selected=%llu bank_fallback=%llu owner_splits=%llu deferred_selected=%llu scene_owned_union=1 future_draw_union=1 resolution2x=1\n",frame,(unsigned long long)region198_segments,(unsigned long long)region198_selected,(unsigned long long)region198_bank_fallback,(unsigned long long)region198_owner_splits,(unsigned long long)region198_deferred_selected);
 region198_selected=region198_bank_fallback=region198_segments=region198_owner_splits=region198_deferred_selected=0;
 memset(&region197_stats,0,sizeof region197_stats);
}
