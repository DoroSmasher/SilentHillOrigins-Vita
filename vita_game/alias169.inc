/* Claude 169: alias/import cost census (diagnostic only, no behaviour change).
 *
 * Question: in heavy frames, present import + export + finish cost 100-165 ms.
 * Which import call sites run, why their row proofs fail, which dirty owners
 * resolve_rows exports for them (and the rows), which draw sites make a target
 * dirty below the visible 272 rows, who forces the COPY148 lazy copy to fall
 * back, and the dirty rectangles of every target at each present. Tables are
 * reported and cleared with FINISH_SITES. A heavy present import (>= 30 ms)
 * also arms the existing two-frame AT trace (alias115), a few times per run. */
#define A169_ROWS 272
typedef struct { int line; uint32_t t; unsigned calls,proved,invalid,ram,gpu,range,resolves,drains,copied_rows,exported_rows;
                 uint64_t resolve_us,drain_us,us; } a169_import;
typedef struct { int line; uint32_t t,k; unsigned calls,rows; int r0,r1; uint64_t us; } a169_pair;
typedef struct { int line; uint32_t t; unsigned calls; int y0,y1; } a169_dirty;
typedef struct { int line; uint32_t observed,dst,src; unsigned calls; uint64_t us; } a169_flush;
typedef struct { uint32_t t; unsigned presents; int y0,y1,x0,x1; } a169_present;
static a169_import a169_imports[32];static a169_pair a169_pairs[32];static a169_dirty a169_dirties[32];
static a169_flush a169_flushes[16];static a169_present a169_presents[16];
static unsigned a169_overflow,a169_traces,a169_present_heavy;static uint64_t a169_last_trace,a169_present_us,a169_present_calls,a169_present_max;
static int a169_import_line,a169_mark_line,a169_flush_line;
/* Claude 170: present owner selection (sho_display_better); 0 restores the last-match rule. */
int present170_enabled=1;static unsigned a169_owner170_presents,a169_owner170_differs;
static a169_import *a169_import_slot(int line,uint32_t t){
 for(unsigned i=0;i<32;i++){a169_import *e=&a169_imports[i];if(e->calls&&e->line==line&&e->t==t)return e;if(!e->calls){e->line=line;e->t=t;return e;}}
 a169_overflow++;return NULL;
}
static void a169_pair_note(uint32_t t,uint32_t k,unsigned r0,unsigned r1,uint64_t us){
 for(unsigned i=0;i<32;i++){a169_pair *e=&a169_pairs[i];
  if(e->calls&&e->line==a169_import_line&&e->t==t&&e->k==k){e->calls++;e->rows+=r1>r0?r1-r0:0;if((int)r0<e->r0)e->r0=r0;if((int)r1>e->r1)e->r1=r1;e->us+=us;return;}
  if(!e->calls){*e=(a169_pair){a169_import_line,t,k,1,r1>r0?r1-r0:0,(int)r0,(int)r1,us};return;}}
 a169_overflow++;
}
/* Only rectangles reaching below the visible rows: those are what alias the
 * next VRAM buffer (0404C000 rows 272.. == 040D4000 rows 0..). */
