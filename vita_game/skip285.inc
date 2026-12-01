/* Claude 285 (diagnostic, SHO_SKIP285): the GPU time of the large passes
 * c284d counted (VIS284). The pixel counts alone do not price a pass (a
 * depth clear costs less per sample than a blended textured layer), so the
 * passes are dropped one kind at a time, each for three report windows, and
 * PERF SKIP285 names the phase of every window for GPU205/CADENCE163:
 *  0 none (reference)
 *  1 0404C000 depth pass: untextured blended alpha-tested stencil layer, model 3
 *    (mirror room, ~575k samples per frame)
 *  2 0404C000: full-screen 04000000 texture, blended (mirror room, ~522k)
 *  3 04000000: copy of 0404C000, opaque (mirror room, ~292k)
 *  4 film grain 08D49240 (truck and mirror room, ~522k)
 *  5 0404C000 depth pass: full-screen untextured opaque depth write (~522k)
 * The picture is wrong while a phase drops its pass; nothing else changes. */
#ifdef SHO_SKIP285
static unsigned skip285_phase,skip285_windows;
static uint64_t skip285_count;
static int skip285_draw(const target *t,const live_packet *p,const sg_draw *d,unsigned vertices){
 const int tex=d->tex_enable!=0;int hit=0;
 switch(skip285_phase){
  case 1:hit=t->addr==0x0404C000u&&live_scene_ds&&p->model==3&&d->blend&&d->atest>=0&&d->stencil&&!tex;break;
  case 2:hit=t->addr==0x0404C000u&&p->model==0&&tex&&d->texture_addr==0x04000000u&&d->blend;break;
  case 3:hit=t->addr==0x04000000u&&p->model==0&&tex&&d->texture_addr==0x0404C000u&&!d->blend;break;
  case 4:hit=tex&&d->texture_addr==0x08D49240u;break;
  case 5:hit=t->addr==0x0404C000u&&live_scene_ds&&p->model==0&&!tex&&!d->blend&&d->z_test&&d->z_write&&d->write_colour&&vertices>=90;break;
 }
 skip285_count+=hit;return hit;
}
/* At an async report: name the window that ended, then pick the next phase. */
static void skip285_report(uint64_t frame){
 fprintf(stderr,"PERF SKIP285 frame=%llu phase=%u skipped=%llu\n",(unsigned long long)frame,skip285_phase,(unsigned long long)skip285_count);
 skip285_count=0;skip285_windows++;skip285_phase=(skip285_windows/3u)%6u;
}
#else
#define skip285_draw(t,p,d,n) 0
#define skip285_report(f) ((void)0)
#endif
