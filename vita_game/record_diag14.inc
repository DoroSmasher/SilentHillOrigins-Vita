/* Existing executor owner writes; publisher reports only after existing join.
   Bounded aggregation, no hot-path allocation, I/O, GPU command or new wait. */
#ifdef SHO_RECORD_DIAG14
static struct {
 uint32_t target,texture,vtype,primitive,count,rw,flags;
 uint64_t calls,total_ns,max_ns,ns[5];
#ifdef SHO_BACKEND_DIAG15
 sho_backend15_sample backend;
#endif
} record14_rows[48];
static unsigned record14_used;
static uint64_t record14_overflow,record14_unaccounted;
static void record14_finish(const sho_prim161_record *r,uint64_t total){
 uint32_t target=ge_fb_address(g_ge.fbp),texture=g_ge.tex_enable?g_ge.tex_addr:0;
 uint32_t flags=!!VT_THROUGH(g_ge.vtype)|(!!g_tl.clear_mode<<1)|(!!g_tl.lighting<<2);
 unsigned i;
 for(i=0;i<record14_used;i++)if(record14_rows[i].target==target&&record14_rows[i].texture==texture&&
  record14_rows[i].vtype==g_ge.vtype&&record14_rows[i].primitive==r->primitive&&
  record14_rows[i].count==r->count&&record14_rows[i].rw==r->rw184&&record14_rows[i].flags==flags)break;
 if(i==record14_used){
  if(i==48){record14_overflow++;return;}
  record14_used++;record14_rows[i].target=target;record14_rows[i].texture=texture;
  record14_rows[i].vtype=g_ge.vtype;record14_rows[i].primitive=r->primitive;
  record14_rows[i].count=r->count;record14_rows[i].rw=r->rw184;record14_rows[i].flags=flags;
 }
 record14_rows[i].calls++;record14_rows[i].total_ns+=total;
 if(total>record14_rows[i].max_ns)record14_rows[i].max_ns=total;
 uint64_t sum=0;for(unsigned k=0;k<5;k++){record14_rows[i].ns[k]+=record14_stage[k];sum+=record14_stage[k];}
 if(sum>total)record14_unaccounted++;
#ifdef SHO_BACKEND_DIAG15
 for(unsigned k=0;k<B15_STAGES;k++)if(record14_backend.ns[k]>total)record14_backend.errors++;
 sho_backend15_add(&record14_rows[i].backend,&record14_backend);
#endif
}
static void record14_report(unsigned long long frame){
 for(unsigned i=0;i<record14_used;i++){
  uint64_t *ns=record14_rows[i].ns,sum=0;for(unsigned k=0;k<5;k++)sum+=ns[k];
  fprintf(stderr,"PERF RECORD14 frame=%llu key=%u target=%08X texture=%08X vtype=%08X primitive=%u vertices=%u rw=%08X flags=%u calls=%llu total_ns=%llu max_ns=%llu load_ns=%llu sync_ns=%llu semantic_ns=%llu texture_ns=%llu pixel_ns=%llu remaining_ns=%llu CPU_wall=1 GPU_timestamp=0 nested_record=1 flags_through_clear_light=1\n",
   frame,i,record14_rows[i].target,record14_rows[i].texture,record14_rows[i].vtype,
   record14_rows[i].primitive,record14_rows[i].count,record14_rows[i].rw,record14_rows[i].flags,
   (unsigned long long)record14_rows[i].calls,(unsigned long long)record14_rows[i].total_ns,
   (unsigned long long)record14_rows[i].max_ns,(unsigned long long)ns[0],(unsigned long long)ns[1],
   (unsigned long long)ns[2],(unsigned long long)ns[3],(unsigned long long)ns[4],
   (unsigned long long)(record14_rows[i].total_ns>=sum?record14_rows[i].total_ns-sum:0));
#ifdef SHO_BACKEND_DIAG15
  static const char *const names[B15_STAGES]={"texture","end","submit","upload","import","stencil_colour","model","issue","dependency","stencil_prep","material","state","uniforms","bind","draw","stencil_note"};
  sho_backend15_sample *b=&record14_rows[i].backend;
  fprintf(stderr,"PERF RECORD15 frame=%llu key=%u upload_bytes=%llu packet_overflow=%llu errors=%llu inclusive_stages_overlap=1 CPU_wall=1 GPU_timestamp=0",
   frame,i,(unsigned long long)b->upload_bytes,(unsigned long long)b->overflow,(unsigned long long)b->errors);
  for(unsigned k=0;k<B15_STAGES;k++)fprintf(stderr," %s_ns=%llu %s_calls=%llu",names[k],(unsigned long long)b->ns[k],names[k],(unsigned long long)b->calls[k]);
  fprintf(stderr,"\n");
  for(unsigned k=0;k<b->used;k++)fprintf(stderr,"PERF RECORD15_PACKETS frame=%llu key=%u target=%08X model=%u packets=%llu vertices=%llu queued_before_issue=1\n",
   frame,i,b->groups[k].target,b->groups[k].model,(unsigned long long)b->groups[k].packets,(unsigned long long)b->groups[k].vertices);
#endif
 }
 fprintf(stderr,"PERF RECORD14_BUFFER frame=%llu keys=%u capacity=48 overflow=%llu accounting_errors=%llu only_fan_sprite_le64=1 no_added_join=1\n",frame,record14_used,(unsigned long long)record14_overflow,(unsigned long long)record14_unaccounted);
 memset(record14_rows,0,sizeof record14_rows);record14_used=0;record14_overflow=record14_unaccounted=0;
}
#else
#define record14_report(frame) ((void)0)
#endif
