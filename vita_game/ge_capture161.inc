#include "texrange173.h"
#include "texture_capture.h"
#include "defer208.h"
extern int tex173_enabled;
#ifdef SHO_CAPTURE_PROFILE
static struct {uint64_t texture_envelope,texture_bytes,palette_bytes,version_reuses,version_scans;} capture_inputs;
#define CAPTURE_METRIC(field,n) (capture_inputs.field+=(n))
#else
#define CAPTURE_METRIC(field,n) ((void)0)
#endif
/* Front-only. All RAM bytes/versions are fixed while the guest token owns
 * this command. GPU VRAM textures stay on the ordered consumer lease; vertex
 * or index data in VRAM takes the coherent serial path instead. */
static int capture_span161(sho_prim161_bank *b,sho_prim161_record *r,uint32_t a,uint64_t bytes){
 uint32_t address=a&PSP_ADDR_MASK;
 if(!bytes||bytes>UINT_MAX||(uint64_t)address+bytes>UINT64_C(0x40000000))return 0;
 if(address<PSP_VRAM_BASE+PSP_VRAM_SIZE&&(uint64_t)address+bytes>PSP_VRAM_BASE)return 0;
 #if defined(__vita__)||defined(SHO_DEFER208_LINKED)
 {/* Claude 208: bytes a deferred producer is computing: capture the reference */
  const uint8_t *external;volatile const uint32_t *ready;void *pin;uint64_t generation;
  if(sho_defer208_pending&&psp_mem_mapped_span(address)<bytes)return 0;
  if(sho_defer208_pending&&sho_defer208_lookup(address,(uint32_t)bytes,&external,&ready,&pin,&generation))
   return sho_prim161_capture_external(b,r,a,(uint32_t)bytes,generation,external,ready,pin);
 }
 #endif
 const void *source=psp_mem_read_ptr(address,(unsigned)bytes);if(!source)return 0;
 return sho_prim161_capture(b,r,a,(unsigned)bytes,psp_mem_range_generation(a,(unsigned)bytes),source);
}
/* Claude 229 (diagnostic): capture phases, sampled on every 4th PRIM. Phase
 * k is the time from mark k-1 to mark k: 0 entry, 1 state save, 2 indices,
 * 3 vertices, 4 texture/CLUT spans, 5 texture versions. */
