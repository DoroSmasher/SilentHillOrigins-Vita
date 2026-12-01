"""P222 desktop oracle, cached objects, frozen inputs, optional batch transform.

Transform API: module.prepare(source: str) -> str or (str, statistics). Batches
once at O1 for practical desktop proof; adapters use the existing O2 build.
No Vita files or resources are built.
"""
from pathlib import Path
import argparse,concurrent.futures,hashlib,importlib.util,json,os,re,shutil,subprocess,sys,time
ROOT=Path(__file__).resolve().parents[1];SRC=ROOT.parent/'psprecomp-sifayne-origins'
REF=ROOT/'bringup/vita-game/vertex-write-watch';OUT=ROOT/'bringup/vita-game/codegen-lockstep'
parser=argparse.ArgumentParser();parser.add_argument('--transform',type=Path);parser.add_argument('--name',default='reference');parser.add_argument('--jobs',type=int,default=4);parser.add_argument('--opt',choices=['O1','O2'],default='O1');parser.add_argument('--renderer',choices=['software','gl'],default='software');parser.add_argument('--sas',choices=['global','pages','sync','guest-wait']);parser.add_argument('--sas-natural-window',action='store_true');parser.add_argument('--fpu',choices=['lean','m1']);parser.add_argument('--matrix',choices=['baseline','native']);parser.add_argument('--hle',choices=['baseline','native']);parser.add_argument('--ge-front',action='store_true');parser.add_argument('--ge-walk',action='store_true')
parser.add_argument('--guest-preempt',choices=['baseline','native'])
parser.add_argument('--reference-scratch',type=Path,help='Read-only W215 source/object cache; its receipt is still verified')
parser.add_argument('--sas-delay-us',type=int,default=0)
parser.add_argument('--host-wait-inventory',action='store_true')
parser.add_argument('--flashlight-trace',action='store_true')
parser.add_argument('--producer-admission',action='store_true')
parser.add_argument('--token-host-wait',action='store_true')
# Archived modes retain their defaults.
args=parser.parse_args()
if args.reference_scratch:REF=args.reference_scratch.resolve()
if args.token_host_wait and (args.sas!='sync' or not args.guest_preempt or args.renderer!='software' or args.producer_admission or args.host_wait_inventory or args.flashlight_trace):parser.error('--token-host-wait requires the isolated --sas sync --guest-preempt baseline|native software oracle')
if args.sas_delay_us<0 or args.sas_delay_us>1000000:parser.error('--sas-delay-us must be 0..1000000')
if args.sas_delay_us and (args.sas!='guest-wait' or args.guest_preempt!='native'):parser.error('Native mix delay is only for the P232 PC proof')
if args.guest_preempt and args.sas not in ('sync','guest-wait'):parser.error('--guest-preempt requires --sas sync or guest-wait')
if args.sas=='guest-wait' and args.guest_preempt!='native':parser.error('guest-wait requires --guest-preempt native (P232)')
if args.host_wait_inventory and (args.sas not in ('sync','guest-wait') or not args.guest_preempt):parser.error('--host-wait-inventory requires --sas sync|guest-wait and --guest-preempt')
if args.flashlight_trace and (args.sas!='sync' or args.guest_preempt!='baseline' or args.host_wait_inventory):parser.error('--flashlight-trace uses the synchronous frozen reference')
if args.producer_admission and (args.sas!='sync' or args.guest_preempt!='baseline' or args.host_wait_inventory or args.flashlight_trace or args.renderer!='software'):parser.error('--producer-admission is the isolated synchronous P236 prerequisite census')
if args.ge_walk and (args.ge_front or args.hle or args.fpu or args.matrix or args.sas or args.transform):parser.error('--ge-walk uses its own command-walk adapter')
if args.ge_front and (args.hle or args.fpu or args.matrix or args.sas or args.transform or args.renderer!='software'):parser.error('--ge-front pairs captures under the software oracle')
if args.hle and (args.fpu or args.matrix or args.sas or args.transform):parser.error('--hle uses its own bookkeeping adapters')
if args.fpu and args.transform:parser.error('--fpu supplies its own frozen transform')
if args.matrix and (args.fpu or args.transform):parser.error('--matrix supplies its own transform')
if args.sas_natural_window and args.sas not in ('global','pages'):parser.error('--sas-natural-window requires --sas')
if not args.name.replace('-','').replace('_','').isalnum():parser.error('name must be a simple directory name')
OUT.mkdir(parents=True,exist_ok=True);frozen=OUT/'inputs';frozen.mkdir(exist_ok=True)
ZIG=ROOT.parent/'silent-hill-origins-2x/native-port/psprecomp-check/tools/zig-x86_64-windows-0.15.2/zig.exe'
SDL=SRC/'tools/sdl2/SDL2-2.32.10'
receipt=json.loads((REF/'build-receipt.json').read_text());units=[]
for name in receipt['sources']:
    if name.endswith('build_vertex_write_watch.py'):break
    if name.endswith('.c'):units.append(Path(name))
