/* CPU1 only. Entries point into the existing immutable-version texture cache,
 * never own descriptors/pages. Validate the live entry before every use: its
 * slot can have been evicted or recycled since this shortcut was populated. */
typedef struct {
 texture_entry *entry;psp_tex_state tex;psp_clut_state clut;
 uint64_t layout;unsigned targets;int safe;
} sho_resident_binding181;
static sho_resident_binding181 resident_binding181[32];
static uint64_t resident_hits181,resident_misses181,resident_alias181;
static texture_entry *resident_texture181(const sg_draw *d){
 if(!d->tex_enable||!tex_state.addr||suppress_texture||semantic_clear)return NULL;
 uint32_t a=canonical(tex_state.addr),ca=canonical(clut_state.addr);
 sho_resident_binding181 *b=&resident_binding181[(a>>4)&31];
 if(b->layout!=resident_layout181||b->targets!=nt||
    memcmp(&b->tex,&tex_state,sizeof tex_state)||memcmp(&b->clut,&clut_state,sizeof clut_state)){
  *b=(sho_resident_binding181){.tex=tex_state,.clut=clut_state,.layout=resident_layout181,.targets=nt,.safe=1};
  uint64_t bytes=(uint64_t)tex_state.stride*(((uint64_t)(unsigned)tex_state.h+7)&~7ull)*4+128;
  if(bytes<4096)bytes=4096;
  if(tex_state.fmt<0||tex_state.fmt>7||tex_state.w<=0||tex_state.h<=0||!tex_state.stride||(unsigned)tex_state.w>tex_state.stride||bytes>PSP_RAM_SIZE||a<PSP_RAM_BASE||(uint64_t)a+bytes>PSP_RAM_BASE+PSP_RAM_SIZE||
     (clut_state.addr&&(ca<PSP_RAM_BASE||(uint64_t)ca+4096>PSP_RAM_BASE+PSP_RAM_SIZE)))b->safe=0;
  for(unsigned k=0;b->safe&&k<nt;k++){
   if(targets[k].addr==SG_SHADOW)continue;
   uint64_t n=(uint64_t)live_info[k].stride*targets[k].gh*(live_info[k].fmt==3?4:2);
   if(sho_resident95_overlap(a,bytes,targets[k].addr,n)||
      (clut_state.addr&&sho_resident95_overlap(ca,4096,targets[k].addr,n)))b->safe=0;
  }
 }
 if(!b->safe){resident_alias181++;return NULL;}
 texture_entry *e=b->entry;
 if(!e||!e->pixels||memcmp(&e->state,&tex_state,sizeof tex_state)||memcmp(&e->clut,&clut_state,sizeof clut_state)){
  e=NULL;
  for(unsigned k=0;k<texture_count;k++)if(texture_entries[k].pixels&&
     !memcmp(&texture_entries[k].state,&tex_state,sizeof tex_state)&&
     !memcmp(&texture_entries[k].clut,&clut_state,sizeof clut_state)){e=&texture_entries[k];break;}
  b->entry=e;
 }
 uint32_t bytes=tex_state.stride*tex_state.h*4,cb=4096;if(bytes<4096)bytes=4096;
 if(tex173_enabled)sho_tex_ranges173(&tex_state,&clut_state,&bytes,&cb);
 if(!e||e->generation!=psp_mem_range_generation(a,bytes)||
    e->clut_generation!=(clut_state.addr?psp_mem_range_generation(clut_state.addr,cb):0)){
  resident_misses181++;return NULL;
 }
 /* Same pins/LRU as texture_for's original version hit. No CPU read can
  * conflict with a GPU writer: the full padded RAM/CLUT spans exclude EVERY
  * target, and target creation/reformat invalidates the layout proof. */
 e->used=++cache_clock;e->gpu_epoch=gpu_epoch;resident_hits181++;return e;
}
/* Last value, not address identity: captured state pointers are recycled.
 * Material/light state remains freshly generated outside this math cache. */
static struct {int valid;unsigned w,h;psp_xform_state state;sho_model_uniforms value;} resident_matrix181;
static uint64_t resident_matrix_hits181,resident_matrix_misses181;
static void resident_uniforms181(const psp_xform_state *s,unsigned w,unsigned h,sho_model_uniforms *out){
 if(resident_matrix181.valid&&resident_matrix181.w==w&&resident_matrix181.h==h&&
    !memcmp(s,&resident_matrix181.state,sizeof *s))resident_matrix_hits181++;
 else{
  sho_model_prepare(s,w,h,&resident_matrix181.value);
  resident_matrix181.state=*s;resident_matrix181.w=w;resident_matrix181.h=h;resident_matrix181.valid=1;
  resident_matrix_misses181++;
 }
 *out=resident_matrix181.value;
}

static void resident181_report(uint64_t frame){
 fprintf(stderr,"PERF RESIDENT181 frame=%llu texture_hits=%llu version_misses=%llu alias_fallbacks=%llu matrix_hits=%llu matrix_misses=%llu\n",(unsigned long long)frame,(unsigned long long)resident_hits181,(unsigned long long)resident_misses181,(unsigned long long)resident_alias181,(unsigned long long)resident_matrix_hits181,(unsigned long long)resident_matrix_misses181);
 resident_hits181=resident_misses181=resident_alias181=resident_matrix_hits181=resident_matrix_misses181=0;
}
