/* Desktop-only paired capture; never linked into the device. The retail GE
 * still draws synchronously, so this observer cannot reorder guest work. */
int tex173_enabled=1;
static uint32_t sho_command184;
uint32_t sho_rw184_claim(uint32_t c,unsigned p,unsigned n,uint32_t t,uint32_t v){(void)c;(void)p;(void)n;(void)t;(void)v;return 0;}
static struct {uint64_t calls,accepted,rejected,ns,generation_calls,granules,mapped_calls,read_calls,bytes,copied_bytes,cache_hit_bytes;} capture_rows[5][2];
static unsigned capture_stage,capture_lane;
static uint64_t capture_frames[5],state_equal[5],tl_equal[5],state_calls[5],decode_cases,decode_pixels;
static uint64_t capture_generation(uint32_t a,uint32_t n){
 capture_rows[capture_stage][capture_lane].generation_calls++;
 capture_rows[capture_stage][capture_lane].granules+=(((uint64_t)(a&255u)+n+255u)/256u);
 return psp_mem_range_generation(a,n);
}
static uint32_t capture_mapped(uint32_t a){capture_rows[capture_stage][capture_lane].mapped_calls++;return psp_mem_mapped_span(a);}
static const void *capture_read(uint32_t a,uint32_t n){capture_rows[capture_stage][capture_lane].read_calls++;return psp_mem_read_ptr(a,n);}
#define psp_mem_range_generation capture_generation
#define psp_mem_mapped_span capture_mapped
#define psp_mem_read_ptr capture_read
#include "capture-baseline.inc"
#include "ge_capture161.inc"
#undef psp_mem_range_generation
#undef psp_mem_mapped_span
#undef psp_mem_read_ptr
static sho_prim161_bank capture_banks[2];static sho_span186_store capture_stores[2];
static sho_prim161_record capture_records[2];
static unsigned char capture_previous[SHO_PRIM161_STATE_BYTES];static int capture_has_previous;
static struct {int used;psp_tex_state t;psp_clut_state c;} capture_seen[4096];
static uint32_t capture_pixels[2][1024*1024];
extern size_t sho_owned161_psp_render_decode_level_padded(const psp_tex_state*,int,const psp_clut_state*,uint32_t*,size_t,int*,int*,size_t*);
void ge_capture_profile_stage(unsigned stage){capture_stage=stage<5?stage:4;}
void ge_capture_profile_frame(void){capture_frames[capture_stage]++;}
static void capture_report(void){
 for(unsigned s=0;s<5;s++){
  fprintf(stderr,"GE_CAPTURE_STATE stage=%u frames=%llu calls=%llu identical=%llu TL_identical=%llu state_bytes=%llu TL_bytes=%llu\n",s,
   (unsigned long long)capture_frames[s],(unsigned long long)state_calls[s],(unsigned long long)state_equal[s],(unsigned long long)tl_equal[s],
   (unsigned long long)psp_ge_state_size(),(unsigned long long)sizeof g_tl);
  for(unsigned k=0;k<2;k++)fprintf(stderr,"GE_CAPTURE_COUNTS stage=%u lane=%u calls=%llu accepted=%llu rejected=%llu ns=%llu generation_calls=%llu granules=%llu mapped_calls=%llu read_calls=%llu owned_bytes=%llu copied_bytes=%llu cache_hit_bytes=%llu\n",s,k,
   (unsigned long long)capture_rows[s][k].calls,(unsigned long long)capture_rows[s][k].accepted,(unsigned long long)capture_rows[s][k].rejected,
   (unsigned long long)capture_rows[s][k].ns,(unsigned long long)capture_rows[s][k].generation_calls,(unsigned long long)capture_rows[s][k].granules,
   (unsigned long long)capture_rows[s][k].mapped_calls,(unsigned long long)capture_rows[s][k].read_calls,(unsigned long long)capture_rows[s][k].bytes,
   (unsigned long long)capture_rows[s][k].copied_bytes,(unsigned long long)capture_rows[s][k].cache_hit_bytes);
 }
 fprintf(stderr,"GE_CAPTURE_PROOF decode_cases=%llu decode_pixels=%llu version_reuses=%llu version_scans=%llu texture_envelope=%llu texture_bytes=%llu mismatches=0\n",
  (unsigned long long)decode_cases,(unsigned long long)decode_pixels,(unsigned long long)capture_inputs.version_reuses,(unsigned long long)capture_inputs.version_scans,
  (unsigned long long)capture_inputs.texture_envelope,(unsigned long long)capture_inputs.texture_bytes);
}
static void capture_init(void){
 for(unsigned k=0;k<2;k++){
  sho_prim161_bank *b=capture_banks+k;b->capacity=32*1024*1024;b->bytes=malloc(b->capacity);
  b->span_capacity=SHO_PRIM161_SPANS;b->spans=calloc(b->span_capacity,sizeof *b->spans);
  b->store=capture_stores+k;b->store->limit=16*1024*1024;assert(b->bytes&&b->spans);
 }
 atexit(capture_report);
}
static void capture_decode(const sho_prim161_bank *bank,const sho_prim161_record *r){
 if(!g_ge.tex_enable||!g_ge.tex_addr||g_ge.tex_format>7)return;
 psp_clut_state c={.addr=g_ge.clut_addr,.fmt=(int)(g_ge.clut_raw&3),.shift=(int)((g_ge.clut_raw>>2)&31),
  .mask=(int)((g_ge.clut_raw>>8)&255),.start=(int)(((g_ge.clut_raw>>16)&31)<<4)};
 for(unsigned level=0;level<=g_ge.tex_max_level;level++){
  psp_tex_state t={.addr=level?g_ge.tex_lv_addr[level]:g_ge.tex_addr,.stride=texture_stride(level?g_ge.tex_lv_stride[level]:g_ge.tex_stride,g_ge.tex_format),
   .w=(int)(level?g_ge.tex_lv_w[level]:g_ge.tex_w),.h=(int)(level?g_ge.tex_lv_h[level]:g_ge.tex_h),.fmt=(int)g_ge.tex_format,.swizzled=(int)g_ge.tex_swizzled};
  if((t.addr&PSP_ADDR_MASK)>=PSP_VRAM_BASE&&(t.addr&PSP_ADDR_MASK)<PSP_VRAM_BASE+PSP_VRAM_SIZE)continue;
  /* A RAM texture may still use a VRAM palette: its bytes stay on the
   * original ordered lease; this observer does not claim a RAM capture. */
  if(t.fmt>=4&&(!c.addr||((c.addr&PSP_ADDR_MASK)>=PSP_VRAM_BASE&&(c.addr&PSP_ADDR_MASK)<PSP_VRAM_BASE+PSP_VRAM_SIZE)))continue;
  unsigned bucket=(t.addr>>4)&4095u,probes=0;
  for(;probes<4096;probes++,bucket=(bucket+1)&4095u){
   if(!capture_seen[bucket].used)break;
   if(!memcmp(&capture_seen[bucket].t,&t,sizeof t)&&!memcmp(&capture_seen[bucket].c,&c,sizeof c))break;
  }
  assert(probes<4096);if(capture_seen[bucket].used)continue;
  capture_seen[bucket].used=1;capture_seen[bucket].t=t;capture_seen[bucket].c=c;
  int w[2],h[2];size_t padded[2];
  size_t n=psp_render_decode_level_padded(&t,0,&c,capture_pixels[0],1024*1024,w,h,padded);
  sho_prim161_view view={.bank=bank,.record=r};sho_prim161_view_bind(&view);
  size_t m=sho_owned161_psp_render_decode_level_padded(&t,0,&c,capture_pixels[1],1024*1024,w+1,h+1,padded+1);
  sho_prim161_view_bind(NULL);
  assert(n==m&&w[0]==w[1]&&h[0]==h[1]&&padded[0]==padded[1]&&!memcmp(capture_pixels[0],capture_pixels[1],n*4));
  decode_cases++;decode_pixels+=n;
 }
}
static void ge_capture_verify(uint32_t primitive,unsigned count){
 if(!capture_banks[0].bytes)capture_init();
 int ok[2];
 for(unsigned k=0;k<2;k++){
  capture_lane=k;sho_prim161_bank *b=capture_banks+k;sho_prim161_reset(b);
  uint64_t copied=b->store->copied_bytes,hit=b->store->hit_bytes;
  sho_prim161_record *r=capture_records+k;memset(r,0,sizeof *r);
  uint64_t at=psp_os_mono_ns();
  ok[k]=k?sho_ge_capture161(b,r,primitive,count):baseline_sho_ge_capture161(b,r,primitive,count);
  capture_rows[capture_stage][k].ns+=psp_os_mono_ns()-at;capture_rows[capture_stage][k].calls++;
  capture_rows[capture_stage][k].copied_bytes+=b->store->copied_bytes-copied+b->copied_bytes;
  capture_rows[capture_stage][k].cache_hit_bytes+=b->store->hit_bytes-hit;
  if(!ok[k]){capture_rows[capture_stage][k].rejected++;continue;}
  capture_rows[capture_stage][k].accepted++;
  for(unsigned i=0;i<r->spans;i++){
   const sho_prim161_span *s=b->spans+r->refs[i];capture_rows[capture_stage][k].bytes+=s->bytes;
   const void *captured=sho_prim161_read(b,r,s->address,s->bytes),*live=psp_mem_read_ptr(s->address,s->bytes);
   assert(captured&&live&&!memcmp(captured,live,s->bytes));
  }
  for(unsigned i=0;i<2;i++)if(r->versions[i].bytes)
   assert(r->versions[i].generation==psp_mem_range_generation(r->versions[i].address,r->versions[i].bytes));
 }
 sho_prim161_record *r=capture_records+1;
 if(ok[0]&&ok[1])assert(capture_records[0].state_bytes==r->state_bytes&&!memcmp(capture_records[0].state,r->state,r->state_bytes));
 if(ok[1]){
  state_calls[capture_stage]++;
  if(capture_has_previous){state_equal[capture_stage]+=!memcmp(capture_previous,r->state,r->state_bytes);tl_equal[capture_stage]+=!memcmp(capture_previous,r->state,sizeof g_tl);}
  memcpy(capture_previous,r->state,r->state_bytes);capture_has_previous=1;
  capture_decode(capture_banks+1,r);
 }
}