if not (frozen/'manifest.json').exists():
    generated=frozen/'generated';generated.mkdir(exist_ok=True)
    for p in (SRC/'bringup/generated').glob('*'):
        if p.suffix in ['.c','.h']:shutil.copy2(p,generated/p.name)
    shutil.copy2(SRC/'inputs/BOOT.fixed.elf',frozen/'BOOT.fixed.elf')
    shutil.copy2(Path(os.environ['SHO_ROUTE_PAD']),frozen/'route.pad')
    shutil.copytree(REF/'vfs',frozen/'vfs',dirs_exist_ok=True)
    # Freeze all compiled adapter sources and their local include trees too.
    shutil.copytree(REF/'runtime',frozen/'runtime',dirs_exist_ok=True)
    for p in units:
        if p.parent==REF:shutil.copy2(p,frozen/p.name)
    manifest={str(p.relative_to(frozen)):hashlib.sha256(p.read_bytes()).hexdigest() for p in frozen.rglob('*') if p.is_file() and p.suffix not in ['.o','.log','.sha256']}
    (frozen/'manifest.json').write_text(json.dumps(manifest,indent=2))
else:
    manifest=json.loads((frozen/'manifest.json').read_text())
    for name,digest in manifest.items():
        if hashlib.sha256((frozen/name).read_bytes()).hexdigest()!=digest:raise RuntimeError('Frozen input changed: '+name)
build=OUT/args.name;build.mkdir(exist_ok=True);cache=OUT/'objects';cache.mkdir(exist_ok=True)
if args.matrix:
    import matrix_desktop
    matrix_headers=ROOT/'vita_game/tests/matrix_inputs' if args.matrix=='baseline' else ROOT/'vita_game'
    (build/'vfpu_c.h').write_text(matrix_desktop.instrument((matrix_headers/'vfpu_c.h').read_text()))
    (build/'mmul148.h').write_text((matrix_headers/'mmul148.h').read_text())
if args.hle:
    for name,digest in json.loads((ROOT/'vita_game/tests/hle_inputs/manifest.json').read_text()).items():
        if hashlib.sha256((ROOT/'vita_game/tests/hle_inputs'/name).read_bytes()).hexdigest()!=digest:raise RuntimeError('Frozen HLE baseline changed: '+name)
    wall_headers=ROOT/'vita_game/tests/hle_inputs' if args.hle=='baseline' else ROOT/'vita_game'
    (build/'wall44.h').write_text((wall_headers/'wall44.h').read_text())
if args.ge_front:
    import ge_capture_desktop
    ge_capture_desktop.prepare((frozen/'runtime/src/hle/ge.c').read_text(),build)
if args.ge_walk:
    import prepare_ge_walk
    opcode_rows=prepare_ge_walk.describe((frozen/'runtime/src/hle/ge.c').read_text())
    (build/'ge-walk-opcodes.json').write_text(json.dumps(opcode_rows,indent=2))
    tables=[]
    for label,field in [('names','name'),('kinds','kind'),('fast','fast')]:
        typename='unsigned char' if field=='fast' else 'char *const'
        values=','.join(f'[{op}]='+str(int(row[field])) if field=='fast' else f'[{op}]='+json.dumps(row[field]) for op,row in opcode_rows.items())
        tables.append(f'static const {typename} walk_{label}[256]={{'+values+'};')
    (build/'ge_walk_types.h').write_text('\n'.join(tables))
# A failed rebuild must not leave a previous successful receipt behind.
(build/'build.json').unlink(missing_ok=True)
env=os.environ.copy();env['ZIG_GLOBAL_CACHE_DIR']=str(ROOT/'bringup/zig-global-cache');env['ZIG_LOCAL_CACHE_DIR']=str(OUT/'zig-local-cache')
flags=['-std=gnu11','-fwrapv','-fno-sanitize=undefined','-DPSPRECOMP_TRACE','-DHAVE_SDL2','-DHAVE_SHO_GPU','-DSDL_MAIN_HANDLED','-DSHO_RENDER_SCALE=1','-DSHO_DEBUG_HOST',
 '-I'+str(frozen/'runtime/include'),'-I'+str(SRC),'-I'+str(SRC/'gpu'),'-I'+str(SDL/'include'),'-I'+str(frozen/'generated'),'-I'+str(ROOT/'vita_game'),'-I'+str(REF)]