static uint64_t sho_phase229_ns[6],sho_phase229_samples,sho_phase229_indexed,sho_phase229_tex,sho_phase229_seq;
static uint64_t sho_phase229_at;static int sho_phase229_on;
#define PH229(k) do{if(sho_phase229_on){const uint64_t n_=psp_os_mono_ns();sho_phase229_ns[k]+=n_-sho_phase229_at;sho_phase229_at=n_;}}while(0)
static int sho_ge_capture161_body(sho_prim161_bank *b,sho_prim161_record *r,unsigned primitive,unsigned count);
int sho_ge_capture161(sho_prim161_bank *b,sho_prim161_record *r,unsigned primitive,unsigned count){
 sho_phase229_on=primitive!=SHO_PRIM161_TRANSFER&&((++sho_phase229_seq&3u)==0);
 if(sho_phase229_on){sho_phase229_at=psp_os_mono_ns();sho_phase229_samples++;}
 const int ok=sho_ge_capture161_body(b,r,primitive,count);
 sho_phase229_on=0;return ok;
}
static int sho_ge_capture161_body(sho_prim161_bank *b,sho_prim161_record *r,unsigned primitive,unsigned count){
 if(primitive==SHO_PRIM161_TRANSFER){
  uint32_t src=xfer_addr(g_ge.xfer_src,g_ge.xfer_srcw),dst=xfer_addr(g_ge.xfer_dst,g_ge.xfer_dstw);
  uint32_t ss=xfer_stride(g_ge.xfer_srcw),ds=xfer_stride(g_ge.xfer_dstw);
  uint32_t sx=g_ge.xfer_srcpos&1023,sy=(g_ge.xfer_srcpos>>10)&1023;
  uint32_t dx=g_ge.xfer_dstpos&1023,dy=(g_ge.xfer_dstpos>>10)&1023;
  uint32_t w=(g_ge.xfer_size&1023)+1,h=((g_ge.xfer_size>>10)&1023)+1;
  unsigned bpp=(g_ge.xfer_start&1)?4:2;uint32_t da=dst&PSP_ADDR_MASK,sa=src&PSP_ADDR_MASK;
  uint64_t last=(uint64_t)da+((uint64_t)(dy+h-1)*ds+dx+w)*bpp;
  if(!src||!ss||!ds||da<PSP_VRAM_BASE||last>PSP_VRAM_BASE+PSP_VRAM_SIZE)return 0;
  memset(r,0,sizeof *r);r->primitive=primitive;r->pc=psp_cpu.pc;r->state_bytes=psp_ge_state_size();
  if(r->state_bytes>SHO_PRIM161_STATE_BYTES)return 0;
  psp_ge_state_save(r->state);
  if(sa>=PSP_VRAM_BASE&&sa<PSP_VRAM_BASE+PSP_VRAM_SIZE)return 1;
  /* Preserve base-relative backend reads as well as DMA row reads. */
  return capture_span161(b,r,src,((uint64_t)(sy+h-1)*ss+sx+w)*bpp);
 }
 if(!g_ge.vaddr||primitive>PSP_PRIM_SPRITES||!count||count>65535||psp_ge_state_size()>SHO_PRIM161_STATE_BYTES)return 0;
 int co,po,to,no;int stride=vertex_layout(g_ge.vtype,&co,&po,&to,&no);
 if(stride<=0||stride>1024||VT_INDEX(g_ge.vtype)>2)return 0;
 uint32_t va=g_ge.vaddr&PSP_ADDR_MASK,ia=g_ge.iaddr&PSP_ADDR_MASK;
 if((va>=PSP_VRAM_BASE&&va<PSP_VRAM_BASE+PSP_VRAM_SIZE)||
    (VT_INDEX(g_ge.vtype)&&ia>=PSP_VRAM_BASE&&ia<PSP_VRAM_BASE+PSP_VRAM_SIZE))return 0;
 unsigned bytes=(unsigned)psp_ge_state_size();
 /* Serialize the registers before any later GE command changes them. */
 r->primitive=primitive;r->count=count;r->pc=psp_cpu.pc;r->state_bytes=bytes;r->spans=0;r->rw184=0;memset(r->versions,0,sizeof r->versions);
 if(g_ge.vtype==0x1ffu&&(primitive==3||primitive==4)&&!g_tl.clear_mode)
  r->rw184=sho_rw184_claim(sho_command184,primitive,count,g_ge.vtype,g_ge.vaddr);
 psp_ge_state_save(r->state);
 PH229(1);
 unsigned vertices=count,index_size=VT_INDEX(g_ge.vtype);
 if(index_size){
  if(sho_phase229_on)sho_phase229_indexed++;
  uint64_t index_bytes=(uint64_t)count*index_size;
  if(!capture_span161(b,r,g_ge.iaddr,index_bytes))return 0;
  const uint8_t *indices=sho_prim161_read(b,r,g_ge.iaddr,(unsigned)index_bytes);
  unsigned hi=0;
  for(unsigned i=0;i<count;i++){
   unsigned ix=index_size==1?indices[i]:(unsigned)indices[2*i]|((unsigned)indices[2*i+1]<<8);
   if(ix>hi)hi=ix;
  }
  vertices=hi+1;
 }
 PH229(2);
 if(!capture_span161(b,r,g_ge.vaddr,(uint64_t)vertices*(unsigned)stride))return 0;
 PH229(3);
 if(g_ge.tex_enable&&g_ge.tex_addr){
  if(sho_phase229_on)sho_phase229_tex++;
  int levels=g_ge.tex_max_level;if(levels<0||levels>7)return 0;
  psp_clut_state cs173={.addr=g_ge.clut_addr,.fmt=(int)(g_ge.clut_raw&3),
   .shift=(int)((g_ge.clut_raw>>2)&31),.mask=(int)((g_ge.clut_raw>>8)&255),.start=(int)(((g_ge.clut_raw>>16)&31)<<4)};
  uint32_t tex173=0,clut173=4096;
  for(int level=0;level<=levels;level++){
   uint32_t address=level?g_ge.tex_lv_addr[level]:g_ge.tex_addr;
   /* Match push_texture_state: TBW is a raw register, not a decoder pitch.
      Sub-block TBW (including zero) rounds to the format's minimum stride.
      E.g. CLUT4 raw8 -> stride32: h16 needs2048 generation bytes, not512. */
   unsigned pitch=texture_stride(level?g_ge.tex_lv_stride[level]:g_ge.tex_stride,g_ge.tex_format);
   unsigned w=level?g_ge.tex_lv_w[level]:g_ge.tex_w;
   unsigned h=level?g_ge.tex_lv_h[level]:g_ge.tex_h;
   uint32_t a=address&PSP_ADDR_MASK;
   if(!address||!pitch||!w||!h||w>1024||h>1024||pitch>4096)return 0;
   uint64_t row=((uint64_t)(pitch>w?pitch:w)*4+15u)&~UINT64_C(15);
   uint64_t extent=row*((h+7u)&~7u);
   if(a>=PSP_VRAM_BASE&&a<PSP_VRAM_BASE+PSP_VRAM_SIZE){
    /* Four bytes/texel is an upper bound, not the actual VRAM texture size.
       Lease translation/decoder retain the real per-format bounds. */
    continue;
   }
   psp_tex_state ts={.addr=address,.stride=(int)pitch,.w=(int)w,.h=(int)h,
    .fmt=(int)g_ge.tex_format,.swizzled=(int)g_ge.tex_swizzled};
   uint32_t exact,version;
   if(!sho_texture_capture_extent(&ts,&cs173,tex173_enabled,&exact,&version))return 0;
   CAPTURE_METRIC(texture_envelope,extent);CAPTURE_METRIC(texture_bytes,exact);
   extent=exact;if(!level)tex173=version;
   if(!capture_span161(b,r,address,extent))return 0;
  }
  if(g_ge.clut_addr){
   uint32_t a=g_ge.clut_addr&PSP_ADDR_MASK;
   psp_tex_state ts={.fmt=(int)g_ge.tex_format};uint32_t unused=0;
   if(tex173_enabled)sho_tex_ranges173(&ts,&cs173,&unused,&clut173);
   if(!(a>=PSP_VRAM_BASE&&a<PSP_VRAM_BASE+PSP_VRAM_SIZE)){
    CAPTURE_METRIC(palette_bytes,clut173);
    if(!capture_span161(b,r,g_ge.clut_addr,clut173))return 0;
   }
  }
  PH229(4);
  uint32_t addresses[2]={g_ge.tex_addr,g_ge.clut_addr},sizes[2]={tex173,clut173};
  for(unsigned k=0;k<2;k++){
   uint32_t ca=addresses[k]&PSP_ADDR_MASK;
   const sho_prim161_span *span=addresses[k]&&sizes[k]?sho_prim161_find(b,r,ca,sizes[k]):NULL;
   if(span){
    r->versions[k].address=ca;r->versions[k].bytes=sizes[k];
    /* Reuse only the IDENTICAL range: module stamp granules are relative to
     * the module base, which need not be 256-byte aligned. Deferred producer
     * stamps are synthetic and cannot supply ordinary texture versions. */
    if(!span->external&&ca==span->address&&sizes[k]==span->bytes){
     r->versions[k].generation=span->generation;CAPTURE_METRIC(version_reuses,1);
    }else{r->versions[k].generation=psp_mem_range_generation(ca,sizes[k]);CAPTURE_METRIC(version_scans,1);}
   }
  }
  PH229(5);
 }
 return 1;
}

