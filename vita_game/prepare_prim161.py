"""Separate GE execution state, without a TLS lookup at every GE register use.

Compile the existing optimized GE implementation into a PRIVATE translation
unit. Its matrices, light/vertex caches and fallback inputs cannot race with
the front command walker. Do not install this executor until the queue owns
backend state and RAM/VRAM lifetimes; compiling it is not an FPS improvement.
"""
from pathlib import Path
import re

HERE = Path(__file__).resolve().parent
MEMORY_BINDINGS = {
    'psp_mem_ptr': 'sho_prim161_ptr',
    'psp_mem_read_ptr': 'sho_prim161_read_ptr',
    'psp_mem_mapped_span': 'sho_prim161_mapped_span',
    'psp_mem_range_generation': 'sho_prim161_range_generation',
    'psp_mem_write_serial': 'sho_prim161_write_serial',
    'psp_mem_mark_write': 'sho_prim161_mark_write',
    'psp_read8': 'sho_prim161_read8',
    'psp_read16': 'sho_prim161_read16',
    'psp_read32': 'sho_prim161_read32',
    'psp_read_f32': 'sho_prim161_read_f32',
    'psp_write8': 'sho_prim161_write8',
    'psp_write16': 'sho_prim161_write16',
    'psp_write32': 'sho_prim161_write32',
    'psp_write_f32': 'sho_prim161_write_f32',
}

def render_declarations(source):
    return re.findall(r'^([\w *]+\b(psp_render_\w+)\([^;{}]*\))\s*\{', source, re.M)


def includes(source):
    """Actual local implementation includes, not every file in vita_game."""
    seen = set()
    def walk(text):
        for name in re.findall(r'^#include "([^"\n]+\.inc)"', text, re.M):
            path = HERE / name
            if path.is_file() and name not in seen:
                seen.add(name)
                child = path.read_text(encoding='utf-8')
                yield child
                yield from walk(child)
    return list(walk(source))


def exported(source):
    texts = [source, *includes(source)]
    return sorted(set(re.findall(
        r'^(?!static\b)[\w *]+\b((?:psp_ge_|sho_ge_)\w+)\([^;{}]*\)\s*\{',
        '\n'.join(texts), re.M)))