header_hash=hashlib.sha256(b''.join(p.read_bytes() for p in sorted((frozen/'runtime/include').rglob('*.h')))+(frozen/'generated/sho_funcs.h').read_bytes()).hexdigest()
compiled=[];reused=[]
def compile_source(source,optimization,extra=()):
    if args.token_host_wait and not source.name.startswith('batch-'):extra=[*extra,'-DSHO_TOKEN_HOST_WAIT']
    if args.guest_preempt:extra=[*extra,'-DSHO_GUEST_PREEMPT_PROFILE','-DSHO_GUEST_PREEMPT']
    if args.matrix:extra=[*extra,'-ffp-contract=off','-DSHO_MATRIX_VECTOR_TEST']
    if args.fpu:extra=[*extra,'-ffp-contract=off','-I'+str(ROOT/'vita_game/tests/m1_inputs')]
    command=[str(ZIG),'cc','-'+optimization,*flags,*extra]
    dependencies=(ROOT/'vita_game/lockstep.h').read_bytes()
    if args.guest_preempt:dependencies+=(ROOT/'vita_game/guest_preemption.h').read_bytes()
    if args.host_wait_inventory and not source.name.startswith('batch-'):dependencies+=(ROOT/'vita_game/host_wait_inventory.h').read_bytes()
    if args.flashlight_trace and not source.name.startswith('batch-'):dependencies+=(ROOT/'vita_game/flashlight_trace.h').read_bytes()
    if args.producer_admission and not source.name.startswith('batch-'):dependencies+=(ROOT/'vita_game/producer_admission.h').read_bytes()
    if args.token_host_wait and not source.name.startswith('batch-'):dependencies+=(ROOT/'vita_game/token_host_wait.h').read_bytes()+(ROOT/'vita_game/token_contract_trace.h').read_bytes()+(ROOT/'vita_game/sas_scheduler.h').read_bytes()
    if '-DSHO_SAS_ASYNC' in extra:dependencies+=(ROOT/'vita_game/sas_async.h').read_bytes()
    if args.sas in ('sync','guest-wait') and not source.name.startswith('batch-'):dependencies+=(ROOT/'vita_game/sas_result_trace.h').read_bytes()+(ROOT/'vita_game/sas_scheduler.h').read_bytes()
    if args.fpu:dependencies+=b''.join(p.read_bytes() for p in sorted((ROOT/'vita_game/tests/m1_inputs').glob('*')) if p.is_file() and p.suffix in ['.c','.h','.py','.json'])
    if args.matrix:dependencies+=(build/'vfpu_c.h').read_bytes()+(build/'mmul148.h').read_bytes()+b''.join(p.read_bytes() for p in sorted((ROOT/'vita_game').glob('*.h')))+b''.join(p.read_bytes() for p in sorted((ROOT/'vita_game/tests/matrix_inputs').glob('*')) if p.is_file())
    if args.ge_front and not source.name.startswith('batch-'):dependencies+=b''.join(p.read_bytes() for p in sorted((ROOT/'vita_game').glob('*.h')))+(build/'capture-baseline.inc').read_bytes()+(ROOT/'vita_game/ge_capture161.inc').read_bytes()
    if args.ge_walk and not source.name.startswith('batch-'):dependencies+=(ROOT/'vita_game/ge_walk_profile.h').read_bytes()+(build/'ge_walk_types.h').read_bytes()
    if args.hle:dependencies+=(build/'wall44.h').read_bytes()+(ROOT/'vita_game/hle_profile.h').read_bytes()
    key=hashlib.sha256(source.read_bytes()+repr(command).encode()+header_hash.encode()+dependencies).hexdigest()
    obj=cache/(source.stem+'-'+key[:20]+'.o')
    if obj.exists():reused.append(str(obj));return obj
    start=time.monotonic();r=subprocess.run([*command,'-c',str(source),'-o',str(obj)],env=env,capture_output=True)
    obj.with_suffix('.log').write_bytes(r.stdout+r.stderr)
    if r.returncode:raise RuntimeError(str(source)+'\n'+r.stderr.decode(errors='replace')[-5000:])
    compiled.append(str(obj));print('compiled',source.name,round(time.monotonic()-start,2),'s',flush=True);return obj