/* Inspect immutable snapshots without loading/mutating either GE instance.
 * Only admit the final possible colour writer to the probe address, and only
 * when it is the game's one-point probe. DMA/unknown records retain full drain.
 * A 1024-row envelope deliberately overestimates the possible scissor. */
int sho_ge_probe162_index(const sho_prim161_record *records,unsigned count){
 int last=-1;
 for(unsigned i=0;i<count;i++){
  const sho_prim161_record *r=records+i;
  if(r->primitive==SHO_PRIM161_FINISH||r->primitive==SHO_PRIM161_PRESENT||r->primitive==SHO_PRIM161_LIGHT)continue;
  if(r->primitive>PSP_PRIM_SPRITES||r->state_bytes!=psp_ge_state_size())return -1;
  __typeof__(g_ge) state;
  memcpy(&state,r->state+sizeof g_tl,sizeof state);
  if(!state.fbw||state.fbw>2048||state.fbfmt>3)return -1;
  uint32_t a=ge_fb_address(state.fbp);
  uint64_t end=(uint64_t)a+(uint64_t)state.fbw*1024u*(state.fbfmt==3?4u:2u);
  if(a<=0x04000780u&&end>0x04000780u){
   last=(a==0x04000000u&&state.fbw==512&&state.fbfmt==3&&
         r->primitive==PSP_PRIM_POINTS&&r->count==1)?(int)i:-1;
  }
 }
 return last;
}