def executor(source):
    # Original three-lane kernels are not included in this first executor:
    # their caller migrates to CPU0 and would compete with the guest. The
    # validated scalar/model/GPU paths remain; CPU2 helpers need shared-pool
    # ownership before admission, rather than spawning a third pool here.
    from prepare_ge_profile import prepare
    source = prepare(source, geometry_workers=True)
    # Reuse the existing CPU2 lane. The render consumer runs its half on
    # CPU1; never spawn a competing pair or move the consumer onto CPU0.
    pool=(HERE/'geo_mt120.inc').read_text(encoding='utf-8')
    first=pool.index('#if defined(__vita__)')
    end=pool.index('static int sho_geo120_prepare(')
    pool=pool[:first]+'''extern int sho_ge_cpu2_ready161(void);
extern void sho_ge_cpu2_begin161(void (*)(unsigned,unsigned),unsigned,unsigned);
extern void sho_ge_cpu2_end161(uint64_t*,unsigned*);
#if defined(__vita__)
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/cpu.h>
#endif
typedef struct {unsigned first,end,cores;uint64_t ns;} geo120_job;
static geo120_job geo120_jobs[2];
static int geo120_started;
static unsigned geo122_task;
static void geo122_kernel(unsigned,unsigned);
static unsigned geo120_core(void){
#if defined(__vita__)
 int c=sceKernelGetCpuId();return c>=0&&c<3?1u<<c:0;
#else
 return 0;
#endif
}
static int geo120_start(void){return sho_ge_cpu2_ready161()?1:-1;}
static void geo120_check(int rc,const char *op){(void)op;if(rc<0)abort();}
static void geo161_task(unsigned first,unsigned end){
 if(geo122_task)geo122_kernel(first,end);
 else geo120_kernel(&geo120_state_owned,first,end);
}
static void geo161_post(geo120_job *j){
 if(j->first==j->end){j->ns=0;j->cores=0;return;}
 sho_ge_cpu2_begin161(geo161_task,j->first,j->end);
}
static void geo161_wait(geo120_job *j){
 if(j->first!=j->end)sho_ge_cpu2_end161(&j->ns,&j->cores);
}
'''+pool[end:]
    source=source.replace('#include "geo_mt120.inc"',pool)
    source=source.replace('unsigned cuts[4]={0,count/3,2*count/3,count};','unsigned cuts[4]={0,count/2,count/2,count};')
    source=source.replace('const unsigned cuts[4]={0,n/3,2*n/3,n};','const unsigned cuts[4]={0,n/2,n/2,n};')
    source=source.replace('geo120_post(&geo120_jobs[i].go)','geo161_post(&geo120_jobs[i])')
    source=source.replace('geo120_wait(&geo120_jobs[i].done)','geo161_wait(&geo120_jobs[i])')
    source=source.replace('SCE_KERNEL_CPU_MASK_USER_0','SCE_KERNEL_CPU_MASK_USER_1')
    source=source.replace('#include "ge_sprite175.inc"', '#include "ge_sprite175.inc"\n#include "ge_sprite180.inc"\n#define sho_sprite175 sho_sprite180')
    names = exported(source)
    assert 'psp_ge_state_size' in names and 'sho_ge_model_fallback' in names
    prefix = '#include "prim_executor161.h"\n#include <psprecomp/cpu.h>\n'
    prefix += 'static psp_cpu_state sho_owned161_cpu;\n#define psp_cpu sho_owned161_cpu\n'
    prefix += '\n'.join(f'#define {name} sho_owned161_{name}' for name in names) + '\n'
    prefix += '\n'.join(f'#define {a} {b}' for a, b in MEMORY_BINDINGS.items()) + '\n'
    render = (HERE.parent/'repo/src/render.c').read_text(encoding='utf-8')
    for signature,name in render_declarations(render):
        if name == 'psp_render_current':continue
        private='sho_owned161_'+name
        prefix += 'extern '+signature.replace(name,private,1)+';\n'
        prefix += f'#define {name} {private}\n'
    prefix += '''#define psp_render_current sho_prim161_backend
static volatile uint32_t sho_owned161_prof;
#define sho_prof_ge sho_owned161_prof
'''
    # Command walking, callbacks and virtual clocks are FRONT-owned. Make the
    # cloned GE control APIs internal/unreachable, so the consumer cannot be
    # registered as another guest GE device or pull in guest callback dispatch.
    source=source.replace('#include "psprecomp/hle.h"','#include "hle-owned161.h"')
    source=re.sub(r'^((?!static\b)[\w *]+\b(psp_ge_\w+)\([^;{}]*\)\s*\{)',r'static \1',source,flags=re.M)
    # The generated prefix declares the profiler extern; remove only this
    # declaration, because the private executor has its own sampled marker.
    source = source.replace('extern volatile uint32_t sho_prof_ge;', '')
    # Instrument only the existing owned consumer and short fan/sprite records.
    # All original statements and control flow remain in the macros.
    prefix += '''
#ifdef SHO_RECORD_DIAG14
#include "backend_diag15.h"
static unsigned record14_active;
static uint64_t record14_stage[5];
#ifdef SHO_BACKEND_DIAG15
static sho_backend15_sample record14_backend;
#endif
#define RECORD14_CALL(k,statement) do { uint64_t record14_at=record14_active?psp_os_mono_ns():0; statement; if(record14_active)record14_stage[k]+=psp_os_mono_ns()-record14_at; } while(0)
#else
#define RECORD14_CALL(k,statement) do { statement; } while(0)
#endif
'''
    semantic=re.search(r'        semantic_route=semantic_be->semantic_prim\([^;]+;',source)
    assert semantic
    statement=semantic.group(0).strip().removesuffix(';')
    source=source[:semantic.start()]+'        RECORD14_CALL(2,'+statement+');'+source[semantic.end():]
    for statement,k in [('push_texture_state(has_uv);',3),('push_pixel_state();',4)]:
        pattern=r'(?m)^    '+re.escape(statement)+r'$'
        begin14=source.index('static void sho_draw_prim_body(uint32_t type, uint32_t count) {')
        body14=source[begin14:]
        assert len(re.findall(pattern,body14))==1,(statement,len(re.findall(pattern,body14)))
        source=source[:begin14]+re.sub(pattern,'    RECORD14_CALL('+str(k)+','+statement[:-1]+');',body14)
    tail = '''
#include "record_diag14.inc"
#include "ge_rw184.inc"
size_t sho_prim161_executor_state_size(void){return psp_ge_state_size();}
static uint64_t small_fan_calls,small_fan_load,small_fan_sync,small_fan_draw;
void sho_prim161_executor_report(unsigned long long frame){
 record14_report(frame);
 fprintf(stderr,"PERF SMALL_FAN_EXECUTOR frame=%llu calls=%llu load_ns=%llu sync_ns=%llu draw_ns=%llu nested_record=1\\n",frame,(unsigned long long)small_fan_calls,(unsigned long long)small_fan_load,(unsigned long long)small_fan_sync,(unsigned long long)small_fan_draw);
 small_fan_calls=small_fan_load=small_fan_sync=small_fan_draw=0;
 fprintf(stderr,"PERF PRIM161_KERNEL frame=%llu skin_calls=%llu skin_vertices=%llu skin_total_ms=%.3f skin_caller_ms=%.3f skin_join_ms=%.3f vertex_calls=%llu vertex_vertices=%llu vertex_total_ms=%.3f vertex_caller_ms=%.3f vertex_join_ms=%.3f helper_core_masks=%llx/%llx inclusive_worker_times=1\\n",
 frame,(unsigned long long)geo120_stats.calls,(unsigned long long)geo120_stats.vertices,
 geo120_stats.total_ns/1e6,geo120_stats.caller_ns/1e6,geo120_stats.join_ns/1e6,
 (unsigned long long)geo122_stats.calls,(unsigned long long)geo122_stats.vertices,
 geo122_stats.total_ns/1e6,geo122_stats.caller_ns/1e6,geo122_stats.join_ns/1e6,
 (unsigned long long)geo120_stats.core_masks[2],(unsigned long long)geo122_stats.core_masks[2]);
 fprintf(stderr,"PERF PRIM180_LANES frame=%llu skin_prepare_ms=%.3f skin_helper_ms=%.3f vertex_prepare_ms=%.3f vertex_helper_ms=%.3f skin_helper_vertices=%llu vertex_helper_vertices=%llu nested_wall=1\\n",
 frame,geo120_stats.prepare_ns/1e6,geo120_stats.lane_ns[2]/1e6,geo122_stats.prepare_ns/1e6,geo122_stats.lane_ns[2]/1e6,
 (unsigned long long)geo120_stats.lane_vertices[2],(unsigned long long)geo122_stats.lane_vertices[2]);
 sprite180_report(frame);sho_rw184_consumer_report(frame);
 memset(&geo120_stats,0,sizeof geo120_stats);memset(&geo122_stats,0,sizeof geo122_stats);
}
#include "fog191.h"
#include "region197.h"
int sho_ge_region197_describe(const sho_prim161_view *v,sho_region197_desc *d){
 if(!v||!v->record||v->record->primitive>6||v->record->state_bytes!=psp_ge_state_size())return 0;
 psp_ge_state_load(v->record->state);
 *d=(sho_region197_desc){ge_fb_address(g_ge.fbp),g_ge.fbw,g_ge.fbfmt,g_ge.sc_x0,g_ge.sc_y0,g_ge.sc_x1,g_ge.sc_y1};
 /* Tiny through POINT/SPRITE: read only position bytes from owned spans.
    No projection/lighting/skinning, no live VRAM or indexed/morph reads. */
 unsigned n=v->record->count;
 if(VT_THROUGH(g_ge.vtype)&&!VT_INDEX(g_ge.vtype)&&!VT_WEIGHT(g_ge.vtype)&&VT_MORPH(g_ge.vtype)==1&&
    ((v->record->primitive==0&&n==1)||(v->record->primitive==6&&n==2))){
  int co,po,to,no,stride=vertex_layout(g_ge.vtype,&co,&po,&to,&no);
  if(stride>0&&po>=0&&(VT_POS(g_ge.vtype)==2||VT_POS(g_ge.vtype)==3)){
   float lo[2]={INFINITY,INFINITY},hi[2]={-INFINITY,-INFINITY};int known=1;
   for(unsigned i=0;i<n;i++){
    uint64_t address=(uint64_t)g_ge.vaddr+(uint64_t)i*stride+po;
    unsigned sz=VT_POS(g_ge.vtype)==2?4:8;
    const void *raw=address<=UINT32_MAX?sho_prim161_read(v->bank,v->record,(uint32_t)address,sz):NULL;
    if(!raw){known=0;break;}
    float xy[2];if(sz==4){int16_t q[2];memcpy(q,raw,4);xy[0]=q[0];xy[1]=q[1];}else memcpy(xy,raw,8);
    for(unsigned k=0;k<2;k++){
     if(!isfinite(xy[k])||xy[k]<-2048||xy[k]>2047){known=0;break;}
     if(xy[k]<lo[k])lo[k]=xy[k];if(xy[k]>hi[k])hi[k]=xy[k];
    }
   }
   if(known){
    int x0=(int)floorf(lo[0]),y0=(int)floorf(lo[1]);
    /* One-pixel conservative fringe includes POINT expansion and exclusive
       sprite corners, without depending on the exact subpixel raster rule. */
    int x1=(int)ceilf(hi[0]+1),y1=(int)ceilf(hi[1]+1);
    if(x0>d->x0)d->x0=x0;if(y0>d->y0)d->y0=y0;
    if(x1<d->x1)d->x1=x1;if(y1<d->y1)d->y1=y1;
    /* Empty/outside bounds keep full scissor, not an invalid truncated plan. */
    if(d->x1<d->x0||d->y1<d->y0)*d=(sho_region197_desc){ge_fb_address(g_ge.fbp),g_ge.fbw,g_ge.fbfmt,g_ge.sc_x0,g_ge.sc_y0,g_ge.sc_x1,g_ge.sc_y1};
   }
  }
 }
 return 1;
}
int sho_ge_fog191_describe(const sho_prim161_view *v,sho_fog191_desc *d){
 memset(d,0,sizeof *d);
 if(!v||!v->record||v->record->primitive>6||v->record->state_bytes!=psp_ge_state_size())return 0;
 psp_ge_state_load(v->record->state);
 d->target=ge_fb_address(g_ge.fbp);d->depth=ge_fb_address(g_ge.zbp);d->stride=g_ge.fbw;d->fmt=g_ge.fbfmt;
 d->primitive=v->record->primitive;d->count=v->record->count;d->va=g_ge.vaddr;d->ia=VT_INDEX(g_ge.vtype)?g_ge.iaddr:0;d->vtype=g_ge.vtype;
 d->texture=g_ge.tex_enable?g_ge.tex_addr:0;
 const sho_prim161_span *a=sho_prim161_find(v->bank,v->record,d->va,1);
 const sho_prim161_span *b=VT_INDEX(d->vtype)?sho_prim161_find(v->bank,v->record,d->ia,1):NULL;
 if(!a|| (VT_INDEX(d->vtype)&&!b))return 0;
 d->va_version=a->generation;d->ia_version=b?b->generation:0;
 memcpy(d->position,g_tl.world,48);memcpy(d->position+12,g_tl.view,48);memcpy(d->position+24,g_tl.proj,64);
 if(VT_WEIGHT(g_ge.vtype))memcpy(d->position+40,g_tl.bone,VT_WCOUNT(g_ge.vtype)*12*sizeof(float));
 if(VT_MORPH(g_ge.vtype)>1)memcpy(d->position+136,g_tl.morph_w,VT_MORPH(g_ge.vtype)*sizeof(float));
 d->viewport[0]=g_tl.vp_xs;d->viewport[1]=g_tl.vp_ys;
 d->viewport[2]=g_tl.vp_xc-g_tl.off_x;d->viewport[3]=g_tl.vp_yc-g_tl.off_y;
 d->viewport[4]=g_tl.vp_zs;d->viewport[5]=g_tl.vp_zc;
 d->scissor[0]=g_ge.sc_x0;d->scissor[1]=g_ge.sc_y0;d->scissor[2]=g_ge.sc_x1;d->scissor[3]=g_ge.sc_y1;
 d->clear=g_tl.clear_mode;d->clear_z=g_tl.clear_z;d->ztest=g_tl.ztest_enable;d->zwrite=!g_tl.zwrite_off;
 d->zfunc=g_tl.ztest_func;d->cull=g_tl.cull_enable|(g_tl.cull_ccw<<1);d->clamp=g_tl.depth_clamp;
 d->stencil=g_tl.blend.stencil_test;d->mask=g_tl.blend.pixel_mask;d->alpha_ref=g_tl.blend.alpha_ref;
 return 1;
}
int sho_prim161_execute(const sho_prim161_view *view){
 if(!view||!view->record||view->record->state_bytes!=psp_ge_state_size())return 0;
 sho_prim161_view_bind(view);
 sho_owned161_cpu.pc=view->record->pc;
#ifdef SHO_RECORD_DIAG14
 record14_active=(view->record->primitive==5||view->record->primitive==6)&&view->record->count<=64;
 memset(record14_stage,0,sizeof record14_stage);
 uint64_t record14_begin=record14_active?psp_os_mono_ns():0;
#ifdef SHO_BACKEND_DIAG15
 if(record14_active)sho_backend15_begin();
#endif
#endif
 int timed=view->record->primitive==5&&view->record->count<=8;
 uint64_t at=timed?psp_os_mono_ns():0;
 RECORD14_CALL(0,psp_ge_state_load(view->record->state));
 if(timed){uint64_t now=psp_os_mono_ns();small_fan_load+=now-at;at=now;}
    RECORD14_CALL(1,psp_ge_sync_backend());
 if(timed){uint64_t now=psp_os_mono_ns();small_fan_sync+=now-at;at=now;}
 if(view->record->primitive==10)do_block_transfer();
 else if(!view->record->rw184||!sho_rw184_direct(view->record->primitive,view->record->count))draw_prim(view->record->primitive,view->record->count);
 if(timed){small_fan_calls++;small_fan_draw+=psp_os_mono_ns()-at;}
#ifdef SHO_RECORD_DIAG14
#ifdef SHO_BACKEND_DIAG15
 if(record14_active)sho_backend15_end(&record14_backend);
#endif
 if(record14_active)record14_finish(view->record,psp_os_mono_ns()-record14_begin);
 record14_active=0;
#endif
 sho_prim161_view_bind(NULL);
 return 1;
}
'''
    # Retain the old implementations only in the existing differential host
    # fixture. Production planners read immutable fields without restoring GE.
    first=tail.index('int sho_ge_region197_describe(')
    last=tail.index('int sho_prim161_execute(',first)
    reference=tail[first:last].replace('sho_ge_region197_describe(', 'sho_ge_region197_describe_reference(').replace('sho_ge_fog191_describe(', 'sho_ge_fog191_describe_reference(')
    tail=tail[:first]+'#ifdef SHO_PLAN_DESCRIBE_ORACLE\n'+reference+'#endif\n#include "ge_plan_describe.inc"\n'+tail[last:]
    import os
    if os.environ.get('SHO_STATE289')=='1':
        # Claude 289: records carry registers only (ge_state289.inc).
        assert tail.count('psp_ge_state_load(')==3
        tail='\n#include "ge_state289.inc"\n'+tail.replace('psp_ge_state_load(','psp_ge_state_load_regs(')
    return prefix + source + tail, names