objects=[];replace_names={'host.c','debug_host.c','hle.c','sched.c','ge.c','desktop.c','misc.c','mem.c'}
IOFM=os.environ.get('SHO_LOCKSTEP_IOFILEMGR')   # fab30: build THIS iofilemgr.c instead of the reference object
if IOFM:replace_names.add('iofilemgr.c')
if args.sas:replace_names.add('sascore.c')
if args.host_wait_inventory:replace_names.add('os.c')
if args.producer_admission:replace_names.add('threadman.c')
if args.token_host_wait:replace_names.add('threadman.c')
if args.hle:replace_names.update({'clock.c','ktimer.c','display.c','interrupt.c','os.c'})
sas_flags=['-DSHO_SAS_ASYNC','-DSAS_PENDING_PROFILE'] if args.sas in ('global','pages') else ['-DSAS_RESULT_TRACE'] if args.sas=='sync' else ['-DSAS_RESULT_TRACE','-DSHO_SAS_GUEST_WAIT'] if args.sas=='guest-wait' else []
if args.sas=='pages':sas_flags+=['-DSHO_SAS_PAGE_FENCES']
for i,p in enumerate(units):
    if p.name=='batch-009.c':continue
    if p.name not in replace_names:
        obj=REF/f'unit-{i}.o'
        expected=receipt['sources'].get(str(obj))
        if not expected or hashlib.sha256(obj.read_bytes()).hexdigest()!=expected:raise RuntimeError('W215 object no longer matches its receipt: '+str(obj))
        objects.append(obj);continue
    original=frozen/'runtime'/p.relative_to(REF/'runtime') if p.is_relative_to(REF/'runtime') else frozen/p.name if p.parent==REF else p
    if IOFM and p.name=='iofilemgr.c':original=Path(IOFM)
    text=original.read_text(encoding='utf-8')
    if args.hle and p.name in {'hle.c','sched.c','clock.c','ktimer.c','display.c','interrupt.c','os.c','ge.c'}:
        import hle_desktop
        text=hle_desktop.prepare(p.name,text,args.hle=='native')
    if p.name=='sascore.c':
        from prepare_sas_async import prepare as async_sas
        if args.sas=='guest-wait':
            from prepare_sas_guest_wait import prepare as parked_sas
            text=parked_sas(text)
            if args.sas_delay_us:
                text+='\nvoid sas_async_test_hold(void){psp_os_sleep_until_ns(psp_os_mono_ns()+'+str(args.sas_delay_us*1000)+'ull);}\n'
        elif args.sas=='sync':
            from prepare_sas118 import prepare as sync_sas
            text=sync_sas(text,(ROOT/'vita_game/sas_mt118.inc').read_text(encoding='utf-8'))
        else:text=async_sas(text,(ROOT/'vita_game/sas_mt118.inc').read_text(encoding='utf-8'),(ROOT/'vita_game/sas_async.inc').read_text(encoding='utf-8'))
    elif p.name=='host.c':
        text=text.replace('psp_mem_set_write_observer(sho_vertex_watch_write);sho_vertex_watch_init();','')
        text=text.replace('psp_hle_set_host_work(work);','psp_hle_set_host_work(hle_profile_work);' if args.hle else '')
        if args.hle:text='#include "hle_profile.h"\n'+text
        text=text.replace('if(interactive || getenv("SHO_REALTIME"))psp_clock_realtime(1);','psp_clock_realtime(0);')
        text=text.replace('static void completed_frame(uint32_t addr,uint32_t stride,uint32_t fmt) {','static void completed_frame(uint32_t addr,uint32_t stride,uint32_t fmt) { lockstep_frame();')
        text=text.replace('origins_debug_init();','origins_debug_init();lockstep_initialize();'+('matrix_profile_init();' if args.matrix else 'hle_profile_init();' if args.hle else 'ge_walk_profile_init();' if args.ge_walk else ''))
        if args.ge_walk:text='#include "ge_walk_profile.h"\n'+text
        if args.matrix:text='#include "matrix_profile.h"\n'+text
        if args.renderer=='software':
            text=text.replace('if(origins_gpu_init())return 30;','if(psp_render_select("software") || psp_render_current()->init(480,272))return 30;')
            text=text.replace(' origins_gpu_report();',' /* No GL context exists in the software oracle. */')
    elif p.name=='debug_host.c':
        text=text[:text.index('#include "auto_run.inc"')]+(ROOT/'vita_game/lockstep_route.inc').read_text()
        if args.hle:text='#include "hle_profile.h"\n'+text.replace('fprintf(stderr,"LOCKSTEP PRESET', 'hle_profile_stage(4);fprintf(stderr,"LOCKSTEP PRESET')
        if args.ge_walk:text='#include "ge_walk_profile.h"\n'+text.replace('fprintf(stderr,"LOCKSTEP PRESET','ge_walk_profile_stage(4);fprintf(stderr,"LOCKSTEP PRESET')
        if args.sas in ('sync','guest-wait'):text='#include "sas_result_trace.h"\n'+text.replace('fprintf(stderr,"LOCKSTEP PRESET','sas_result_stage(4);fprintf(stderr,"LOCKSTEP PRESET')
        if args.ge_front:text='extern void ge_capture_profile_stage(unsigned);\n'+text.replace('fprintf(stderr,"LOCKSTEP PRESET','ge_capture_profile_stage(4);fprintf(stderr,"LOCKSTEP PRESET')
        start=text.index('extern void sho_original_delta_clamp(void);')
        end=text.index('static void queue(int command)',start)
        text=text[:start]+text[end:] # original batch-022 keeps the retail clamp
    elif p.name=='hle.c':
        text=text.replace('void psp_hle_call(uint32_t nid) {','void psp_hle_call(uint32_t nid) { lockstep_hle(nid);')
        if args.sas in ('sync','guest-wait'):
            text='#include "sas_result_trace.h"\n'+text.replace('            g_fn[i]();','            sas_result_call sas_call=sas_result_begin(nid,g_entry[i].name);g_fn[i]();sas_result_end(&sas_call);')
        if args.guest_preempt:
            from prepare_guest_preemption import hle as protected_hle
            text=protected_hle(text)
        if args.token_host_wait:
            text='#include "token_contract_trace.h"\n'+text.replace('            sas_result_call sas_call=', '            token_contract_call contract_call=token_contract_begin(nid);sas_result_call sas_call=')
            text=text.replace('sas_result_end(&sas_call);','sas_result_end(&sas_call);token_contract_end(&contract_call);')
    elif p.name=='sched.c':
        if args.sas in ('sync','guest-wait'):
            from prepare_sas_scheduler import prepare as native_scheduler
            text=native_scheduler(text)
        if args.guest_preempt:
            from prepare_hle_overhead import scheduler as bookkeeping
            from prepare_guest_preemption import scheduler as preemption
            text=preemption(bookkeeping(text))
            if args.guest_preempt=='baseline':
                # Same compiled probes; no scheduling change in the synchronous
                # PC reference. Reuse all instrumented game-batch objects.
                anchor='void psp_sched_probe_preempt(uint32_t pc){'
                assert text.count(anchor)==1
                text=text.replace(anchor,anchor+'\n __atomic_store_n(&psp_sched_probe_pending,0,__ATOMIC_RELAXED);return;',1)
        text+='\n'+(ROOT/'vita_game/lockstep_threads.inc').read_text()
    elif p.name=='misc.c':
        text=text.replace('const uint32_t buttons = g_hold_buttons | g_script_buttons | host;',
                          'const uint32_t buttons = lockstep_pad(g_hold_buttons | g_script_buttons | host,g_ctrl_polls);')
    elif p.name=='mem.c':
        if args.sas=='guest-wait':
            from prepare_sas_guest_wait import memory as lifetime_memory
            text=lifetime_memory(text)
        if args.sas in ('global','pages'):
            from prepare_mem_inline import prepare as inline_memory
            from prepare_claude_sp import prepare_memory as window_memory
            from prepare_sas_async import memory as async_memory
            # RAW205 is off in this oracle. Its extra macro line is absent
            # from the production fast-memory transform's source contract.
            text=text.replace('    if (psp_raw205_map[0]) psp_raw205_read(addr, (unsigned)sizeof(TYPE)); \\\n','')
            text=text.replace('g_write_observer = observer ? observer : sho_vertex_watch_write;','g_write_observer = observer;')
            text=window_memory(inline_memory(text))
            text+='\n'+(ROOT/'vita_game/claude_sp.inc').read_text(encoding='utf-8')+'\n'+(ROOT/'vita_game/memory_lease.inc').read_text(encoding='utf-8')
            text=async_memory(text,pages=args.sas=='pages')
        # The old software backend reaches the physical VRAM mirrors when
        # sampling the room's 512x512 texture at 04170000. Model the same
        # 2-MiB backing, not an enlarged/fabricated buffer or ignored fault.
        # PPSSPP Core/MemMap.cpp maps 04200000/04400000/04600000 as mirrors.
        normalizer='''#include <psprecomp/mem.h>
static uint32_t lockstep_vram_address(uint32_t address){
 uint32_t physical=address&PSP_ADDR_MASK;
 return physical>=0x04000000u&&physical<0x04800000u
  ?0x04000000u+((physical-0x04000000u)&0x001fffffu):physical;
}
'''
        text=text.replace('addr & PSP_ADDR_MASK','lockstep_vram_address(addr)')
        text=text.replace('addr&PSP_ADDR_MASK','lockstep_vram_address(addr)')
        text=normalizer+text
        if args.flashlight_trace:
            from prepare_flashlight_trace import memory as flashlight_memory
            text=flashlight_memory(text)
    elif p.name=='ge.c':
        if args.ge_walk:
            import prepare_ge_walk
            text='#include "ge_walk_profile.h"\n'+prepare_ge_walk.prepare(text,word_hook='lockstep_ge(q->list,word);ge_walk_profile_word(cmd);',span_hook='ge_walk_profile_burst(burst)')
        else:text=text.replace('        uint32_t cmd  = word >> 24;','        lockstep_ge(q->list,word);\n        uint32_t cmd  = word >> 24;')
        if args.token_host_wait:text='#include "token_contract_trace.h"\n'+text.replace('lockstep_ge(q->list,word);','lockstep_ge(q->list,word);token_contract_word(q->id,q->list,word);')
        if args.ge_front:
            import ge_capture_desktop
            text=ge_capture_desktop.prepare(text,build)
        if args.flashlight_trace:
            from prepare_flashlight_trace import prepare as flashlight_trace
            text=flashlight_trace(text)
    elif p.name=='desktop.c':
        # No SDL callback may affect emulated queue depth. The original misc.c
        # virtual speaker already schedules exact sample-time waits.
        text=text.replace('if(device){psp_audio_set_output(audio_push);psp_audio_set_pending(audio_pending);}','/* Lockstep uses the virtual guest-clock speaker, no SDL output sink. */')
    if args.host_wait_inventory and p.name in ('os.c','sched.c','hle.c','ge.c'):
        from prepare_host_wait_inventory import prepare as inventory
        text=inventory(p.name,text)
    if args.producer_admission and p.name in ('sched.c','hle.c','ge.c','mem.c','threadman.c'):
        from prepare_producer_admission import prepare as admission
        text=admission(p.name,text)
    if args.token_host_wait and p.name in ('sched.c','hle.c','ge.c','mem.c','threadman.c'):
        import prepare_token_host_wait as host_wait
        text=getattr(host_wait,{'sched.c':'scheduler','hle.c':'hle','ge.c':'ge','mem.c':'memory','threadman.c':'callbacks'}[p.name])(text)
    target=build/p.name;target.write_text('#include "lockstep.h"\n'+text,encoding='utf-8')
    delay_flags=['-DSAS_ASYNC_TEST'] if p.name=='sascore.c' and args.sas_delay_us else []
    if (args.producer_admission or args.token_host_wait) and p.name=='threadman.c':delay_flags+=['-I'+str(frozen/'runtime/src/hle')]
    if IOFM and p.name=='iofilemgr.c':delay_flags+=['-I'+str(Path(IOFM).parent)]
    objects.append(compile_source(target,'O2',['-include',str(ROOT/'vita_game/vertex_write_watch.h'),*sas_flags,*delay_flags]))
