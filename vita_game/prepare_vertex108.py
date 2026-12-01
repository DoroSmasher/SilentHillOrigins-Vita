"""Instrument generated Vita GE only. Never change the reference PSP GE."""
import re

def once(source,before,after):
    assert source.count(before)==1,(before,source.count(before))
    return source.replace(before,after)

def prepare(source, skin_cache=False):
    wrapper='''#define sho_skin_fast59 sho_skin_raw108
#include "ge_skin59.inc"
#undef sho_skin_fast59
#include "ge_skin119.inc"
static void sho_skin_fast59(ge_mvert *o,const float *w,int want_normal){
 unsigned previous=sho_v108_stage(V108_SKIN);
 int hit119=0;sho_skin_entry119 *e119=sho_skin_find119(o,w,want_normal,&hit119);
 if(hit119){
  /* Preserve float59's existing sampled exact check at the same logical
     call cadence. Cache hits must not suppress the session-disable gate. */
  if((sho_skin59.fast+1)%SHO_SKIN59_CHECK_EVERY==0){
   sho_skin_raw108(o,w,want_normal);sho_skin_counts119[4]++;
   sho_v108_stage(previous);return;
  }
  sho_skin59.fast++;
  memcpy(o->pos,e119->pos,12);if(want_normal)memcpy(o->nrm,e119->nrm,12);
  sho_v108_stage(previous);return;
 }
 sho_skin_raw108(o,w,want_normal);
 sho_skin_store119(e119,o,want_normal);
 sho_v108_stage(previous);
}'''
    if not skin_cache:
        wrapper='''#define sho_skin_fast59 sho_skin_raw108
#include "ge_skin59.inc"
#undef sho_skin_fast59
static void sho_skin_fast59(ge_mvert *o,const float *w,int want_normal){
 unsigned previous=sho_v108_stage(V108_SKIN);
 sho_skin_raw108(o,w,want_normal);
 sho_v108_stage(previous);
}'''
    source=once(source,'#include "ge_skin59.inc"',wrapper)
    start=source.index('static void skin_mvert(ge_mvert *o, const float *w, int want_normal) {')
    end=source.index('static int read_mvert(',start)
    section=once(source[start:end],'static void skin_mvert(','static void sho_skin_exact108(')
    section+='''static void skin_mvert(ge_mvert *o,const float *w,int want_normal){
 unsigned previous=sho_v108_stage(V108_SKIN);
 sho_skin_exact108(o,w,want_normal);
 sho_v108_stage(previous);
}
'''
    source=source[:start]+section+source[end:]
    start=source.index('            for (; decoded < n; decoded++) {')
    end=source.index('            if(!sho_native_batch89)',start)
    section=source[start:end]
    section=once(section,'for (; decoded < n; decoded++) {','for (; decoded < n; decoded++) {\n                sho_v108_begin(1,g_vl.w_fmt,g_vl.morph_n);')
    section=once(section,'skin=skin_cache[slot];cached=1;','skin=skin_cache[slot];cached=1;sho_v108.cached[1]++;')
    section=section.replace('break;','{sho_v108_end(1);break;}')
    section=once(section,'                note_colour(m->rgba);','                note_colour(m->rgba);\n                sho_v108_end(0);')
    source=source[:start]+section+source[end:]
    start=source.index('            float model[3], world[3], eye[3], clip[4];')
    end=source.index('        game_ge_vertex_profile(psp_os_mono_ns()-sho_vertex_at',start)
    section='            sho_v108_begin(0,g_vl.w_fmt,g_vl.morph_n);\n'+source[start:end]
    section=section.replace('break;','{sho_v108_end(1);break;}')
    assert len(re.findall(r'\bcontinue;',section))==3
    section=section.replace('continue;','sho_v108_end(0);continue;')
    section=once(section,'g_vertex_cache_hits++;','g_vertex_cache_hits++;sho_v108.cached[0]++;')
    section=once(section,'sho_retry_bounds61(&v[decoded],cl[decoded]);','sho_v108.cached[0]++;sho_retry_bounds61(&v[decoded],cl[decoded]);')
    section=once(section,'                sho_retry_vertex90(','                sho_v108.retry[0]++;sho_v108_stage(V108_RETRY);\n                sho_retry_vertex90(')
    for p,stage in [(1,'TRANSFORM'),(2,'LIGHT'),(3,'UV'),(4,'SCREEN')]:
        anchor=f'            const uint64_t _p{p} = ge_prof_now();'
        section=once(section,anchor,f'            sho_v108_stage(V108_{stage});\n'+anchor)
    section=once(section,'                    if (g_prof_on > 0) {','            sho_v108_end(0);\n                    if (g_prof_on > 0) {')
    source=source[:start]+section+source[end:]
    for path,clock_start in [(0,'sho_vertex_at'),(1,'sho_model_decode_at')]:
        anchor=f'game_ge_vertex_profile(psp_os_mono_ns()-{clock_start},decoded);'
        source=once(source,anchor,f'{{const uint64_t elapsed108=psp_os_mono_ns()-{clock_start};sho_v108_batch({path},elapsed108,decoded);game_ge_vertex_profile(elapsed108,decoded);}}')
    return source