def decoder(source):
    # The runtime decoder's static texture/CLUT state must also be private.
    # Reuse its actual decoder, retaining bounds/padding/swizzle behavior.
    names = sorted(set(re.findall(r'^(?!static\b)[\w *]+\b(psp_render_\w+)\([^;{}]*\)\s*\{', source, re.M)))
    names += ['psp_render_software', 'psp_render_null']
    prefix = '#include "prim_executor161.h"\n'
    prefix += '\n'.join(f'#define {name} sho_owned161_{name}' for name in names) + '\n'
    prefix += '\n'.join(f'#define {a} {b}' for a, b in MEMORY_BINDINGS.items()) + '\n'
    return prefix + source


def write_sources(root, out):
    hle=(root/'repo/include/psprecomp/hle.h').read_text(encoding='utf-8')
    hle=re.sub(r'^#include "([^"/]+\.h)"',r'#include "psprecomp/\1"',hle,flags=re.M)
    hle=re.sub(r'^([\w *]+\b(psp_ge_\w+)\([^;{}]*\));',r'static \1;',hle,flags=re.M)
    (out/'hle-owned161.h').write_text(hle,encoding='utf-8')
    ge, names = executor((root / 'repo/src/hle/ge.c').read_text(encoding='utf-8'))
    a, b = out / 'ge-owned161.c', out / 'decode-owned161.c'
    a.write_text(ge, encoding='utf-8')
    b.write_text(decoder((root / 'repo/src/render.c').read_text(encoding='utf-8')), encoding='utf-8')
    return a, b, names


