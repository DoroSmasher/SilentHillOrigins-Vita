"""Optional nested PC timing in the existing paired GE-capture route.

This observes the synchronous software oracle, not Vita queue waits. No
guest state, GE ordering, input capture or renderer policy is changed.
"""
import re

PRELUDE = r'''
#include <psprecomp/os.h>
#include <psprecomp/sched.h>
enum { FRONT_STALL, FRONT_ENQUEUE, FRONT_EXECUTE, FRONT_WALK, FRONT_DRAW,
 FRONT_PATCH, FRONT_BBOX, FRONT_TRANSFER, FRONT_KICK, FRONT_ADVANCE,
 FRONT_CALLBACK, FRONT_VERIFY, FRONT_KINDS };
static const char *front_profile_names[]={"stall","enqueue","execute","walk",
 "software_draw","software_patch","bbox","transfer","kick","advance",
 "callback","paired_verification"};
typedef struct front_profile_scope {
 struct front_profile_scope *parent;
 uint64_t start,child;
 unsigned kind,stage; uint32_t uid;
} front_profile_scope;
static __thread front_profile_scope *front_profile_top;
static unsigned front_profile_stage;
static struct {uint64_t calls,ns,self_ns;} front_profile_rows[5][FRONT_KINDS][16];
static uint32_t front_profile_uids[16];static unsigned front_profile_uid_count;
static void front_profile_enter(front_profile_scope *s,unsigned kind){
 s->parent=front_profile_top;s->child=0;s->kind=kind;s->stage=front_profile_stage;
 s->uid=psp_sched_current();front_profile_top=s;s->start=psp_os_mono_ns();
}
static void front_profile_leave(front_profile_scope *s){
 uint64_t ns=psp_os_mono_ns()-s->start;
 front_profile_top=s->parent;if(s->parent)s->parent->child+=ns;
 unsigned i=0;for(;i<front_profile_uid_count;i++)if(front_profile_uids[i]==s->uid)break;
 if(i==front_profile_uid_count){assert(i<16);front_profile_uids[i]=s->uid;front_profile_uid_count++;}
 front_profile_rows[s->stage][s->kind][i].calls++;
 front_profile_rows[s->stage][s->kind][i].ns+=ns;
 front_profile_rows[s->stage][s->kind][i].self_ns+=ns>=s->child?ns-s->child:0;
}
static void front_profile_report(void){
 for(unsigned s=0;s<5;s++)for(unsigned k=0;k<FRONT_KINDS;k++)
 for(unsigned i=0;i<front_profile_uid_count;i++){
  if(!front_profile_rows[s][k][i].calls)continue;
  fprintf(stderr,"GE_FRONT_COST stage=%u kind=%s uid=%08X calls=%llu ns=%llu self_ns=%llu\n",
   s,front_profile_names[k],front_profile_uids[i],
   (unsigned long long)front_profile_rows[s][k][i].calls,
   (unsigned long long)front_profile_rows[s][k][i].ns,
   (unsigned long long)front_profile_rows[s][k][i].self_ns);
 }
}
'''


def prepare(source):
    functions = {
        'hle_ListUpdateStallAddr': 'STALL', 'enqueue': 'ENQUEUE',
        'ge_execute': 'EXECUTE', 'run_list_render': 'WALK',
        'draw_prim': 'DRAW', 'draw_patch': 'PATCH', 'bbox_hidden': 'BBOX',
        'do_block_transfer': 'TRANSFER', 'ge_kick': 'KICK',
        'ge_advance': 'ADVANCE', 'ge_callback': 'CALLBACK',
        'ge_capture_verify': 'VERIFY',
    }
    for function, kind in functions.items():
        pattern = r'(static [^\n;{}]+\b' + function + r'\([^;{}]*\)\s*\{)'
        source, n = re.subn(pattern, lambda m: m[0] + '\n    '
            'front_profile_scope front_scope __attribute__((cleanup(front_profile_leave)));'
            'front_profile_enter(&front_scope,FRONT_' + kind + ');', source)
        assert n == 1, (function, n)
    source = source.replace('void ge_capture_profile_stage(unsigned stage){',
        'void ge_capture_profile_stage(unsigned stage){front_profile_stage=stage<5?stage:4;', 1)
    source = source.replace(' atexit(capture_report);',
        ' atexit(capture_report);atexit(front_profile_report);', 1)
    # Reuse the existing sampler. Do not add clocks inside the word loop.
    source = source.replace('static void capture_report(void){', '''static void capture_report(void){
 fprintf(stderr,"GE_FRONT_PHASE samples=%llu indexed=%llu textured=%llu entry_ns=%llu state_ns=%llu index_ns=%llu vertex_ns=%llu texspan_ns=%llu texver_ns=%llu whole_route=1\\n",
  (unsigned long long)sho_phase229_samples,(unsigned long long)sho_phase229_indexed,(unsigned long long)sho_phase229_tex,
  (unsigned long long)sho_phase229_ns[0],(unsigned long long)sho_phase229_ns[1],(unsigned long long)sho_phase229_ns[2],
  (unsigned long long)sho_phase229_ns[3],(unsigned long long)sho_phase229_ns[4],(unsigned long long)sho_phase229_ns[5]);''', 1)
    return '#include <assert.h>\n#include <stdio.h>\n' + PRELUDE + source