if args.ge_walk:
    text=(ROOT/'vita_game/lockstep.c').read_text().replace('void lockstep_frame(void){','void lockstep_frame(void){ge_walk_profile_frame();').replace('void lockstep_stage(unsigned value){','void lockstep_stage(unsigned value){ge_walk_profile_stage(value);')
    target=build/'lockstep.c';target.write_text('#include "ge_walk_profile.h"\n'+text)
    objects.append(compile_source(target,'O2'))
    objects.append(compile_source(ROOT/'vita_game/ge_walk_profile.c','O2',['-I'+str(build)]))
if args.hle or args.ge_front:
    text=(ROOT/'vita_game/lockstep.c').read_text()
    if args.ge_front:
        text=text.replace('void lockstep_frame(void){','void lockstep_frame(void){ge_capture_profile_frame();')
        text=text.replace('void lockstep_stage(unsigned value){','void lockstep_stage(unsigned value){ge_capture_profile_stage(value);')
        text='extern void ge_capture_profile_frame(void);\nextern void ge_capture_profile_stage(unsigned);\n'+text
        target=build/'lockstep.c';target.write_text(text)
        objects.append(compile_source(target,'O2'))
        import prepare_prim161
        target=build/'decode-owned.c';target.write_text(prepare_prim161.decoder((frozen/'runtime/src/render.c').read_text()))
        objects.append(compile_source(target,'O2',['-ffunction-sections','-fdata-sections']))
        objects.append(compile_source(ROOT/'vita_game/prim_executor161.c','O2'))