static void a169_dirty_note(uint32_t t,sho_rect r){
 if(r.y1<=A169_ROWS)return;
 for(unsigned i=0;i<32;i++){a169_dirty *e=&a169_dirties[i];
  if(e->calls&&e->line==a169_mark_line&&e->t==t){e->calls++;if(r.y0<e->y0)e->y0=r.y0;if(r.y1>e->y1)e->y1=r.y1;return;}
  if(!e->calls){*e=(a169_dirty){a169_mark_line,t,1,r.y0,r.y1};return;}}
 a169_overflow++;
}
static void a169_flush_note(uint32_t observed,uint32_t dst,uint32_t src,uint64_t us){
 for(unsigned i=0;i<16;i++){a169_flush *e=&a169_flushes[i];
  if(e->calls&&e->line==a169_flush_line&&e->observed==observed){e->calls++;e->us+=us;return;}
  if(!e->calls){*e=(a169_flush){a169_flush_line,observed,dst,src,1,us};return;}}
 a169_overflow++;
}
static void a169_present_note(uint32_t t,const target_info *i){
 if(!i->dirty)return;
 for(unsigned k=0;k<16;k++){a169_present *e=&a169_presents[k];
  if(e->presents&&e->t==t){e->presents++;if(i->y0<e->y0)e->y0=i->y0;if(i->y1>e->y1)e->y1=i->y1;if(i->x0<e->x0)e->x0=i->x0;if(i->x1>e->x1)e->x1=i->x1;return;}
  if(!e->presents){*e=(a169_present){t,1,i->y0,i->y1,i->x0,i->x1};return;}}
 a169_overflow++;
}
static void a169_report(uint64_t frame){
 fprintf(stderr,"PERF ALIAS169 frame=%llu present_import_calls=%llu present_import_ms=%.3f present_import_max_ms=%.3f heavy=%u traces=%u overflow=%u owner170=%d owner170_presents=%u legacy_differs=%u\n",
  (unsigned long long)frame,(unsigned long long)a169_present_calls,a169_present_us/1000.,a169_present_max/1000.,a169_present_heavy,a169_traces,a169_overflow,present170_enabled,a169_owner170_presents,a169_owner170_differs);
 for(unsigned i=0;i<32&&a169_imports[i].calls;i++){const a169_import *e=&a169_imports[i];
  fprintf(stderr,"PERF ALIAS169_IMPORT frame=%llu L%d t=%08X calls=%u proved=%u invalid=%u ram=%u gpu=%u range=%u resolves=%u resolve_ms=%.3f exported_rows=%u copied_rows=%u drains=%u drain_ms=%.3f total_ms=%.3f\n",
   (unsigned long long)frame,e->line,e->t,e->calls,e->proved,e->invalid,e->ram,e->gpu,e->range,e->resolves,e->resolve_us/1000.,e->exported_rows,e->copied_rows,e->drains,e->drain_us/1000.,e->us/1000.);}
 for(unsigned i=0;i<32&&a169_pairs[i].calls;i++){const a169_pair *e=&a169_pairs[i];
  fprintf(stderr,"PERF ALIAS169_RESOLVE frame=%llu import_L%d t=%08X exported=%08X calls=%u rows=%u span=%d..%d ms=%.3f\n",
   (unsigned long long)frame,e->line,e->t,e->k,e->calls,e->rows,e->r0,e->r1,e->us/1000.);}
 for(unsigned i=0;i<32&&a169_dirties[i].calls;i++){const a169_dirty *e=&a169_dirties[i];
  fprintf(stderr,"PERF ALIAS169_DIRTY frame=%llu mark_L%d t=%08X calls=%u y=%d..%d\n",(unsigned long long)frame,e->line,e->t,e->calls,e->y0,e->y1);}
 for(unsigned i=0;i<16&&a169_flushes[i].calls;i++){const a169_flush *e=&a169_flushes[i];
  fprintf(stderr,"PERF ALIAS169_FLUSH frame=%llu flush_L%d observed=%08X dst=%08X src=%08X calls=%u ms=%.3f\n",(unsigned long long)frame,e->line,e->observed,e->dst,e->src,e->calls,e->us/1000.);}
 for(unsigned i=0;i<16&&a169_presents[i].presents;i++){const a169_present *e=&a169_presents[i];
  fprintf(stderr,"PERF ALIAS169_PRESENT frame=%llu t=%08X dirty_presents=%u y=%d..%d x=%d..%d\n",(unsigned long long)frame,e->t,e->presents,e->y0,e->y1,e->x0,e->x1);}
 memset(a169_imports,0,sizeof a169_imports);memset(a169_pairs,0,sizeof a169_pairs);memset(a169_dirties,0,sizeof a169_dirties);
 memset(a169_flushes,0,sizeof a169_flushes);memset(a169_presents,0,sizeof a169_presents);
 a169_overflow=a169_present_heavy=a169_owner170_presents=a169_owner170_differs=0;a169_present_us=a169_present_calls=a169_present_max=0;
}
/* A heavy present import arms the two-frame AT trace: at most 4 per run,
 * 1200 presents apart, never while a capture or its dump is running. */
static void a169_present_done(uint64_t frame,uint64_t us,int stable){
 a169_present_calls++;a169_present_us+=us;if(us>a169_present_max)a169_present_max=us;
 if(us<30000||!stable)return;
 a169_present_heavy++;
#if SHO_ALIAS115_TRACE
 if(!render161_consumer&&a169_traces<4&&(sho_at_state==0||sho_at_state==3)&&!sho_at_armed&&frame>=a169_last_trace+1200){
  a169_traces++;a169_last_trace=frame;sho_at_arm();
  fprintf(stderr,"ALIAS169 TRACE ARMED frame=%llu present_import_ms=%.3f\n",(unsigned long long)frame,us/1000.);
 }
#endif
}
