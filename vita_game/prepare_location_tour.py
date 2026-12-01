"""Private, coarse tour telemetry; no original Claude renderer changes."""
def executor(code):
    def replace(a,b):
        nonlocal code
        assert code.count(a)==1,a
        code=code.replace(a,b)
    prefix='''#include "tour_diag.h"
static uint64_t tour_feedback_us,tour_fragment_generic,tour_gxm_draws,tour_gxm_triangles;
static inline int tour_draw_call(SceGxmContext *context,SceGxmPrimitiveType prim,SceGxmIndexFormat format,const void *indices,unsigned count){
 int rc=sceGxmDraw(context,prim,format,indices,count);
 if(rc>=0){
  tour_gxm_draws++;
  if(prim==SCE_GXM_PRIMITIVE_TRIANGLES)tour_gxm_triangles+=count/3;
  else if((prim==SCE_GXM_PRIMITIVE_TRIANGLE_STRIP||prim==SCE_GXM_PRIMITIVE_TRIANGLE_FAN)&&count>=3)tour_gxm_triangles+=count-2;
 }
 return rc;
}
#undef sceGxmDraw
#define sceGxmDraw(...) tour_draw_call(__VA_ARGS__)
'''
    code=prefix+code
    replace('if (hit) return hit;','if (hit) {tour_cache_hit(1);return hit;}')
    replace('if ((hit = sho_shc_load(key))) return hit;','if ((hit = sho_shc_load(key))) {tour_cache_hit(0);return hit;}')
    replace('    sho_compile_lock(1);\n    compiler_input',
        '    tour_shader_scope tour_compile __attribute__((cleanup(tour_shader_end)))=tour_shader_begin(key,fragment);\n    sho_compile_lock(1);\n    compiler_input')
    replace('    sho_shc_store(key, p);','    sho_shc_store(key, p);tour_compile.ok=1;')
    # Fable fab4: the ABF1 phases (SHO_ABF1) skip the Finish in phase 2.
    replace('ngx_end_scene(); if (ngx_abf1 != 2 && !ngx_fb_nowait) sceGxmFinish(ctx); else ngx_feedback_nofinish++; ngx_feedback_done = ngx_serial; ngx_feedback_waits++;',
        'ngx_end_scene(); const uint64_t tour_w0=ngx_now(); if (ngx_abf1 != 2 && !ngx_fb_nowait) sceGxmFinish(ctx); else ngx_feedback_nofinish++; tour_feedback_us+=ngx_now()-tour_w0; ngx_feedback_done = ngx_serial; ngx_feedback_waits++;')
    replace('    const ngx_fvariant *var = ngx_fvariant_get(ngx_vkey);','    const ngx_fvariant *var = ngx_fvariant_get(ngx_vkey); if(!var)tour_fragment_generic++;')
    replace('static void ngx_present(uint32_t addr){',
        'static void ngx_present(uint32_t addr){\n    const uint64_t tour_wait_before=ngx_feedback_waits,tour_wait_us_before=tour_feedback_us;')
    replace('    ngx_stat[8] += sceKernelGetProcessTimeWide() - at;',
        '    tour_render(sceKernelGetProcessTimeWide()-at,ngx_tm[0],ngx_tm[1],ngx_tm[2],(unsigned)ngx_tm[5],(unsigned)n,ngx_feedback_waits-tour_wait_before,tour_feedback_us-tour_wait_us_before,ngx_vv_generic,tour_fragment_generic,tour_gxm_draws,tour_gxm_triangles);\n    ngx_stat[8] += sceKernelGetProcessTimeWide() - at;')
    return code

def renderer(out,source):
    # The already-generated fog-scope integration is preserved verbatim.
    p=out/'generated/fog-scope-ngx.inc'
    p.write_text(executor(p.read_text()),encoding='utf8')
    return source

def debug(code):
    a='return sho_shader_compiles;'
    assert code.count(a)==1
    return '#include "tour_diag.h"\n'+code.replace(a,'return sho_shader_compiles+tour_shader_count();')

def autorun(code):
    code='static int tour_shader_warned;\n'+code
    start=code.index(' if(!run.snapshots_point&&run.snapshots_run<RUN_SNAPSHOT_LIMIT){')
    end=code.index('\n }',start)+3
    code=code[:start]+' /* Survey mode records anomalies without GPU readback snapshots. */'+code[end:]
    def replace(a,b):
        nonlocal code
        assert code.count(a)==1,a
        code=code.replace(a,b)
    replace('#define RUN_MEASURE_US     6000000ull',
        '#define RUN_MEASURE_US     9000000ull')   # vrw136: 1 s settle + 9 s = 10 s in a zone
    replace('run_platform_keep_awake();','run_platform_keep_awake();uint32_t tour_mem[4]={0};run_platform_memory(tour_mem);tour_memory(tour_mem);')
    replace('static void run_write_row(const char *status){',
        'static void run_write_row(const char *status){\n tour_point_report(status);')
    replace(' qsort(run.frame_us,n,sizeof *run.frame_us,run_cmp);',
        ''' qsort(run.frame_us,n,sizeof *run.frame_us,run_cmp);
 /* 1% low = reciprocal of mean of the slowest ceil(N/100) intervals,
  * not reciprocal P99. These are game-iteration intervals, not scanout. */
 unsigned tour_tail=(n+99u)/100u;uint64_t tour_tail_us=0;
 for(unsigned i=0;i<tour_tail;i++)tour_tail_us+=run.frame_us[n-1u-i];
 double tour_mean_fps=run.sum_us?1000000.0*run.frames/run.sum_us:0;
 double tour_low_fps=tour_tail_us?1000000.0*tour_tail/tour_tail_us:0;''')
    replace('guest_free,window_restarts\\n"',
        'guest_free,window_restarts,game_iteration_fps,game_iteration_one_percent_low\\n"')
    replace('%u,%u\\n",\n  run_mode_name',
        '%u,%u,%.3f,%.3f\\n",\n  run_mode_name')
    replace('psp_sysmem_free(),run.restarts);',
        'psp_sysmem_free(),run.restarts,tour_mean_fps,tour_low_fps);')
    replace('run.command_at=run.phase_at=now;run.phase=RUN_LOADING;run_save_progress(1);',
        'run.command_at=run.phase_at=now;run.phase=RUN_LOADING;tour_point_begin(zone,0);run_save_progress(1);')
    replace('run.phase=RUN_MEASURE;run.phase_at=now;run.shaders_at_start=',
        'tour_point_report("load_and_settle");tour_point_begin(run_point_zone(run.point),1);\n  run.phase=RUN_MEASURE;run.phase_at=now;run.shaders_at_start=')
    replace('if(run.stop){fprintf(stderr,', 'if(run.stop){tour_point_report("stopped");fprintf(stderr,')
    replace('run.snapshots_point=0;run.skip=0;',
        'run.snapshots_point=0;tour_shader_warned=0;run.skip=0;')
    replace('if(run_platform_shader_compiles()!=run.shaders_at_start&&!run.snapshots_point)run_anomaly("shader_compiled_in_steady_window",run_platform_shader_compiles()-run.shaders_at_start);',
        'if(run_platform_shader_compiles()!=run.shaders_at_start&&!tour_shader_warned){tour_shader_warned=1;run_anomaly("shader_compiled_in_steady_window",run_platform_shader_compiles()-run.shaders_at_start);}')
    # Keep every ordinary catalogue point: preserve the existing skips.
    # Separate report/progress names preserve previous runs and their state.
    code=code.replace('"run.csv"','"tour1-run.csv"').replace('"progress.txt"','"tour1-progress.txt"')
    return code