if args.hle:
    text=(ROOT/'vita_game/lockstep.c').read_text()
    text=text.replace('void lockstep_frame(void){','void lockstep_frame(void){hle_profile_frame();')
    text=text.replace('void lockstep_stage(unsigned value){','void lockstep_stage(unsigned value){hle_profile_stage(value);')
    target=build/'lockstep.c';target.write_text('#include "hle_profile.h"\n'+text)
    objects.append(compile_source(target,'O2'))
    objects.append(compile_source(ROOT/'vita_game/hle_profile.c','O2'))
    wall_source=build/'wall44.c';wall_source.write_text((wall_headers/'wall44.c').read_text())
    objects.append(compile_source(wall_source,'O2'))
elif not args.ge_front and not args.ge_walk:
    if args.sas in ('sync','guest-wait'):
        text=(ROOT/'vita_game/lockstep.c').read_text(encoding='utf-8')
        if args.flashlight_trace:
            text='#include "flashlight_trace.h"\nextern void flashlight_trace_initialize(const char*);\nextern void flashlight_trace_frame(unsigned);\nextern void flashlight_trace_stage(unsigned);\n'+text
            text=text.replace(' trace=open_output("trace.bin");',' flashlight_trace_initialize(directory);trace=open_output("trace.bin");')
            text=text.replace('void lockstep_frame(void){frames++;','void lockstep_frame(void){frames++;flashlight_trace_frame((unsigned)frames);')
            text=text.replace('void lockstep_stage(unsigned value){','void lockstep_stage(unsigned value){flashlight_trace_stage(value);')
            text=text.replace(' checking=1;',' flashlight_trace_observer(1);checking=1;')
            text=text.replace(' checking=0;',' checking=0;flashlight_trace_observer(0);')
        if args.host_wait_inventory:
            text='#include "host_wait_inventory.h"\n'+text.replace('void lockstep_stage(unsigned value){','void lockstep_stage(unsigned value){host_wait_stage(value);')
        if args.producer_admission:
            text='#include "producer_admission.h"\n'+text.replace('void lockstep_stage(unsigned value){','void lockstep_stage(unsigned value){producer_admission_stage(value);')
            text=text.replace(' checking=1;',' producer_admission_observer(1);checking=1;')
            text=text.replace(' checking=0;',' checking=0;producer_admission_observer(0);')
        text=text.replace('void lockstep_stage(unsigned value){','void lockstep_stage(unsigned value){sas_result_stage(value);')
        if args.sas=='guest-wait':
            text=text.replace('  fclose(trace);trace=NULL;exit(0);','  sas_async_report(1);fclose(trace);trace=NULL;exit(0);')
            text='#include "sas_async.h"\n'+text
        target=build/'lockstep.c';target.write_text('#include "sas_result_trace.h"\n'+text,encoding='utf-8')
        objects.append(compile_source(target,'O2',sas_flags))
        objects.append(compile_source(ROOT/'vita_game/sas_result_trace.c','O2',sas_flags))
    else:objects.append(compile_source(ROOT/'vita_game/lockstep.c','O2',sas_flags+(['-DSAS_NATURAL_WINDOW'] if args.sas_natural_window else [])))
