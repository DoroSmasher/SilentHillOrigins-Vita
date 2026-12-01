"""Private overlay integration. Claude's renderer/NGX/present sources stay intact."""
def replace(code,old,new):
    assert code.count(old)==1,old
    return code.replace(old,new)

def present(code):
    code='#include "overlay_native.h"\n'+code
    code=replace(code,' unsigned y0,y1;   /* Claude 142:',
                 ' sho_overlay_rows dirty;\n unsigned y0,y1;   /* Claude 142:')
    code=replace(code,'static int overlay142_y0=544,overlay142_y1=0;',
                 'static int overlay142_y0=544,overlay142_y1=0;\nstatic sho_overlay_rows overlay_native_rows;')
    code=replace(code,'static inline void overlay142_rows(int a,int b){',
                 'static inline void overlay142_rows(int a,int b){sho_overlay_mark(&overlay_native_rows,a,b);')
    # hud (Fable): hud230_reset is the one clear point (present127_prepare and
    # ngx_async_show call it). GPU HUD mode: the shared buffer's drawn rows are
    # cleared, the slot's overlay is the texture's CPU copy and is never cleared.
    code=replace(code,''' if(was&&overlay142_y1>overlay142_y0)   /* rows drawn into the shared buffer since its last reset */
  memset(hud230_cur+(unsigned)overlay142_y0*1024u,0,(size_t)(overlay142_y1-overlay142_y0)*1024u*4);
 if(!hud230_mode&&s->y1>s->y0)memset(s->overlay+s->y0*1024u,0,(size_t)(s->y1-s->y0)*1024u*4);''',
                 ''' if(was)sho_overlay_clear(hud230_cur,&overlay_native_rows);   /* only the rows drawn into the shared buffer */
 if(!hud230_mode)sho_overlay_clear(s->overlay,&s->dirty);else sho_overlay_reset(&s->dirty);
 sho_overlay_reset(&overlay_native_rows);''')
    code=replace(code,'''   for(unsigned y=s->y0;y<s->y1;y++)for(unsigned x=0;x<960;x++){
    unsigned k=y*1024+x;uint32_t q=s->overlay[k];if(q)s->pixels[k]=q;
   }
   __atomic_fetch_add(&present127_merged_rows,s->y1-s->y0,__ATOMIC_RELAXED);''',
                 '''   unsigned overlay_rows=sho_overlay_merge(s->pixels,s->overlay,&s->dirty);
   __atomic_fetch_add(&present127_merged_rows,overlay_rows,__ATOMIC_RELAXED);''')
    code=replace(code,'  if(overlay142_y1>overlay142_y0){',
                 '  s->dirty=overlay_native_rows;\n  if(overlay142_y1>overlay142_y0){')
    return code

def executor(code):
    # hud (Fable): ngx_async_show clears through hud230_reset (patched in present()).
    assert code.count('    hud230_reset(sl); sl->scene_out = 1;')==1
    return code

def debug(code):
    # The location run's status stays off the display path; the bench's status
    # line (SHO_BENCH builds only, drawn only while it has text) is the bench's
    # one way to say where it is and that it is done.
    return replace(code,''' if(!visible){
  if(origins_run_status(info,sizeof info)[0]){game_panel(0,519,960,25);line(12,526,info);}
#ifdef SHO_BENCH
  else{extern char sho_bench_status_text[100];if(sho_bench_status_text[0]){game_panel(0,519,960,25);line(12,526,sho_bench_status_text);}}
#endif
  return;
 }''',''' if(!visible)return;   /* vrw212: no bottom status / bench line over the game; the RUN page and boot.log keep it */''')

def autorun(code):
    return replace(code,' if(run_platform_menu_visible())run.menu_seen=1;', ''' if(run_platform_menu_visible()){
  run.menu_seen=1;
  if(run.phase==RUN_SETTLE||run.phase==RUN_MEASURE){
   if(run.phase==RUN_MEASURE){
    tour_point_report("debug_menu_interrupted");tour_point_begin(run_point_zone(run.point),0);
    run.frames=run.over50=run.over100=run.slow=run.stalls=0;run.sum_us=0;run.max_us=0;
    run.restarts++;run.phase=RUN_SETTLE;
   }
   run.phase_at=now;return; /* A fresh settle and complete 10s window after closing. */
  }
 }''')

def renderer(root,out,code):
    gen=out/'generated'
    (gen/'overlay-native-present.inc').write_text(present((root/'vita_game/present127.inc').read_text()),encoding='utf8')
    p=gen/'fog-scope-ngx.inc';p.write_text(executor(p.read_text()),encoding='utf8')
    return replace(code,'#include "present127.inc"','#include "overlay-native-present.inc"')