def frontend(source):
    """Control walk is still synchronous; PRIM preparation may be published."""
    def once(a,b):
        nonlocal source
        assert source.count(a)==1,(a,source.count(a))
        source=source.replace(a,b)
    once('''    /* Guest code is about to read what the GE drew. */
    psp_render_current()->finish();''','''    /* Control completion is not a borrow of rendered pixels. The Vita front
       owns RAM inputs and enqueues FINISH before this callback; actual guest
       pixel access remains fenced by the backend memory observer. */
    if(!sho_prim161_front_control_finish())psp_render_current()->finish();''')
    once('''    uint64_t at=psp_os_mono_ns();
    sho_draw_prim_body(type,count);''','''    const uint64_t capture185_at=psp_os_mono_ns();
    const int captured185=sho_prim161_front_submit(type,count);
    sho_capture185_ns+=psp_os_mono_ns()-capture185_at;sho_capture185_calls++;
    if(captured185){
        g_ge.drawn_vtype=g_ge.vtype;g_ge.drawn_prims++;return;
    }
    sho_serial220_reason=0x200u|(unsigned)type;
    const int serial161=sho_prim161_serial_begin();
    uint64_t at=psp_os_mono_ns();
    sho_draw_prim_body(type,count);
    sho_prim161_serial_end(serial161);''')
    once('''static void run_list_render(void *opaque) {
    ge_queue *q=opaque;''','''static void run_list_render(void *opaque) {
    const uint64_t control185_at=psp_os_mono_ns();
    const int scope161=sho_prim161_front_begin();
    ge_queue *q=opaque;''')
    once('''    if(backend->end_list)backend->end_list();
}''','''    if(backend->end_list)backend->end_list();
    sho_prim161_front_end(scope161);
    sho_control185_ns+=psp_os_mono_ns()-control185_at;sho_control185_lists++;
}''')
    once('''        uint32_t arg  = word & 0x00FFFFFF;''','''        uint32_t arg  = word & 0x00FFFFFF;
        sho_command184=q->list;
        /* Patches, BBOX, guest SIGNAL callbacks, immediate vertices and DMA
           retain their old coherent path after the earlier PRIM ticket. */
        sho_prim161_serial_scope serial161 __attribute__((cleanup(sho_prim161_serial_leave)))={0};
        if(cmd==GE_BEZIER||cmd==GE_SPLINE||cmd==GE_BBOX||cmd==GE_SIGNAL||cmd==GE_IMM_AP)
            {sho_serial220_reason=0x100u|cmd;serial161.restore=sho_prim161_serial_begin();}''')
    once('''            g_ge.xfer_start = arg;
            do_block_transfer();''','''            g_ge.xfer_start = arg;
            /* Claude 254: a transfer the light planner drops (packed shadow bytes
               for skipped flashlight passes) needs neither the worker nor a drain. */
            if(sho_light_skip254(xfer_addr(g_ge.xfer_src,g_ge.xfer_srcw),(g_ge.xfer_size&0x3FFu)+1u,((g_ge.xfer_size>>10)&0x3FFu)+1u,(arg&1u)?4u:2u)){g_ge.xfer_starts++;break;}
            if(!sho_prim161_front_submit(SHO_PRIM161_TRANSFER,0)){
                sho_xfer221_note();sho_serial220_reason=0x300u;int serial=sho_prim161_serial_begin();do_block_transfer();sho_prim161_serial_end(serial);
            }''')
    # Manual captures read raw VRAM outside the regular pointer observer.
    once('''    if (!g_cap_arming || g_cap_snapped || g_cap_n == 0) return;''','''    if (!g_cap_arming || g_cap_snapped || g_cap_n == 0) return;
    sho_prim161_front_drain();''')
    import os
    flash293=os.environ.get('SHO_FLASH293')=='1'
    if flash293:
        # Claude 293 (D13): a tagged NOP is the game's flashlight marker
        # (flash293.c); inside the light-view segment the PSP R8 shadow
        # packing transfer has no reader and is dropped like light254 did.
        nop='        case GE_NOP:\n            break;\n'
        assert source.count(nop)==1
        source=source.replace(nop,'        case GE_NOP:\n            if((arg>>16)==0xC1u)sho_flash293_front(arg);\n            break;\n')
        skip='            if(sho_light_skip254('
        assert source.count(skip)==1
        source=source.replace(skip,'            if(sho_flash293_front_xfer()){g_ge.xfer_starts++;break;}\n'+skip)
    if os.environ.get('SHO_GE_WALK_FAST')=='1':
        from prepare_ge_walk import prepare as prepare_walk
        source=source.replace('        sho_command184=q->list;\n','')
        source=prepare_walk(source,word_hook='sho_command184=q->list;')
    capture289='#include "ge_capture161.inc"'
    if os.environ.get('SHO_STATE289')=='1':
        capture289='#include "ge_state289.inc"\n#undef psp_ge_state_save\n#define psp_ge_state_save psp_ge_state_save_regs\n'+capture289
    flash293_head='#include "flash293.h"\nstatic void sho_flash293_front(uint32_t arg);\nstatic int sho_flash293_front_xfer(void);\n' if flash293 else ''
    flash293_tail='''
/* Claude 293: front side of the native flashlight markers. */
static int flash293_in_shadow;
uint64_t sho_flash293_front_records,sho_flash293_front_drops;
static void sho_flash293_front(uint32_t arg){
 sho_flash293_light l;const unsigned kind=(arg>>8)&15u,slot=arg&255u;
 if(!sho_flash293_slot(slot,kind,&l))return;
 if(kind==SHO_FLASH293_SHADOW_BEGIN)flash293_in_shadow=1;else if(kind==SHO_FLASH293_SHADOW_END)flash293_in_shadow=0;
 if(sho_prim161_front_light(&l,sizeof l))sho_flash293_front_records++;
}
static int sho_flash293_front_xfer(void){
 if(!flash293_in_shadow)return 0;
 const uint32_t src=xfer_addr(g_ge.xfer_src,g_ge.xfer_srcw),dst=xfer_addr(g_ge.xfer_dst,g_ge.xfer_dstw);
 if((src&0xFF000000u)!=0x04000000u||dst<PSP_RAM_BASE||dst>=PSP_RAM_BASE+PSP_RAM_SIZE)return 0;
 sho_flash293_front_drops++;return 1;
}
''' if flash293 else ''
    return flash293_head+'#include "rw184.h"\nstatic uint32_t sho_command184;\nstatic uint64_t sho_control185_ns,sho_control185_lists,sho_capture185_ns,sho_capture185_calls;\nstatic void sho_xfer221_note(void);\n#include "prim_front161.h"\n#define psp_render_current sho_prim161_front_backend\n'+source+'\n'+capture289+flash293_tail+'''
/* Claude 221: block transfers the front could not take (destination outside
   VRAM, or no source); one entry per descriptor, cumulative counts. */
static struct {uint32_t list,src,dst,srcw,dstw,srcpos,dstpos,size,start,pc;uint64_t calls;} sho_xfer221[8];
static unsigned sho_xfer221_n;static uint64_t sho_xfer221_overflow;
static void sho_xfer221_note(void){
 const uint32_t key[9]={sho_command184,g_ge.xfer_src,g_ge.xfer_dst,g_ge.xfer_srcw,g_ge.xfer_dstw,g_ge.xfer_srcpos,g_ge.xfer_dstpos,g_ge.xfer_size,g_ge.xfer_start};
 unsigned i;for(i=0;i<sho_xfer221_n;i++)if(!memcmp(&sho_xfer221[i].list,key,sizeof key))break;
 if(i==sho_xfer221_n){if(i==8){sho_xfer221_overflow++;return;}memcpy(&sho_xfer221[i].list,key,sizeof key);sho_xfer221[i].pc=psp_cpu.pc;sho_xfer221_n++;}
 sho_xfer221[i].calls++;
}
void sho_ge_front_report185(unsigned long long frame){
 for(unsigned i=0;i<sho_xfer221_n;i++)fprintf(stderr,"PERF XFER221 frame=%llu entry=%u list=%08X src=%08X srcw=%08X dst=%08X dstw=%08X srcpos=%08X dstpos=%08X size=%08X start=%08X pc=%08X calls=%llu overflow=%llu\\n",
  frame,i,sho_xfer221[i].list,sho_xfer221[i].src,sho_xfer221[i].srcw,sho_xfer221[i].dst,sho_xfer221[i].dstw,sho_xfer221[i].srcpos,sho_xfer221[i].dstpos,sho_xfer221[i].size,sho_xfer221[i].start,sho_xfer221[i].pc,(unsigned long long)sho_xfer221[i].calls,(unsigned long long)sho_xfer221_overflow);
 fprintf(stderr,"PERF FRONT185 frame=%llu lists=%llu control_wall_ms=%.3f capture_calls=%llu capture_wall_ms=%.3f nested_wall=1 capture_includes_publication_wait=1 no_added_join=1\\n",
 frame,(unsigned long long)sho_control185_lists,sho_control185_ns/1e6,(unsigned long long)sho_capture185_calls,sho_capture185_ns/1e6);
 sho_control185_ns=sho_control185_lists=sho_capture185_ns=sho_capture185_calls=0;
 static uint64_t commands229;
 fprintf(stderr,"PERF PHASE229 frame=%llu samples=%llu indexed=%llu textured=%llu entry_us=%.1f state_us=%.1f index_us=%.1f vertex_us=%.1f texspan_us=%.1f texver_us=%.1f commands=%llu sample_every=4\\n",
  frame,(unsigned long long)sho_phase229_samples,(unsigned long long)sho_phase229_indexed,(unsigned long long)sho_phase229_tex,
  sho_phase229_ns[0]/1e3,sho_phase229_ns[1]/1e3,sho_phase229_ns[2]/1e3,sho_phase229_ns[3]/1e3,sho_phase229_ns[4]/1e3,sho_phase229_ns[5]/1e3,
  (unsigned long long)(g_ge.commands-commands229));
 commands229=g_ge.commands;memset(sho_phase229_ns,0,sizeof sho_phase229_ns);sho_phase229_samples=sho_phase229_indexed=sho_phase229_tex=0;
}
'''