if args.matrix:
    import matrix_desktop
    inputs=ROOT/'vita_game/tests/matrix_inputs'
    for name,digest in json.loads((inputs/'manifest.json').read_text()).items():
        if hashlib.sha256((inputs/name).read_bytes()).hexdigest()!=digest:raise RuntimeError('Matrix baseline changed: '+name)
    for name in ['matrix105.c','matrix106.c','matrix107.c','vfpu_c.c']:
        origin=inputs/name if args.matrix=='baseline' else ROOT/'vita_game'/name
        text=origin.read_text()
        text=text.replace('#ifdef __ARM_NEON','#if defined(__ARM_NEON) || defined(SHO_MATRIX_VECTOR_TEST)')
        if name=='matrix105.c':
            text=text.replace(' uint32_t dst=r_a0;', ' matrix_profile_enter(1);\n uint32_t dst=r_a0;',1)
            text=text.replace('sho_matrix105_reference();return;', 'sho_matrix105_reference();matrix_profile_leave(1);return;')
            text=text.replace('r_v0=dst;functions105++;','r_v0=dst;functions105++;matrix_profile_leave(1);')
        text=matrix_desktop.instrument(text)
        target=build/name;target.write_text(text)
        objects.append(compile_source(target,'O2'))
    objects.append(compile_source(ROOT/'vita_game/matrix_desktop.c','O2'))
    objects.append(compile_source(ROOT/'vita_game/claude_pool.c','O2'))
