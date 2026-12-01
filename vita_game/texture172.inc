/* Claude 172: texture re-decode census (diagnostic only). Which textures are
 * decoded and uploaded again, why (new / evicted entry, texel bytes changed,
 * CLUT changed) and what it costs. Reported and cleared with FINISH_SITES. */
typedef struct { uint32_t addr,clut; int fmt,w,h,stride,clut_fmt; unsigned calls,fresh,texels,cluts; uint64_t us; } tex172_entry;
static uint64_t tex173_decode_total;
static tex172_entry tex172[24];static unsigned tex172_overflow;
static void tex172_note(const psp_tex_state *ts,const psp_clut_state *cs,int fresh,int texels,int cluts,uint64_t us){
 tex173_decode_total++;
 const uint32_t clut=cs?cs->addr:0;
 for(unsigned i=0;i<24;i++){tex172_entry *e=&tex172[i];
  if(e->calls&&e->addr==ts->addr&&e->clut==clut&&e->fmt==ts->fmt&&e->w==ts->w&&e->h==ts->h){e->calls++;e->fresh+=fresh;e->texels+=texels;e->cluts+=cluts;e->us+=us;return;}
  if(!e->calls){*e=(tex172_entry){ts->addr,clut,ts->fmt,ts->w,ts->h,(int)ts->stride,cs?(int)cs->fmt:-1,1,(unsigned)fresh,(unsigned)texels,(unsigned)cluts,us};return;}}
 tex172_overflow++;
}
static void tex172_report(uint64_t frame){
 for(unsigned i=0;i<24&&tex172[i].calls;i++){const tex172_entry *e=&tex172[i];
  fprintf(stderr,"PERF TEX172 frame=%llu addr=%08X fmt=%d w=%d h=%d stride=%d clut=%08X clut_fmt=%d decodes=%u fresh=%u texels_changed=%u clut_changed=%u ms=%.3f\n",
   (unsigned long long)frame,e->addr,e->fmt,e->w,e->h,e->stride,e->clut,e->clut_fmt,e->calls,e->fresh,e->texels,e->cluts,e->us/1000.);}
 if(tex172_overflow)fprintf(stderr,"PERF TEX172 frame=%llu overflow=%u\n",(unsigned long long)frame,tex172_overflow);
 memset(tex172,0,sizeof tex172);tex172_overflow=0;
}