if args.guest_preempt:
    objects.append(compile_source(ROOT/'vita_game/guest_probe_profile.c','O2'))
if args.host_wait_inventory:
    objects.append(compile_source(ROOT/'vita_game/host_wait_inventory.c','O2'))
if args.producer_admission:
    objects.append(compile_source(ROOT/'vita_game/producer_admission.c','O2'))
if args.token_host_wait:
    objects.append(compile_source(ROOT/'vita_game/token_host_wait.c','O2'))
    objects.append(compile_source(ROOT/'vita_game/token_contract_trace.c','O2'))
if args.fpu:
    for name in ['lean177.c','fpu_fast68.c']:
        objects.append(compile_source(ROOT/'vita_game/tests/m1_inputs'/name,'O2'))
transform=None;transform_hash=None
if args.matrix:
    import matrix_desktop
    transform=matrix_desktop.prepare
if args.fpu:
    import m1_desktop
    transform=m1_desktop.prepare if args.fpu=='m1' else m1_desktop.baseline
    transform_hash=hashlib.sha256((ROOT/'vita_game/tests/m1_inputs/manifest.json').read_bytes()).hexdigest()
if args.transform:
    path=args.transform.resolve();spec=importlib.util.spec_from_file_location('lockstep_batch_transform',path)
    sys.path.insert(0,str(path.parent))
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module);transform=module.prepare
    transform_hash=hashlib.sha256(path.read_bytes()).hexdigest()
batches=sorted((frozen/'generated').glob('batch-*.c'));assert len(batches)==38
functions=sorted({int(value,16) for p in batches for value in re.findall(r'static void psp_body_([0-9A-F]{8})\(',p.read_text(encoding='utf-8'))})
(build/'functions.json').write_text(json.dumps(functions))
batch_sources=[];changed=[];transform_stats={}
for p in batches:
    source=p.read_text(encoding='utf-8');text=transform(source) if transform else source
    if isinstance(text,tuple) and len(text)==2:
        text,stats=text;transform_stats[p.name]=stats
    if not isinstance(text,str):raise TypeError('prepare() must return a C source string')
    if args.guest_preempt:
        from prepare_guest_preemption import batch as preempt_batch
        text=preempt_batch(text,frozen=True)
    if text!=source:
        changed.append(p.name);target=build/p.name;target.write_text(text,encoding='utf-8');p=target
    batch_sources.append(p)
with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:
    objects+=list(pool.map(lambda p:compile_source(p,args.opt),batch_sources))
exe=build/'lockstep.exe';command=[str(ZIG),'cc',*flags,*map(str,objects),*(['-Wl,--gc-sections'] if args.ge_front else []),'-luser32','-lgdi32',str(SDL/'lib/x64/SDL2.lib'),'-o',str(exe)]
r=subprocess.run(command,env=env,capture_output=True);(build/'link.log').write_bytes(r.stdout+r.stderr)
if r.returncode:raise RuntimeError(r.stderr.decode(errors='replace')[-5000:])
if not (build/'SDL2.dll').exists():shutil.copy2(REF/'SDL2.dll',build/'SDL2.dll')
metadata=dict(exe=str(exe),exe_sha256=hashlib.sha256(exe.read_bytes()).hexdigest(),transform=str(args.transform) if args.transform else None,
 transform_sha256=transform_hash,transform_statistics=transform_stats,changed_batches=changed,optimization=args.opt,renderer=args.renderer,sas=args.sas,sas_natural_window=args.sas_natural_window,fpu=args.fpu,matrix=args.matrix,hle=args.hle,ge_front=args.ge_front,ge_walk=args.ge_walk,guest_preempt=args.guest_preempt,sas_delay_us=args.sas_delay_us,compiled=len(compiled),reused=len(reused),
 token_host_wait=args.token_host_wait,producer_admission=args.producer_admission,flashlight_trace=args.flashlight_trace,host_wait_inventory=args.host_wait_inventory,frozen_manifest_sha256=hashlib.sha256((frozen/'manifest.json').read_bytes()).hexdigest(),objects={str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in objects})
(build/'build.json').write_text(json.dumps(metadata,indent=2));print(json.dumps({k:v for k,v in metadata.items() if k!='objects'},indent=2),flush=True)
