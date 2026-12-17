"""Separate ARM game build. Never consumes the desktop's x86 object files."""
from pathlib import Path
import concurrent.futures, hashlib, json, os, re, subprocess, sys, zipfile, shutil
# Fable PX: ported physics functions, found by their PHYS_ENTRY(addr) definitions.
# Fable PX: g1_plugin.c / g1_pstream.c (RenderWare plugin registry and stream
# services, boot-time, not physics) passed only stubbed unit tests and faulted on
# the device at boot in fab22 (read32 at 0 under 08995B18's engine call): they
# stay guest code. cosf/sinf are P83's newlib calls (prepare_trig305), so
# g1_trig.c leaves them alone.
PHYSICS_UNPROVEN={'g1_plugin.c','g1_pstream.c'}
PHYSICS_ELSEWHERE={'088F932C','088F9568'}
# builder (2026-11-25): the players' build (SHO_PLAYER_PACK = the builder's pack, builder/pack_builder.py): only the
# game's code and the few units made from the player's image are made and compiled here, our objects come prebuilt
# (libsho.a) and the link and packaging are replayed from our build's record. See player_finish.
PLAYER=Path(os.environ['SHO_PLAYER_PACK']).resolve() if os.environ.get('SHO_PLAYER_PACK') else None
PLAYER_UNITS=('game-movie_table','game-debug_data','game-inflate_lift','native-guest134','native-mesh117')
# builder (2026-11-25): SHO_AUDIT_ROOT_READS=<file>: every file this run opens (Python's own reads and imports) and,
# through -MD, every header the compiler reads, written to <file> at the end: what the players' build needs of ours.
AUDIT=os.environ.get('SHO_AUDIT_ROOT_READS')
if AUDIT:
    import atexit
    _AUDIT_SEEN=set()
    def _audit(event,args):
        if event=='open' and args and isinstance(args[0],(str,bytes,os.PathLike)):
            try:_AUDIT_SEEN.add(os.path.abspath(os.fsdecode(args[0])))
            except Exception:pass
    sys.addaudithook(_audit)
    def _audit_write():
        seen=set(_AUDIT_SEEN)|{os.path.abspath(m.__file__) for m in list(sys.modules.values()) if getattr(m,'__file__',None)}
        out=Path(os.environ.get('SHO_BUILD_OUT','.'))
        for d in out.glob('*.d'):
            seen|={os.path.abspath(x.replace('\\ ',' ')) for x in re.split(r'(?<!\\)\s+',d.read_text(errors='replace').replace('\\\n',' ')) if x and not x.endswith(':')}
        Path(AUDIT).write_text('\n'.join(sorted(seen))+'\n',encoding='utf-8')
    atexit.register(_audit_write)
PHYSICS_SOURCES=[] if PLAYER else [p for p in sorted((Path(__file__).resolve().parent/'physics').glob('*.c')) if p.name not in PHYSICS_UNPROVEN]
# s4b: the world-collision segment query is answered by vita_game/monster/world_collision.inc
# (host copy of the level mesh); the physics port's transcription of it is renamed out.
WCOL_NATIVE=os.environ.get('SHO_WCOL_NATIVE','1')!='0'
WCOL_RETIRED={'0892DA48','0892D318','0892D7E0'} if WCOL_NATIVE else set()
PHYSICS_TARGETS=(json.loads((PLAYER/'build_record.json').read_text(encoding='utf-8'))['physics_targets'] if PLAYER else
                 sorted({a for p in PHYSICS_SOURCES for a in re.findall(r'PHYS_ENTRY\(([0-9A-F]{8})\)',p.read_text(encoding='utf-8'))}-PHYSICS_ELSEWHERE-WCOL_RETIRED))
ROOT=Path(__file__).resolve().parents[1]
# Fable fab33: .inc files only ever pasted into generated batches (their text is
# in the batch signature already); native objects never include them, so an
# edit must not rebuild all 42 native objects.
BATCH_ONLY_INC={'rw_raster_native.inc','anim_native.inc','atomic_refresh_native.inc','camera_frustum_native.inc','frame_pace.inc','libc_native.inc','name_lookup_native.inc','palette_memo.inc','skin_a.inc','skin_a4.inc','skin_b.inc','skin_c.inc'}
SDK=Path(os.environ.get('SHO_VITASDK',str(ROOT/'tools/vita-native/vitasdk'))).resolve()
# Builder: the game's code made from the player's image (builder/make_game_code.py --out GAME): GAME/generated and
# GAME/optimization; default: this worktree's bringup/.
GAME=Path(os.environ.get('SHO_GAME_CODE',str(ROOT/'bringup'))).resolve()
OUT=Path(os.environ.get('SHO_BUILD_OUT',str(ROOT/'bringup/vita-game'))).resolve()
PORT_VERSION='0.3.0'   # the port's version, as in CHANGELOG.md and the release tag: the first line of boot.log
VERSION='02.20'
# VERSION is the pipeline/base version: APP_VER and the validator's choice of
# checks follow it. An experiment build only adds a label (SHO_BUILD_LABEL,
# e.g. c101), which names its package and boot line, never the checks.
LABEL=os.environ.get('SHO_BUILD_LABEL','')
NATIVE_INTRO=os.environ.get('SHO_NATIVE_INTRO')=='1'
if LABEL and not re.fullmatch(r'[a-z][a-z0-9]{0,7}',LABEL):raise ValueError('SHO_BUILD_LABEL must be [a-z][a-z0-9]{0,7}')
RELEASE=VERSION+('-'+LABEL if LABEL else '')
OUT.mkdir(parents=True,exist_ok=True)
CC=SDK/'bin/arm-vita-eabi-gcc.exe'
# builder (2026-11-25): the build record, OUT/build_record.json: every unit's source and flags and every SDK command
# in order, with the paths as <OUT> <GAME> <SDK> <ROOT>. The players' builder replays it for the units made from
# their image and links our prebuilt objects; it never needs our sources or this script.
import threading
_REC_LOCK=threading.Lock();RECORD={'units':{},'commands':[],'physics_targets':PHYSICS_TARGETS}
def _ph(value):
    s=str(value)
    for mark,path in (('<OUT>',OUT),('<GAME>',GAME),('<SDK>',SDK),('<ROOT>',ROOT)):
        s=s.replace(str(path),mark).replace(str(path).replace('\\','/'),mark)
    return s
COMMON=['-std=gnu11','-O2','-g','-ffp-contract=off','-ffunction-sections','-fdata-sections',
        *(['-DSHO_WRITE_GRANULE_SHIFT='+os.environ['SHO_GRANULE_SHIFT']] if os.environ.get('SHO_GRANULE_SHIFT') else []),   # Fable AB2
        '-DPSPRECOMP_TRACE','-I'+str(OUT/'generated'),'-I'+str(ROOT/'repo/include'),
        '-I'+str(GAME/'generated'),'-I'+str(ROOT/'gpu'),'-I'+str(ROOT/'vita_game'),
        # builder (2026-11-25): the work folders' paths out of the debug info, so that every player's eboot.bin is
        # byte-identical to ours (rc5p: same code, but the SELF header carried the ELF's size and hash)
        '-ffile-prefix-map='+str(ROOT)+'=ROOT','-ffile-prefix-map='+str(OUT)+'=OUT','-ffile-prefix-map='+str(GAME)+'=GAME']   # rc6x: the tree (ours / the pack) too
if os.environ.get('SHO_NRW','1')=='0':COMMON+=['-DSHO_NRW_OFF']
if os.environ.get('SHO_RELEASE')=='1':COMMON+=['-DSHO_RELEASE=1']   # the players' build: short debug menu, no log lines (debug.c, log126.c)   # NRW WP4: no nrw objects, so no seams either
if os.environ.get('SHO_FN82')=='1':
    COMMON+=['-DSHO_FN82_BUILD']
    if os.environ.get('SHO_FN82_FULL')=='1':COMMON+=['-DSHO_FN82_FULL=1']
    if os.environ.get('SHO_FN82_SET')=='n5':COMMON+=['-DSHO_FN82_COARSE=1']
    if os.environ.get('SHO_FN82_AB')=='1':COMMON+=['-DSHO_FN82_AB=1']
CALLBACK_PROFILE=os.environ.get('SHO_CALLBACK_PROFILE')=='1'
NATIVE_SAVEDATA=os.environ.get('SHO_NATIVE_SAVEDATA')=='1'
if NATIVE_SAVEDATA:COMMON+=['-DSHO_NATIVE_SAVEDATA']
if CALLBACK_PROFILE:
    if any(os.environ.get(k)=='1' for k in ('SHO_FN82','SHO_FRAME_DIAG','SHO_GAME_NATIVE_AB')):
        raise ValueError('N8 callback profile uses fixed N7 kernels, excludes older diagnostics')
    COMMON+=['-DSHO_CALLBACK_PROFILE']
    from prepare_callback_profile import write_header
    (OUT/'generated').mkdir(exist_ok=True)
    write_header(OUT/'generated')
GUEST_PREEMPT=os.environ.get('SHO_GUEST_PREEMPT')=='1'
GUEST_COST_PROFILE=os.environ.get('SHO_GUEST_COST_PROFILE')=='1'
if GUEST_COST_PROFILE:
    if any(os.environ.get(k)=='1' for k in ('SHO_FN82','SHO_FRAME_DIAG','SHO_CALLBACK_PROFILE','SHO_MODEL_COST_PROFILE','SHO_STARTUP_NATIVE_TRACE','SHO_GAME_NATIVE_AB','SHO_RW_RAM_READS_AB')):
        raise ValueError('Guest callback cost profile must run alone with fixed accepted kernels')
    if os.environ.get('SHO_GAME_NATIVE')!='1' or os.environ.get('SHO_NATIVE_MODEL_GEOMETRY')!='1':
        raise ValueError('Guest cost profile requires the P38 native game/model routes')
    COMMON+=['-DSHO_GUEST_COST_PROFILE']
if os.environ.get('SHO_MODEL_COST_PROFILE')=='1':
    if os.environ.get('SHO_NATIVE_MODEL_GEOMETRY')!='1' or os.environ.get('SHO_GAME_NATIVE')!='1':
        raise ValueError('Draw cost profile requires the current native model/game entries')
    if CALLBACK_PROFILE or any(os.environ.get(k)=='1' for k in ('SHO_FN82','SHO_FRAME_DIAG','SHO_STARTUP_NATIVE_TRACE','SHO_GAME_NATIVE_AB','SHO_RW_RAM_READS_AB')):
        raise ValueError('Do not combine bounded draw cost profile with older diagnostics or kernel A/B')
TOKEN_HOST_WAIT=os.environ.get('SHO_TOKEN_HOST_WAIT')=='1'
SAFE_STDIO=os.environ.get('SHO_FRAME_DIAG')=='1' or os.environ.get('SHO_SAFE_STDIO')=='1'
# Bench F1 data recorder (sho_bench_rec.c, bench/SHO_REC_FORMAT.md): scene input + the renderer's N2 output of recorded frames.
BENCH_REC=os.environ.get('SHO_BENCH_REC')=='1'
if os.environ.get('SHO_VRW')=='1' and BENCH_REC:
    raise ValueError('SHO_VRW (the Vita RenderWare driver dev build) owns drawing: no SHO_BENCH_REC')
F1_UNITS=('asset','arc','scene','pass','draw','index','cache','rw_adapter','shadow','gxm_uniforms','sector_draw')   # F1 E5b: vita_game/f1/*.c in the shadow build (f1_gxm.c's other half is in the renderer); E5d: + sector_draw
REC_WRAPPED=('0886B790','08869CB0','088A5A28','0883A20C','0887E264','088276E0')   # rec1 (+ anim1: 088276E0, the graph update the anim step holds): renamed to native_reference_* in SHO_BENCH_REC builds (sho_rec_sim.c wraps them)
rec_wrapped_found=set()
if BENCH_REC and (os.environ.get('SHO_BENCH')!='1' or os.environ.get('SHO_N1_FLOW')=='1' or os.environ.get('SHO_N2_CAPTURE')=='1'):
    raise ValueError('SHO_BENCH_REC needs SHO_BENCH=1 and owns the N2 capture: no SHO_N1_FLOW / SHO_N2_CAPTURE')
BASELINE_P278=os.environ.get('SHO_BASELINE_P278')=='1'
if BASELINE_P278:
    if not GUEST_PREEMPT or os.environ.get('SHO_SAS_GUEST_WAIT')!='1' or TOKEN_HOST_WAIT:
        raise ValueError('p278 baseline requires P229/P232 ON and token-host-wait OFF')
    if any(os.environ.get(k)=='1' for k in ('SHO_GE_ASYNC','SHO_SAS_ASYNC','SHO_SCALE1')):
        raise ValueError('p278 baseline excludes GE async, SAS snapshot and scale1')
    COMMON+=['-DSHO_BASELINE_P278','-DSHO_F273_ENABLED=0']
if TOKEN_HOST_WAIT and not GUEST_PREEMPT:
    raise ValueError('SHO_TOKEN_HOST_WAIT requires SHO_GUEST_PREEMPT=1')
if os.environ.get('SHO_SAS_GUEST_WAIT')=='1' and not GUEST_PREEMPT:
    raise ValueError('SHO_SAS_GUEST_WAIT requires SHO_GUEST_PREEMPT=1 (P232); parked audio otherwise starves')
if GUEST_PREEMPT:COMMON+=['-DSHO_GUEST_PREEMPT']
if os.environ.get('SHO_GE_WALK_FAST')=='1':
    COMMON+=['-DSHO_GE_WALK_FAST']
if os.environ.get('SHO_SAS_GUEST_WAIT')=='1' and os.environ.get('SHO_SAS_ASYNC')=='1':
    raise ValueError('Choose SAS guest wait or the archived snapshot experiment, not both')
if os.environ.get('SHO_SAS_ASYNC')=='1' and os.environ.get('SHO_SAS_PAGE_FENCES')=='1':
    COMMON+=['-DSHO_SAS_PAGE_FENCES']
def run(tool,*args):
    RECORD['commands'].append({'tool':tool,'args':[_ph(a) for a in args]})
    log=OUT/(tool+'.log')
    with log.open('wb') as stream:
        result=subprocess.run([str(SDK/'bin'/f'{tool}.exe'),*map(str,args)],cwd=ROOT,stdout=stream,stderr=subprocess.STDOUT)
    if result.returncode:raise RuntimeError(f'{tool} failed, see {log}:\n'+log.read_text(errors='replace')[-2500:])
    print(tool,'OK',flush=True)

if os.environ.get('SHO_NATIVE_PARTICLE_FIELD')=='1':
    if os.environ.get('SHO_A2_NATIVE_FIELD')=='1' or os.environ.get('SHO_A2_NATIVE')=='1':
        raise ValueError('Use the N6 shared particle wrapper or the archived A2 root override, not both')
if os.environ.get('SHO_GAME_NATIVE')=='1':
    if any(os.environ.get(k)=='1' for k in ('SHO_FN82','SHO_PARTICLES_NATIVE_AB','SHO_A2_NATIVE')):
        raise ValueError('N7 semantic candidate excludes FN82, archived N6 AB and full A2')
if os.environ.get('SHO_NATIVE_FRAME_MATRICES')=='1':
    if os.environ.get('SHO_GAME_NATIVE')!='1' or os.environ.get('SHO_GAME_NATIVE_AB')=='1':
        raise ValueError('Semantic frame matrices require fixed accepted N7 game native routing')
if os.environ.get('SHO_RW_RAM_READS_AB')=='1':
    if os.environ.get('SHO_NATIVE_RW_RAM_READS')!='1' or os.environ.get('SHO_GAME_NATIVE')!='1':
        raise ValueError('RW memory A/B requires native RW reads and the game iteration boundary')
    if CALLBACK_PROFILE or os.environ.get('SHO_GAME_NATIVE_AB')=='1':
        raise ValueError('RW memory A/B must not mix callback timers or N7 variants')
import time as _time
_T0=_time.time();_TL=[_T0]
def stage(name):
    """fast1: wall time of each build stage, appended to <OUT>/build-times.txt"""
    now=_time.time()
    with open(OUT/'build-times.txt','a',encoding='utf8') as f:f.write('%-28s +%6.1f s  total %6.1f s\n'%(name,now-_TL[0],now-_T0))
    _TL[0]=now
GATE_CACHE=ROOT/'bringup/gate-cache'
def gate_run(command,inputs):
    """fast1: run a gate check once per distinct input. The key is the checker's command and the bytes of
    the checker and of every input file; a pass is stored with its output and replayed; a failure is
    never stored, so a changed file always runs the real check."""
    h=hashlib.sha256(json.dumps([str(c) for c in command]).encode())
    for f in [Path(command[1])]+list(inputs):h.update(str(f).encode()+b'\0'+Path(f).read_bytes())
    hit=GATE_CACHE/(h.hexdigest()+'.txt')
    if hit.is_file():
        sys.stdout.write(hit.read_text(encoding='utf8'));print('GATE cached '+Path(command[1]).name+' '+str(command[2]),flush=True);return 0
    r=subprocess.run([str(c) for c in command],capture_output=True,text=True,errors='replace')
    sys.stdout.write(r.stdout+r.stderr);sys.stdout.flush()
    if r.returncode==0:GATE_CACHE.mkdir(parents=True,exist_ok=True);hit.write_text(r.stdout+r.stderr,encoding='utf8')
    return r.returncode
def vrw_pins_check():
    """vrw_pinned.sha256: the boundary, the generator, the checker and the platform layer are
    pinned; a change fails the build until its new hash is approved."""
    bad=[];seen=set()
    for line in (ROOT/'vita_game/vrw_pinned.sha256').read_text(encoding='utf8').splitlines():
        if not line.strip() or line.startswith('#'):continue
        want,path=line.split(None,1)
        got=hashlib.sha256((ROOT/path.strip()).read_bytes()).hexdigest();seen.add(path.strip())
        if got!=want:bad.append('%s %s (pinned %s)'%(got,path.strip(),want))
    required={'vita_game/prepare_vrw.py','vita_game/vrw_game.c','vita_game/vrw_oldpath.c','vita_game/vrw_present.inc','vita_game/check_vrw_pure.py','vita_game/check_guest_growth.py','vita_game/guest_approved.txt'}
    for m in sorted(required-seen):bad.append('missing pin for '+m)
    for b in bad:print('VRW_PIN changed: '+b,flush=True)
    if bad:raise SystemExit('VRW_PIN: pinned boundary files changed; the new hashes need approval')
    print('VRW_PIN ok',flush=True)
def vrw_build(objects):
    import subprocess
    vrw=ROOT/'vita_game/vrw';check=ROOT/'vita_game/check_vrw_pure.py'
    DEV=os.environ.get('SHO_BUILDER')!='1'   # the player's builder runs none of our dev gates (public-builder-no-dev-gates)
    if DEV:vrw_pins_check()
    if os.environ.get('SHO_UI_RASTER_NATIVE')=='1':raise SystemExit('VRW: bug8 (SHO_UI_RASTER_NATIVE=1, PSP-copy swizzle and libjpeg fallback) may not be built with the Vita driver')
    if os.environ.get('SHO_BRIGHT_NATIVE')=='1' and os.environ.get('SHO_VRW_POSTFX','1')=='1':raise SystemExit('VRW: SHO_BRIGHT_NATIVE=1 (gamma_native.c) and postfx both replace the brightness curve: set SHO_VRW_POSTFX=0 or drop SHO_BRIGHT_NATIVE')
    r=subprocess.run([sys.executable,str(ROOT/'vita_game/check_guest_growth.py'),str(ROOT)]) if DEV else subprocess.CompletedProcess([],0)   # no new PSP dependence in hand-written code
    if r.returncode:raise SystemExit('GUEST_GROWTH: new PSP dependence needs approval (guest_approved.txt)')
    # the platform-free core (vita_game/vrw/) and the Vita backend (vita_game/vrw_gxm/) are checked
    # apart: the core may name no platform at all (the game will be ported to other platforms)
    gxm=ROOT/'vita_game/vrw_gxm'
    sources=sorted(vrw.glob('*.c'))+sorted(vrw.glob('*.h'))
    drv=[p for d in (vrw,gxm) for p in sorted(d.rglob('*')) if p.is_file()]   # fast1: everything these checks read or include
    r=subprocess.CompletedProcess([],gate_run([sys.executable,check,'src','--core',CC,SDK,vrw,*sources],drv) if DEV else 0)
    if r.returncode:raise SystemExit('VRW_PURE: the driver core breaks VRW_RULES_RU.md (no PSP, no platform)')
    backend=sorted(gxm.glob('*.c'))+sorted(gxm.glob('*.h'))
    if not backend:raise SystemExit('VRW_PURE: no Vita backend in vita_game/vrw_gxm')
    r=subprocess.CompletedProcess([],gate_run([sys.executable,check,'src',CC,SDK,os.pathsep.join((str(gxm),str(vrw))),*backend],drv) if DEV else 0)
    if r.returncode:raise SystemExit('VRW_PURE: the Vita backend breaks VRW_RULES_RU.md (no PSP)')
    core=[];gxm_built=[]
    for c in sorted(vrw.glob('*.c')):
        print(compile_one(('vrwlib-'+c.stem,c)),flush=True)
        core.append(OUT/('vrwlib-'+c.stem+'.o'))
    for c in sorted(gxm.glob('*.c')):
        print(compile_one(('vrwgxm-'+c.stem,c)),flush=True)
        gxm_built.append(OUT/('vrwgxm-'+c.stem+'.o'))
    nm=str(SDK/'bin/arm-vita-eabi-nm.exe')
    r=subprocess.CompletedProcess([],gate_run([sys.executable,check,'obj','--core',nm,SDK,*core],core) if DEV else 0)
    if r.returncode:raise SystemExit('VRW_PURE: the driver core calls outside the backend interface')
    r=subprocess.CompletedProcess([],gate_run([sys.executable,check,'obj','--backend',nm,SDK,*gxm_built],gxm_built) if DEV else 0)
    if r.returncode:raise SystemExit('VRW_PURE: the Vita backend calls outside the allowed list')
    built=core+gxm_built
    objects.extend(built)
    return built
def compile_one(item):
    name,source=item;obj=OUT/(name+'.o');log=OUT/(name+'.log')
    if name=='native-renderer' and os.environ.get('SHO_FOG_SCOPE')=='1':
        from prepare_fog_scope import renderer as scoped_renderer
        text=scoped_renderer(ROOT,OUT,source.read_text(encoding='utf8'))
        source=OUT/'generated/fog-scope-renderer.c';source.write_text(text,encoding='utf8')
    if os.environ.get('SHO_LOCATION_TOUR')=='1' and name in ('native-renderer','native-debug'):
        from prepare_location_tour import renderer as tour_renderer,debug as tour_debug
        text=source.read_text(encoding='utf8')
        text=tour_renderer(OUT,text) if name=='native-renderer' else tour_debug(text)
        source=OUT/'generated'/('tour-'+name+'.c');source.write_text(text,encoding='utf8')
    if os.environ.get('SHO_OVERLAY_NATIVE')=='1' and name in ('native-renderer','native-debug'):
        from prepare_overlay_native import renderer as overlay_renderer,debug as overlay_debug
        text=source.read_text(encoding='utf8')
        text=overlay_renderer(ROOT,OUT,text) if name=='native-renderer' else overlay_debug(text)
        source=OUT/'generated'/('overlay-'+name+'.c');source.write_text(text,encoding='utf8')
    if os.environ.get('SHO_EARLY_SHADER_PREP')=='1' and name=='native-renderer':
        from prepare_shader_startup import renderer as startup_renderer
        text=startup_renderer(ROOT,OUT,source.read_text(encoding='utf8'))
        source=OUT/'generated/shader-startup-renderer.c';source.write_text(text,encoding='utf8')
    if os.environ.get('SHO_TOUR_SHADER_BUNDLE')=='1' and name=='native-renderer':
        from prepare_tour_shader_bundle import renderer as bundled_renderer
        text=bundled_renderer(ROOT,OUT,source.read_text(encoding='utf8'))
        source=OUT/'generated/bundled-renderer.c';source.write_text(text,encoding='utf8')
    if GUEST_COST_PROFILE and name in ('native-wall44','native-game_native_control','native-frame_hierarchy_native','native-model_geometry_native','native-static_model_native'):
        from prepare_guest_cost_profile import prepare_native as guest_cost_native
        text,coverage=guest_cost_native(name,source.read_text(encoding='utf-8'))
        source=OUT/'generated'/('guest-cost-'+name+'.c');source.write_text(text,encoding='utf-8')
        (OUT/'generated'/('guest-cost-coverage-'+name+'.json')).write_text(json.dumps(coverage,indent=2)+'\n')
    if name=='native-claude_leaf' and (os.environ.get('SHO_A2_NATIVE_FIELD')=='1' or os.environ.get('SHO_A2_NATIVE')=='1'):
        from prepare_a2_native import leaf as native_field_registration
        text=native_field_registration(source.read_text(encoding='utf-8'),full=os.environ.get('SHO_A2_NATIVE')=='1')
        source=OUT/'generated/a2-field-claude_leaf.c'
        if not source.exists() or source.read_text(encoding='utf-8')!=text:source.write_text(text,encoding='utf-8')
    if TOKEN_HOST_WAIT and name in ('native-renderer','native-prim_front161','native-gu118','native-rw184','native-rw189','native-rw115','native-mesh117'):
        from prepare_token_host_wait import native as producer_native
        text=producer_native(source.read_text(encoding='utf-8'))
        source=OUT/'generated'/('producer-'+name+'.c')
        if not source.exists() or source.read_text(encoding='utf-8')!=text:source.write_text(text,encoding='utf-8')
    if GUEST_PREEMPT:
        from prepare_guest_preemption import native,NATIVE_GUEST_UNITS
        if name.removeprefix('native-') in NATIVE_GUEST_UNITS and name.startswith('native-'):
            text=native(source.read_text(encoding='utf-8'))
            source=OUT/'generated'/('preempt-'+name+'.c')
            if not source.exists() or source.read_text(encoding='utf-8')!=text:source.write_text(text,encoding='utf-8')
    if CALLBACK_PROFILE and name.startswith('native-'):
        from prepare_callback_profile import prepare as callback_profile
        text,coverage=callback_profile(name,source.read_text(encoding='utf-8'))
        if coverage:
            source=OUT/'generated'/('callback-'+name+'.c')
            if not source.exists() or source.read_text(encoding='utf-8')!=text:source.write_text(text,encoding='utf-8')
            (OUT/'generated'/('callback-coverage-'+name+'.json')).write_text(json.dumps(coverage,indent=2)+'\n')
    if os.environ.get('SHO_MODEL_COST_PROFILE')=='1' and name in ('native-ngu','native-game_native_control'):
        from prepare_model_cost_profile import prepare as model_cost_prepare,prepare_control
        text,coverage=(model_cost_prepare if name=='native-ngu' else prepare_control)(source.read_text(encoding='utf-8'))
        source=OUT/'generated'/('model-cost-'+name+'.c')
        source.write_text(text,encoding='utf-8')
        (OUT/'generated'/('model-cost-coverage-'+name+'.json')).write_text(json.dumps(coverage,indent=2)+'\n')
    if os.environ.get('SHO_FN82')=='1':
        from prepare_fn82_native import prepare as prepare_fn82_native
        text,coverage82=prepare_fn82_native(name,source.read_text(encoding='utf-8'))
        if coverage82:
            source=OUT/'generated'/('fn82-'+name+'.c')
            if not source.exists() or source.read_text(encoding='utf-8')!=text:source.write_text(text,encoding='utf-8')
            (OUT/'generated'/('fn82-coverage-'+name+'.json')).write_text(json.dumps(coverage82,indent=2)+'\n')
    if os.environ.get('SHO_FRAME_DIAG')=='1':
        from prepare_frame_diag import prepare as prepare_frame_diag
        text,coverage=prepare_frame_diag(name,source.read_text(encoding='utf-8'))
        if coverage:
            coverage['source_input']=str(source.relative_to(ROOT))
            coverage['source_sha256']=hashlib.sha256(source.read_bytes()).hexdigest()
            coverage['timed_sha256']=hashlib.sha256(text.encode('utf-8')).hexdigest()
            source=OUT/'generated'/('timed-'+name+'.c')
            if not source.exists() or source.read_text(encoding='utf-8')!=text:source.write_text(text,encoding='utf-8')
            (OUT/'generated'/('coverage-'+name+'.json')).write_text(json.dumps(coverage,indent=2)+'\n')
    flags=COMMON.copy()
    if name=='native-renderer' and os.environ.get('SHO_STARTUP_NATIVE_TRACE')=='1':flags+=['-finstrument-functions','-g1']
    if name=='native-watch' and os.environ.get('SHO_STARTUP_NATIVE_TRACE')=='1':flags+=['-DSHO_STARTUP_NATIVE_TRACE']
    if name=='native-rw189' and os.environ.get('SHO_NATIVE_RW_RAM_READS')=='1':flags+=['-DSHO_RW_RAM_READS']
    if name=='native-rw189' and os.environ.get('SHO_NGU_NO_SHADOW')=='1':flags+=['-DSHO_NGU_NO_SHADOW']   # P76
    if name=='native-matrix105' and os.environ.get('SHO_MATRIX_SEMANTIC')=='1':flags+=['-DSHO_MATRIX_SEMANTIC']   # P83
    if name=='native-ngu' and os.environ.get('SHO_SUBTREE_TIMER')=='1':flags+=['-DSHO_NGU_TIMERS']   # P77
    if name.startswith('native-physics-') and os.environ.get('SHO_SUBTREE_TIMER')=='1':flags+=['-DSHO_NGU_TIMERS']   # fab23t: physics root bucket 0x7E
    if os.environ.get('SHO_SUBTREE_TIMER')=='1':   # P82: timed functions of native units
        from prepare_subtree_timer import UNIT_TIMED
        flags+=['-Dpsp_func_%s=sho_timed_%s'%(a,a) for a in UNIT_TIMED.get(name.removeprefix('native-'),{})]
    if name in ('native-rw189','native-game_native_control') and os.environ.get('SHO_RW_RAM_READS_AB')=='1':flags+=['-DSHO_RW_RAM_READS_AB']
    if name=='native-claude_leaf' and os.environ.get('SHO_GAME_NATIVE')=='1':flags+=['-DSHO_GAME_NATIVE']
    if name in ('native-claude_leaf','native-game_native_control') and os.environ.get('SHO_GAME_NATIVE_AB')=='1':flags+=['-DSHO_GAME_NATIVE_AB']
    if name=='native-simulation_a2' and os.environ.get('SHO_NATIVE_FIELD_PAIR')=='1':flags+=['-DSHO_NATIVE_FIELD_PAIR']
    if name=='native-claude_leaf' and os.environ.get('SHO_NATIVE_LIT_PARTICLES')=='1':flags+=['-DSHO_NATIVE_LIT_PARTICLES']
    if name in ('native-claude_leaf','native-simulation_a2') and os.environ.get('SHO_NATIVE_PARTICLE_FIELD')=='1':flags+=['-DSHO_NATIVE_PARTICLE_FIELD']
    if name=='native-claude_leaf' and os.environ.get('SHO_PARTICLES_NATIVE_AB')=='1':flags+=['-DSHO_PARTICLES_NATIVE_AB']
    if os.environ.get('SHO_FRAME_DIAG')=='1':flags+=['-DSHO_FRAME_DIAG=1']
    if NATIVE_INTRO and name=='native-renderer':flags+=['-DSHO_NATIVE_INTRO=1']
    if name=='native-renderer' and os.environ.get('SHO_N1_CAPTURE')=='1':flags+=['-DSHO_N1_CAPTURE']
    if name=='native-renderer' and os.environ.get('SHO_N1_FLOW')=='1':flags+=['-DSHO_N1_FLOW']
    if name=='native-renderer' and os.environ.get('SHO_N2_CAPTURE')=='1':flags+=['-DSHO_N2_CAPTURE']
    if name in ('native-renderer','native-claude_leaf') and os.environ.get('SHO_NGX_DEBUG_FAST')=='1':flags+=['-DSHO_NGX_DEBUG_FAST=1']
    if name=='native-renderer' and 'SHO_NGX_NATIVE_SCALE' in os.environ:
        assert os.environ['SHO_NGX_NATIVE_SCALE'] in ('1','2')
        flags+=['-DSHO_NGX_NATIVE_SCALE='+os.environ['SHO_NGX_NATIVE_SCALE']]
    if name=='native-renderer' and os.environ.get('SHO_NGX_RESTORE_FOG')=='1':flags+=['-DSHO_NGX_RESTORE_FOG=1']
    if name=='native-renderer' and os.environ.get('SHO_AB78')=='1':flags+=['-DSHO_AB78=1']   # P78 diagnostic
    if name=='native-renderer' and os.environ.get('SHO_AB79')=='1':flags+=['-DSHO_AB79=1']   # P79 diagnostic
    if name=='native-renderer' and os.environ.get('SHO_ABF1')=='1':flags+=['-DSHO_ABF1=1']   # Fable AB1 diagnostic
    if name=='native-renderer' and os.environ.get('SHO_ABW1')=='1':flags+=['-DSHO_ABW1=1']   # Fable W1 diagnostic
    if name=='native-animation_a1' and os.environ.get('SHO_ABA1')=='1':flags+=['-DSHO_ABA1=1']   # Fable A1 diagnostic
    if name=='native-animation_a1' and os.environ.get('SHO_ANIM_VITA','1')!='0':flags+=['-DSHO_ANIM_VITA=1']   # Fable s2
    if name=='native-chars_mc' and os.environ.get('SHO_CHARCTL_NATIVE','1')=='0':flags+=['-DSHO_CHARCTL_BUILD_OFF=1']   # vrw188
    if name.startswith('native-zlib_') or name=='native-inflate_host':flags+=['-DZ_PREFIX','-DNO_GZIP','-w']   # Fable Z1
    if name.startswith('native-ffatrac-'):flags+=['-I'+str(ROOT/'vita_game/third_party/ffmpeg_atrac'),'-Wno-pointer-sign']   # vrw274: FFmpeg's ATRAC3 files, unmodified
    if name=='native-f1_arc':flags+=['-DZ_PREFIX','-DNO_GZIP','-I',str(ROOT/'vita_game/third_party/zlib123')]   # F1 E5b: SH.ARC entries through the build's zlib 1.2.3
    if name=='native-renderer' and os.environ.get('SHO_NGX_NO_ASYNC')=='1':flags+=['-DSHO_NGX_NO_ASYNC']   # P93 diagnostic
    if name=='native-renderer' and os.environ.get('SHO_NGX_FX_DIAG')=='1':flags+=['-DSHO_NGX_FX_DIAG=1']   # Fable fab37d diagnostic
    if os.environ.get('SHO_VRW')=='1' and name in ('native-renderer','native-ngu','native-vrw_game','native-vrw_oldpath','native-camera_native','native-hot_b_native','native-menu_movie_native','native-hot_a_native','native-flash293','native-ptx_native','native-split_scene_cpu1','native-split_scene_world','native-split_scene_objects'):flags+=['-DSHO_VRW=1']   # N2: Vita RenderWare driver dev build (vrw_present.inc platform, vrw_game.c boundary, vrw_oldpath.c, ngu sink; vrw52: ptx_native's sets to vrw_game_ptx_draw)
    if name.startswith('pure-'):flags=[f for f in COMMON if not f.startswith('-I') and f!='-DPSPRECOMP_TRACE']+['-I'+str(ROOT/'vita_game/native')]   # vita_game/native/: no PSP runtime header at all
    if name.startswith('vrwlib-'):flags=[f for f in COMMON if not f.startswith('-I') and f!='-DPSPRECOMP_TRACE']+['-I'+str(ROOT/'vita_game/vrw')]   # VRW_RULES_RU.md: the driver sees no PSP runtime header
    if name.startswith('vrwgxm-'):flags=[f for f in COMMON if not f.startswith('-I') and f!='-DPSPRECOMP_TRACE']+['-I'+str(ROOT/'vita_game/vrw_gxm'),'-I'+str(ROOT/'vita_game/vrw')]   # the Vita backend: the SDK and the core's vrw_job.h, no PSP runtime header
    if name=='vrwgxm-vrw_gxm_render' and os.environ.get('SHO_VRW_SCENE_DIAG')=='1':flags+=['-DVRW_SCENE_DIAG=1']   # vrw28 diagnostic: the scene through its own target, checked against the straight frame
    if name=='native-renderer' and os.environ.get('SHO_R7')=='1':flags+=['-DSHO_R7=1']   # R7: cached/uncached GPU-read boot self-test (ngx_r7.inc)
    if name=='native-renderer' and os.environ.get('SHO_NGX_HAZE1')=='1':flags+=['-DSHO_NGX_HAZE1=1']   # Fable fab38: one-pass haze composite
    if name=='native-renderer' and os.environ.get('SHO_NGX_GECULL')=='1':flags+=['-DSHO_NGX_GECULL=1']   # Fable fab40: the GE's own triangle rejection
    if name=='native-renderer':flags+=['-D%s=%s'%(m,os.environ[m]) for m in ('SHO_FIX_CHAINBC','SHO_FIX_CHAINBC_B','SHO_FIX_CHAINBC_C') if os.environ.get(m) in ('0','1')]   # chain B, C: ngx_chain_bc.inc
    if name=='native-renderer':flags+=['-D%s=%s'%(m,os.environ[m]) for m in ('SHO_FIX_CPUREC','SHO_CPUREC_INDEX','SHO_CPUREC_W1MEMO','SHO_CPUREC_TIMERS','SHO_CPUREC_LOOKUP','SHO_CPUREC_RGB','SHO_CPUREC_USET','SHO_CPUREC_STATE','SHO_DIAG_RECCOST') if os.environ.get(m) in ('0','1')]   # cpu/rec: ngx.inc
    if name=='native-renderer' and os.environ.get('SHO_NGX_ATEST1')=='1':flags+=['-DSHO_NGX_ATEST1=1']   # Fable fab38: no alpha test on blended effects where it changes nothing
    if name=='native-renderer' and os.environ.get('SHO_NGX_GPU_BLIT')=='1':flags+=['-DSHO_NGX_GPU_BLIT=1']
    if name=='native-renderer' and os.environ.get('SHO_NGX_CPU_BYPASS')=='1':flags+=['-DSHO_NGX_CPU_BYPASS=1']
    if name=='native-renderer' and os.environ.get('SHO_NGX_FOG_SOLID')=='0':flags+=['-DSHO_NGX_FOG_SOLID=0']
    if os.environ.get('SHO_NATIVE_OUTPUT06')=='1' and name in ('native-renderer','native-profiler'):flags+=['-DSHO_NATIVE_OUTPUT06']
    if os.environ.get('SHO_INDEX_BATCH16')=='1' and name=='native-renderer':flags+=['-DSHO_INDEX_BATCH16']
    if os.environ.get('SHO_ALIAS282')=='1' and name=='native-renderer':flags+=['-DSHO_ALIAS282']
    if os.environ.get('SHO_VIS284')=='1' and name=='native-renderer':flags+=['-DSHO_VIS284']
    if os.environ.get('SHO_SKIP285')=='1' and name=='native-renderer':flags+=['-DSHO_SKIP285']
    if os.environ.get('SHO_GRAIN286')=='1' and name=='native-renderer':flags+=['-DSHO_GRAIN286']
    if os.environ.get('SHO_LIGHT287')=='1' and name=='native-renderer':flags+=['-DSHO_LIGHT287']
    if os.environ.get('SHO_D216_290')=='1' and name=='native-renderer':flags+=['-DSHO_D216_290']
    if os.environ.get('SHO_RECORD_DIAG14')=='1' and name=='runtime-ge-owned161':flags+=['-DSHO_RECORD_DIAG14']
    if os.environ.get('SHO_BACKEND_DIAG15')=='1' and name in ('runtime-ge-owned161','native-renderer'):
        if os.environ.get('SHO_RECORD_DIAG14')!='1':raise ValueError('backend15 requires the owned record14 context')
        flags+=['-DSHO_BACKEND_DIAG15']
    # 263 (experiment): optimisation level of the recompiled game code only.
    # -Os: smaller code, more instructions -- tests whether the flat guest
    # profile is bound by code size (I-cache/ITLB) rather than instruction count.
    if name.startswith('batch-') and os.environ.get('SHO_GAME_OPT'):flags[flags.index('-O2')]='-'+os.environ['SHO_GAME_OPT']
    if TOKEN_HOST_WAIT and not name.startswith('batch-'):flags+=['-DSHO_TOKEN_HOST_WAIT']
    if os.environ.get('SHO_NATIVE_PRESENT_WAIT')=='1' and name=='native-renderer':flags+=['-DSHO_NATIVE_PRESENT_WAIT=1']
    # fast1: no -DSHO_GAME_VERSION for the renderer: the release name recompiled it (17 s) at every build;
    # ngx_proofs.inc keys proofs.txt by the renderer's __DATE__/__TIME__, which changes on any real rebuild
    if name in ('native-debug','native-ptx_native') and os.environ.get('SHO_BENCH')=='1':flags+=['-DSHO_BENCH']   # bench stand: frame hook, fx counts
    if BENCH_REC and name in ('native-sho_bench_io','native-sho_bench_rec','native-ngu','native-hot_a_native','native-world_scene_native','native-renderer',
                              'native-sho_rec_io','native-sho_rec_sim','native-stage_diag','native-physics-g2_pipeline','native-physics-g1_body','native-physics-g1_world'):   # rec1: + the F2-F4 recorder's hooks
        flags+=['-DSHO_BENCH_REC']   # bench F1 recorder: its hooks, ngu's frame tag, the adapter instead of the stubs
        if name=='native-renderer':flags+=['-DSHO_N2_CAPTURE','-DSHO_N2_BENCH']   # the N2 capture in bench mode (tagged frames only, bench/sho_rec_n2.h)
    if name=='native-host':
        flags+=[f'-DSHO_GAME_VERSION="{RELEASE}"',f'-DSHO_PORT_VERSION="{PORT_VERSION}"']
        if os.environ.get('SHO_IMAGE_CHANGED'):flags+=['-DSHO_IMAGE_CHANGED="'+os.environ['SHO_IMAGE_CHANGED']+'"']   # builder: the player's image is a translation or a patch
        if BASELINE_P278:flags+=[f'-DSHO_PROFILE_NAME="{LABEL or "base01"}"']
    if name=='runtime-iofilemgr':
        flags+=['-I'+str(ROOT/'repo/src/hle')]
        flags+=['-DPSPRECOMP_ASYNC_READ']   # Claude 177: sceIoReadAsync on an I/O worker
    if TOKEN_HOST_WAIT and name=='runtime-threadman':flags+=['-I'+str(ROOT/'repo/src/hle')]
    if name in('native-movie','native-native_movie','native-expand72','native-copy147','native-matrix105','native-matrix107','native-claude_leaf','native-simulation_a2','native-animation_a2','native-particles_draw_a2','native-frame_hierarchy_native','native-animation_a1','native-anim_vita','native-cloud_native','native-ui_jpeg'):   # s1c: cloud_native's a2_particles NEON path
        # Vita's Cortex-A9 has NEON. Limit the instruction-set change to the
        # JPEG adapter; do not alter recovered game code or global float ABI.
        flags+=['-mfpu=neon']
    if name=='native-nrw_skin':flags+=['-mfpu=neon']   # NRW WP3: the skin palette entry in NEON, as skin_a4.inc
    if name.startswith(('native-','bridge-','runtime-','game-')):   # game-: as the native unit it came out of
        flags+=['-DPSPRECOMP_VITA_NATIVE_SYNC']
    if name=='native-matrix105' and os.environ.get('SHO_FN82')=='1':flags+=['-DSHO_FN82_BUILD']   # Claude 86 diagnostic
    if name=='native-host' and os.environ.get('SHO_KEEP_ARM_CLOCK')=='1':flags+=['-DSHO_KEEP_ARM_CLOCK']   # Claude 231k experiment
    if name=='native-renderer' and os.environ.get('SHO_PROBE_AGE3')!='0':flags+=['-DSHO_PROBE_AGE3']   # Claude 246: default on (SHO_PROBE_AGE3=0 restores the 2-job limit)
    if name=='native-renderer' and os.environ.get('SHO_SCALE1')=='1':flags+=['-DSHO_RENDER_SCALE=1']   # Claude 89 experiment
    if name=='runtime-mem':flags+=['-I'+str(ROOT/'vita_game')]
    if name.startswith('native-physics-'):flags+=['-DPHYS_TRIG_ELSEWHERE']   # Fable PX: see PHYSICS_ELSEWHERE
    if name=='native-physics-g2_q_ray' and WCOL_NATIVE:flags+=[f'-Dpsp_func_{a}=phys_retired_{a}' for a in sorted(WCOL_RETIRED)]   # s4b
    if name.startswith(('native-','bridge-','game-')):
        flags+=['-I'+str(ROOT),'-I'+str(ROOT/'vita_gxm'),'-I'+str(ROOT/'third_party/psp2-gpuprof/include')]
        flags+=['-Wformat=2','-Werror=format']
    if PLAYER:   # builder, the players' build: no cache, so no signature (it read every header and .inc of our tree)
        with log.open('wb') as stream:
            audit=['-MD','-MF',str(obj.with_suffix('.d'))] if AUDIT else []
            result=subprocess.run([str(CC),*flags,*([] if name.startswith(('native-','bridge-')) else ['-w']),*audit,'-c',str(source),'-o',str(obj)],stdout=stream,stderr=subprocess.STDOUT)
        if result.returncode:raise RuntimeError(name+': '+log.read_text(errors='replace')[-5000:])
        return name+' compiled'
    # P60 (Claude): flags name this build's folder (-I<OUT>/generated); with it in
    # the signature no object of a seeded cache ever matched and every build
    # recompiled all ~185 units. The folder is replaced by a placeholder.
    signature=hashlib.sha256(source.read_bytes()+json.dumps(flags).replace(json.dumps(str(OUT))[1:-1],'<OUT>').encode()).hexdigest()
    if name.startswith(('vrwlib-','vrwgxm-')) or name in ('native-renderer','native-vrw_game','native-vrw_oldpath'):   # the driver's headers (vita_game/vrw/, vita_game/vrw_gxm/)
        signature=hashlib.sha256(signature.encode()+b''.join(p.read_bytes() for d in ('vita_game/vrw','vita_game/vrw_gxm') for p in sorted((ROOT/d).rglob('*')) if p.is_file())).hexdigest()
    if GUEST_PREEMPT:
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/guest_preemption.h').read_bytes()).hexdigest()
    if TOKEN_HOST_WAIT and not name.startswith('batch-'):
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/token_host_wait.h').read_bytes()+(ROOT/'vita_game/sas_scheduler.h').read_bytes()).hexdigest()
    if name=='batch-032-geometry':
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/local85.h').read_bytes()+(ROOT/'vita_game/local86.h').read_bytes()+(ROOT/'vita_game/local87.h').read_bytes()+(ROOT/'vita_game/local88.h').read_bytes()).hexdigest()
    if name=='runtime-iofilemgr':
        signature=hashlib.sha256(signature.encode()+(ROOT/'repo/src/hle/io_observed.h').read_bytes()).hexdigest()
    if name=='bridge-audio_hle':
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/pcm_read_ahead.inc').read_bytes()).hexdigest()
    if name.startswith('native-ffatrac-') or name in ('native-atrac_track','native-movie_at3p'):
        for f in sorted((ROOT/'vita_game/third_party/ffmpeg_atrac').rglob('*.h')):signature=hashlib.sha256(signature.encode()+f.read_bytes()).hexdigest()
    if name=='runtime-mem':
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/memory_fast.h').read_bytes()+(ROOT/'vita_game/memory_lease.h').read_bytes()+(ROOT/'vita_game/local87.h').read_bytes()+(ROOT/'vita_game/local88.h').read_bytes()).hexdigest()
    if name in ('runtime-mem','runtime-sascore') and os.environ.get('SHO_SAS_ASYNC')=='1':
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/sas_async.h').read_bytes()).hexdigest()
    if name in ('runtime-sascore','runtime-sched') and os.environ.get('SHO_SAS_GUEST_WAIT')=='1':
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/sas_scheduler.h').read_bytes()+(ROOT/'vita_game/sas_async.h').read_bytes()).hexdigest()
    if name in ('runtime-ge','runtime-ge-owned161'):
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/prepare_geo120.py').read_bytes()+(ROOT/'vita_game/geo_mt120.inc').read_bytes()+(ROOT/'vita_game/prepare_cpu122.py').read_bytes()+(ROOT/'vita_game/geo_cpu122.inc').read_bytes()).hexdigest()
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/prepare_modelcache119.py').read_bytes()).hexdigest()
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/ge_skin119.inc').read_bytes()).hexdigest()
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/weighted109.h').read_bytes()+(ROOT/'vita_game/prepare_weighted109.py').read_bytes()).hexdigest()
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/ge_vertex108.inc').read_bytes()+(ROOT/'vita_game/prepare_vertex108.py').read_bytes()).hexdigest()
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/prepare_ge_profile.py').read_bytes()).hexdigest()
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/ge_packets.h').read_bytes()+(ROOT/'vita_game/ge_sum32.inc').read_bytes()+(ROOT/'vita_game/ge_light_fast.inc').read_bytes()+(ROOT/'vita_game/ge_early43.inc').read_bytes()+(ROOT/'vita_game/early_clip.h').read_bytes()+(ROOT/'vita_game/ge_diag57.inc').read_bytes()+(ROOT/'vita_game/ge_skin59.inc').read_bytes()+(ROOT/'vita_game/ge_retry61.inc').read_bytes()+(ROOT/'vita_game/ge_retry90.inc').read_bytes()+(ROOT/'vita_game/ge_clip66.inc').read_bytes()+(ROOT/'vita_game/ge_decode89.inc').read_bytes()+(ROOT/'vita_game/vertex_batch89.h').read_bytes()).hexdigest()
    if name in ('runtime-ge','runtime-ge-owned161','runtime-decode-owned161','runtime-mem'):
        dependencies=sorted((ROOT/'vita_game').glob('*.h'))+sorted((ROOT/'vita_game').glob('*.inc'))+sorted((ROOT/'vita_game').glob('prepare_*.py'))
        signature=hashlib.sha256(signature.encode()+b''.join(p.read_bytes() for p in dependencies)).hexdigest()
    # Runtime type layouts can change in headers too. Rebuild affected objects
    # instead of mixing the pthread and native-kernel synchronization ABI.
    if name.startswith(('native-','bridge-','runtime-','game-')):
        headers=sorted((ROOT/'repo/include').rglob('*.h'))
        signature=hashlib.sha256(signature.encode()+b''.join(p.read_bytes() for p in headers)).hexdigest()
    if name.startswith(('native-','bridge-','game-')):
        dependencies=sorted((OUT/'generated').glob('*.h'))+[p for p in sorted((OUT/'generated').glob('*.inc')) if name=='native-renderer' or not p.name.startswith('fog-scope-ngx')]+sorted((ROOT/'vita_gxm').glob('*.h'))+sorted((ROOT/'vita_game').glob('*.h'))+[p for p in sorted((ROOT/'vita_game').glob('*.inc')) if p.name not in BATCH_ONLY_INC
                                                     and (name=='native-renderer' or not p.name.startswith('ngx'))]   # Fable: ngx*.inc (and its generated copy fog-scope-ngx.inc, tour1d) are renderer.c's alone (fab38/39d rebuilt 42 objects for one of them)
        if name.startswith('native-physics-'):dependencies+=sorted((ROOT/'vita_game/physics').glob('*.h'))
        signature=hashlib.sha256(signature.encode()+b''.join(p.read_bytes() for p in dependencies)).hexdigest()
    if name.startswith('batch-'):
        if GUEST_COST_PROFILE:signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/guest_cost_profile.h').read_bytes()).hexdigest()
        if CALLBACK_PROFILE:signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/callback_profile.h').read_bytes()).hexdigest()
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/vfpu_c.h').read_bytes()+(ROOT/'vita_game/fpu_fast68.h').read_bytes()).hexdigest()
        # Fable fab8: the guest stores inline mem_inline.h / write_granule.h; a change there must rebuild every batch.
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/mem_inline.h').read_bytes()+(ROOT/'vita_game/write_granule.h').read_bytes()).hexdigest()
        if os.environ.get('SHO_FRAME_DIAG')=='1':signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/frame_diag.h').read_bytes()).hexdigest()
        if b'#include "fn82.h"' in source.read_bytes():   # Claude 82: diagnostic wrapper header
            signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/fn82.h').read_bytes()).hexdigest()
    if name.startswith('batch-022'):
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/guest_lookup133.h').read_bytes()).hexdigest()
    if name in ('native-sho_bench','native-sho_bench_io','native-sho_bench_rec'):
        # Bench stand: its interface header lives outside the vita_game/*.h glob (no wide rebuild); only these two depend on it.
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/bench/sho_bench_io.h').read_bytes()+(ROOT/'vita_game/monster/sho_monster_io.h').read_bytes()).hexdigest()
    if name in ('native-sho_bench','native-renderer'):
        # f1d3 VISUAL: the frame grid and its comparison (bench/sho_visual.h), shared by the bench step and ngx_visual.inc
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/bench/sho_visual.h').read_bytes()).hexdigest()
    if BENCH_REC and (name.startswith('native-f1_') or name in ('native-sho_f1_shadow','native-renderer','native-sho_bench_rec')):
        # F1 E5b: vita_game/f1 and the recorder's shadow header live outside the vita_game/*.h glob; the renderer
        # includes f1/f1_gxm.c (ngx_f1.inc), so it follows them too
        deps=sorted((ROOT/'vita_game/f1').glob('*.h'))+sorted((ROOT/'vita_game/f1').glob('*.c'))+[ROOT/'vita_game/bench/sho_rec_shadow.h',ROOT/'vita_game/bench/sho_rec_format.h']
        signature=hashlib.sha256(signature.encode()+b''.join(p.read_bytes() for p in deps)).hexdigest()
    if BENCH_REC and name in ('native-sho_bench_rec','native-renderer','native-sho_rec_io','native-sho_rec_sim'):
        # Bench F1 recorder: its file format and the renderer's slots/encoder, outside the glob as well.
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/bench/sho_rec_n2.h').read_bytes()+(ROOT/'vita_game/bench/sho_rec_format.h').read_bytes()).hexdigest()
        # rec1: the write ring / memory block and the F2-F4 file rows (sho_rec_io.c, sho_rec_sim.c)
        signature=hashlib.sha256(signature.encode()+(ROOT/'vita_game/bench/sho_rec_io.h').read_bytes()+(ROOT/'vita_game/bench/sho_sim_format.h').read_bytes()+(ROOT/'vita_game/bench/sho_bench_io.h').read_bytes()).hexdigest()
    with _REC_LOCK:RECORD['units'][name]={'source':_ph(source),'flags':[_ph(f) for f in flags],
                                          'diagnostics':[] if name.startswith(('native-','bridge-')) else ['-w']}
    stamp=obj.with_suffix('.sha256')
    if obj.exists() and obj.stat().st_size>32 and stamp.exists() and stamp.read_text()==signature:return name+' cached'
    temporary=obj.with_suffix('.pending.o')
    with log.open('wb') as stream:
        diagnostics=[] if name.startswith(('native-','bridge-')) else ['-w']
        audit=['-MD','-MF',str(obj.with_suffix('.d'))] if AUDIT else []   # builder: the headers this unit reads (no code change)
        result=subprocess.run([str(CC),*flags,*diagnostics,*audit,'-c',str(source),'-o',str(temporary)],stdout=stream,stderr=subprocess.STDOUT)
    if result.returncode:raise RuntimeError(name+': '+log.read_text(errors='replace')[-5000:])
    temporary.replace(obj);stamp.write_text(signature);return name+' compiled'
def compile_all():
    gen=OUT/'generated';gen.mkdir(exist_ok=True)
    (gen/'geometry_exact.h').write_bytes((ROOT/'geometry_exact.h').read_bytes())
    from prepare_inflate import prepare as prepare_inflate
    prepare_inflate(ROOT,gen)
    sources=[];vrw_final=[]
    from prepare_lean import lean
    lean_stats={}
    stage('start compile_all')
    for p in sorted((GAME/'generated').glob('batch-*.c')):
        if p.name=='batch-025.c':
            source=p.read_text();before='void psp_func_088FDBEC(void) {'
            assert source.count(before)==1
            target=gen/p.name
            target.write_text(source.replace(before,'void sho_memset_reference(void) {'))
            p=target
        if p.name=='batch-028.c':
            target=gen/p.name
            before='void psp_func_08939A5C(void) {'
            assert p.read_text().count(before)==1
            target.write_text(p.read_text().replace(before,'void sho_inflate_reference(void) {'))
            p=target
        if p.name=='batch-032.c':p=GAME/'optimization/batch-032-geometry.c'
        if p.name=='batch-022.c':
            target=gen/p.name
            target.write_text(p.read_text().replace('void psp_func_088DAA94(void) {','void sho_original_delta_clamp(void) {'))
            p=target
        if p.name=='batch-037.c':
            # Tens of thousands of registration calls run once, at boot. GCC's
            # optimizer spends minutes treating them as one enormous function.
            # Keep all actual game functions at O2, and compile only this
            # registration routine at O0, without changing its calls or order.
            target=gen/p.name
            target.write_text(p.read_text().replace('void psp_recomp_register(void) {','__attribute__((optimize("O0"))) void psp_recomp_register(void) {'))
            p=target
        # 00.22: strip per-instruction PC stores and per-label diagnostics.
        original=p.read_text()
        if NATIVE_SAVEDATA:
            from prepare_save_dialog import prepare_game as savedata_game
            original=savedata_game(original)
        if NATIVE_INTRO:
            from prepare_native_intro_frame import prepare as native_intro_prepare
            original=native_intro_prepare(original)
        lean_text,stats=lean(original)
        if os.environ.get('SHO_ANIM_NATIVE')=='1':
            # Fable fab32: native clip decompression 088E4CB4 and sqrtf 088FA2D0 (anim_native.inc).
            from prepare_anim_native import prepare as anim_native
            lean_text=anim_native(lean_text)
        if os.environ.get('SHO_SKIN_A_NATIVE')=='1':
            # Fable fab34 group A: native skinned-atomic setup 08952724 -> 08953410 (skin_a.inc); the 08952FFC -> 089529E4 vertex branch only with SHO_SKIN_A_VERTEX=1.
            from prepare_skin_a import prepare as skin_a_native
            lean_text=skin_a_native(lean_text)
        if os.environ.get('SHO_LIBC_NATIVE')=='1':
            # Fable fab32: native libc string functions 088FDE68/DC20/DD6C/DBA0/E054/DFB8 (libc_native.inc).
            from prepare_libc_native import prepare as libc_native
            lean_text=libc_native(lean_text)
        if os.environ.get('SHO_EASE_NATIVE','1')=='1':
            # native/ease.c: the game's ease curve as Vita C; the guest entry is prepare_ease.py (boundary)
            from prepare_ease import prepare as ease_native
            lean_text=ease_native(lean_text)
        if os.environ.get('SHO_VRW')=='1':
            # N2 step 1: the PSP driver's frame functions 08980444/0897EAB4/0897EB74/0897ECEC -> vrw_frame.c (no fallback).
            from prepare_vrw import prepare as vrw_prepare
            lean_text=vrw_prepare(lean_text)
        if os.environ.get('SHO_UI_RASTER_NATIVE')=='1':
            # bug8 (B8): native raster swizzle 0898A000, 32-bit SetFromImage 08988544, UI JPEG 08915D68 (rw_raster_native.inc + ui_jpeg.c).
            from prepare_rw_raster_native import prepare as rw_raster_native
            lean_text=rw_raster_native(lean_text)
        if os.environ.get('SHO_NAME_LOOKUP_NATIVE')=='1':
            # Fable fab38: native name lookup of the asset loader 0897A790 / 0897AF1C (name_lookup_native.inc).
            from prepare_name_lookup import prepare as name_lookup_native
            lean_text=name_lookup_native(lean_text)
        if os.environ.get('SHO_CAMERA_FRUSTUM_NATIVE','1')=='1':
            # Fable A1: native perspective camera frustum 08974798 (camera_frustum_native.inc).
            from prepare_camera_frustum import prepare as camera_frustum_native
            lean_text=camera_frustum_native(lean_text)
        if os.environ.get('SHO_PTX_NATIVE','1')!='0':
            # Fable s1: the particle system (ClimaxP1) as a Vita subsystem: entries 088F1E24/088F1F10/088F3124/088EC5A8 -> ptx_native.c.
            from prepare_ptx_native import prepare as ptx_native
            lean_text=ptx_native(lean_text)
        if True:
            # s4 (SHO_MONSTER_NATIVE) / s4b (SHO_WCOL_NATIVE), each =0 to build without: native monster update in place of 08826D94 for plain enemies (monster_native.inc, sho_monster_io.h).
            from prepare_monster_native import prepare as monster_native
            lean_text=monster_native(lean_text)
        if os.environ.get('SHO_FRAME_PACE','1')=='1':
            # Fable fab44: a waiting frame is shown at once instead of on the display thread's vblank (frame_pace.inc).
            from prepare_frame_pace import prepare as frame_pace
            lean_text=frame_pace(lean_text)
        if os.environ.get('SHO_FMV_SYNC','1')=='1':
            # vrw280: during a movie the game ticks at the movie's pace, by its own A/V clocks (prepare_fmv_sync.py).
            from prepare_fmv_sync import prepare as fmv_sync
            lean_text=fmv_sync(lean_text)
        SHO_FIX_CB_POLL=False  # runtime group: False restores the guest's 10 ms (stfix2: suspect in the 50 ms lock)
        if SHO_FIX_CB_POLL and 'static void psp_body_088DD1D0(uint32_t _entry) {' in lean_text:
            # 088DD1D0 polls CheckCallback + DelayThreadCB(10000) for ever, a token handoff each round. A notify
            # ends a DelayThreadCB at once (threadman.c, cb_wait), so a longer delay delays no callback.
            at=lean_text.index('static void psp_body_088DD1D0(uint32_t _entry) {')
            cb=lean_text.index('r_a0 = r_zero | 0x2710u;',at)
            assert cb<lean_text.index('void psp_func_088DD1D0(void)',at)
            lean_text=lean_text[:cb]+'r_a0 = r_zero | 0x186A0u;'+lean_text[cb+len('r_a0 = r_zero | 0x2710u;'):]
        if os.environ.get('SHO_ATOMIC_REFRESH_NATIVE','1')=='1':
            # Fable A3: native 0896C14C, the atomic pipeline's reinstance/morph step before lighting (atomic_refresh_native.inc).
            from prepare_atomic_refresh import prepare as atomic_refresh_native
            lean_text=atomic_refresh_native(lean_text)
        if p.name=='batch-022.c':
            from prepare_guest133 import prepare as guest133
            lean_text=guest133(lean_text)
        if p.name in ('batch-030.c','batch-034.c'):
            from prepare_matrix105 import prepare as matrix105
            lean_text=matrix105(lean_text)
        if p.name=='batch-030.c':
            from prepare_matrix106 import prepare as matrix106
            lean_text=matrix106(lean_text)
            from prepare_matrix107 import prepare as matrix107
            lean_text=matrix107(lean_text)
            if os.environ.get('SHO_PALETTE_MEMO')=='1':
                # Fable sk2: 08951530 writes back its own result for byte-identical inputs.
                from prepare_palette_memo import prepare as palette_memo
                lean_text=palette_memo(lean_text)
        if p.name in ('batch-030.c','batch-031.c'):
            from prepare_guest134 import prepare as guest134
            lean_text=guest134(lean_text)
        if p.name=='batch-030.c' and (os.environ.get('SHO_A4_PALETTE_NATIVE','1')=='1' or os.environ.get('SHO_A4_PACK_NATIVE','1')=='1'):
            # Fable A4: native skin palette 08951530 and skin vertex pack 08955BF0 (skin_a4.inc); after the sk2 memo and guest134 (they stay the fallback).
            from prepare_skin_a4 import prepare as skin_a4
            lean_text=skin_a4(lean_text)
        from prepare_rw115 import prepare as rw115
        lean_text=rw115(lean_text)
        if os.environ.get('SHO_FLASH293')=='1':   # Claude 293 / D13: native flashlight, no PSP light passes
            from prepare_flash293 import prepare as flash293
            lean_text=flash293(lean_text)[0]
            if os.environ.get('SHO_FOG_SCOPE')=='1':
                from prepare_fog_scope import game as scoped_fog_game
                lean_text=scoped_fog_game(lean_text)
        from prepare_mesh117 import prepare as mesh117
        lean_text=mesh117(lean_text)
        from prepare_gu118 import prepare as gu118
        lean_text=gu118(lean_text)
        from prepare_rw184 import prepare as rw184
        lean_text=rw184(lean_text)
        from prepare_rw189 import prepare as rw189
        lean_text=rw189(lean_text)
        if os.environ.get('SHO_R2','1')=='1':
            # Claude 267 (R2 step 1a): exact native hit path of the raster check 088DE724.
            from prepare_r2 import prepare as r2
            lean_text=r2(lean_text)
        if os.environ.get('SHO_MORPH278','1')=='1':
            # Claude 278 (D12 P1): native delta-morph runs in 089487AC.
            from prepare_morph278 import prepare as morph278
            lean_text=morph278(lean_text)
        if os.environ.get('SHO_DT280')=='1':
            # Claude 280 (diagnostic): inputs of the game's frame step.
            from prepare_dt280 import prepare as dt280
            lean_text=dt280(lean_text)
        from prepare_claude_leaf import prepare as claude_leaf
        lean_text=claude_leaf(lean_text)
        if os.environ.get('SHO_A2_NATIVE')=='1':
            from prepare_a2_native import batch as a2_batch
            lean_text=a2_batch(lean_text)
        # P17 (Claude): native two-bone skinning 08952B68 (enemy meshes).
        from prepare_skin952 import prepare as skin952
        lean_text=skin952(lean_text)
        # P62 (Claude): native animation keyframe blend 088E5FCC.
        from prepare_slerp import prepare as slerp
        lean_text=slerp(lean_text)
        # P19 (Claude): the zone-change queue object for host.c; P23 cutscene-wait timeout.
        from prepare_zq import prepare as zq
        lean_text=zq(lean_text)
        # P20 (Claude, diagnostic): the game's own debug log (IGC trigger steps).
        from prepare_igclog import prepare as igclog
        lean_text=igclog(lean_text)
        # P28 (Claude): native read of a cutscene stream channel (0888CCAC).
        from prepare_igcread import prepare as igcread
        lean_text=igcread(lean_text)
        # P31 (Claude): native morph-target blend (089487AC), cutscene faces.
        from prepare_morph import prepare as morph
        lean_text=morph(lean_text)
        # P33 (Claude, diagnostic): the game's time scale (slow motion after a broken knife).
        from prepare_timescale import prepare as timescale
        lean_text=timescale(lean_text)
        # P23 (Claude, diagnostic): message sends about cutscenes and zones.
        from prepare_msglog import prepare as msglog
        lean_text=msglog(lean_text)
        from prepare_claude_sp import prepare as claude_sp
        lean_text=claude_sp(lean_text,p.name)
        from prepare_region136 import prepare as region136
        lean_text,regions136=region136(lean_text)
        lean_stats.setdefault('regions136',[]).extend(regions136)
        from prepare_visibility_native import prepare as visibility_native
        lean_text=visibility_native(lean_text)
        # Claude 177: lean stores, COP1 arithmetic, reads; no per-op profiler tags.
        from prepare_c77 import prepare as c77
        lean_text,c77_stats=c77(lean_text,p.name)
        for k,v in c77_stats.items():lean_stats[k]=lean_stats.get(k,0)+v
        if os.environ.get('SHO_FPU229')=='1' and p.name!='batch-032-geometry.c':
            # Claude 229 (M1): COP1 add/sub/mul fast path inline, trap check only on the slow path.
            from prepare_fpu229 import prepare as fpu229
            lean_text,f229_stats=fpu229(lean_text)
            for k,v in f229_stats.items():lean_stats[k]=lean_stats.get(k,0)+v
        if os.environ.get('SHO_R1')=='1' and p.name!='batch-032-geometry.c':   # 032 keeps its own local86-88 register transform
            # Claude 228 (R1): guest registers as C locals, flushed at observable boundaries.
            from prepare_regs228 import prepare as regs228
            lean_text,r1_stats=regs228(lean_text)
            for k,v in r1_stats.items():lean_stats['r1_'+k]=lean_stats.get('r1_'+k,0)+v
        if os.environ.get('SHO_IC230')=='1' and p.name!='batch-032-geometry.c':
            # Claude 230 (diagnostic): exact per-function instructions/entries of the hottest truck functions.
            from prepare_ic230 import prepare as ic230
            ic230_found=set(lean_stats.get('ic230_found',[]));lean_text=ic230(lean_text,ic230_found);lean_stats['ic230_found']=sorted(ic230_found)
        if p.name=='batch-032-geometry.c':
            from prepare_stack63 import prepare as prepare_stack63
            lean_text=prepare_stack63(lean_text)
            from prepare_local88 import prepare as prepare_local88
            lean_text=prepare_local88(lean_text)
        # Claude 303: native selected-matrix leaves and the flashlight volume (REA R1).
        from prepare_leaf303 import prepare as leaf303
        lean_text=leaf303(lean_text)
        # Claude 304: native free-list bitmap sum, box/plane test, normalize.
        from prepare_leaf304 import prepare as leaf304
        lean_text=leaf304(lean_text)
        # Claude 306/307: native world-sector linking and world bounding sphere (route-exact).
        from prepare_tree306 import prepare as tree306
        lean_text=tree306(lean_text)
        from prepare_sphere307 import prepare as sphere307
        lean_text=sphere307(lean_text)
        # P75: semantic world-sector linking replaces the route-exact c306/c307.
        from prepare_world_link import prepare as world_link
        lean_text=world_link(lean_text)
        if os.environ.get('SHO_WORLD_SCENE','1')=='1' and os.environ.get('SHO_GAME_NATIVE')=='1':
            # Fable s3: the world render walk and object placement on the host scene (world_scene_native.c).
            from prepare_world_scene import prepare as world_scene
            lean_text=world_scene(lean_text)
        # Claude 308: native frame hierarchy sync (08979C3C/AB8/B98/E28, route-exact).
        from prepare_frame308 import prepare as frame308
        lean_text=frame308(lean_text)
        # Claude 309: the game's sound engine runs natively in the audio worker.
        from prepare_sound309 import prepare as sound309
        lean_text=sound309(lean_text)
        # Claude 310: libgu as the native GU, in SHADOW mode (the GE path still renders).
        from prepare_ngu import prepare as ngu310
        lean_text=ngu310(lean_text)
        if os.environ.get('SHO_VRW')=='1':
            # vrw23: the game's draw buffer to the driver, after ngu's hook of 089837A8
            from prepare_vrw import prepare_late as vrw_prepare_late
            lean_text=vrw_prepare_late(lean_text)
        if os.environ.get('SHO_SKIN_C_NATIVE')=='1':
            # Fable fab34 C: native skinned-atomic callback 0896E108, matrix/state flushes, lighting, MatFX (skin_c.inc); after ngu (keeps its 0894DF94 hook).
            from prepare_skin_c import prepare as skin_c
            lean_text=skin_c(lean_text)
        if os.environ.get('SHO_SKIN_B_NATIVE')=='1':
            # Fable fab34 B: native MatFX skinned-atomic render body 08951FFC/08952074, env map 0894E588, material/texture binds (skin_b.inc); after ngu (keeps its wrapper prefixes).
            from prepare_skin_b import prepare as skin_b
            lean_text=skin_b(lean_text)
        # Claude 305: native cosf/sinf (fdlibm float, same COP1 helpers).
        from prepare_trig305 import prepare as trig305
        lean_text=trig305(lean_text)
        from prepare_vol303 import prepare as vol303
        lean_text=vol303(lean_text)
        if os.environ.get('SHO_GAME_NATIVE')=='1':
            from prepare_game_native import prepare as game_native
            lean_text=game_native(lean_text,comparison=os.environ.get('SHO_GAME_NATIVE_AB')=='1',matrix_walk=os.environ.get('SHO_NATIVE_FRAME_MATRICES')=='1')
        if os.environ.get('SHO_NATIVE_MODEL_GEOMETRY')=='1':
            from prepare_model_geometry import prepare as model_geometry
            lean_text=model_geometry(lean_text)
        if os.environ.get('SHO_PARTICLES_NATIVE_AB')=='1':
            if os.environ.get('SHO_FN82')=='1':raise ValueError('N6 comparison must not contain FN82 timers')
            pattern=r'\bvoid psp_func_088DBFCC\(void\)\s*\{'
            entries=list(re.finditer(pattern,lean_text));assert len(entries)<=1
            if entries:
                at=entries[0].end()
                lean_text=lean_text[:at]+' sho_particles_iteration_begin();'+lean_text[at:]
                lean_text='#include "particles_native_control.h"\n'+lean_text
        if os.environ.get('SHO_FN82')=='1':
            # Observe the FINAL active roots. Earlier wrapping prevented the
            # exact-pattern native replacements (306/307/308) from applying.
            from prepare_fn82 import prepare as fn82
            fn82_found=set(lean_stats.get('fn82_found',[]));lean_text=fn82(lean_text,fn82_found);lean_stats['fn82_found']=sorted(fn82_found)
        if CALLBACK_PROFILE:
            from prepare_callback_profile import prepare as callback_profile
            lean_text,coverage=callback_profile('batch-'+p.stem,lean_text)
            if coverage:(gen/('callback-coverage-'+p.stem+'.json')).write_text(json.dumps(coverage,indent=2)+'\n')
        if GUEST_COST_PROFILE:
            from prepare_guest_cost_profile import prepare_batch as guest_cost_batch
            lean_text,coverage=guest_cost_batch(lean_text)
            if coverage['message_dispatch_sites']:(gen/('guest-cost-coverage-'+p.stem+'.json')).write_text(json.dumps(coverage,indent=2)+'\n')
        for k,v in stats.items():lean_stats[k]=lean_stats.get(k,0)+v
        if os.environ.get('SHO_MIX177')=='1':
            # Claude 177 (diagnostic): executed instructions by class.
            from prepare_mix177 import prepare as mix177
            lean_text,counted=mix177(lean_text);lean_stats['mix177_counters']=lean_stats.get('mix177_counters',0)+counted
        if os.environ.get('SHO_INSN_COUNT')=='1':
            from prepare_lean import count_instructions
            lean_text,counted=count_instructions(lean_text);lean_stats['insn_counters']=lean_stats.get('insn_counters',0)+counted
        if GUEST_PREEMPT:
            from prepare_guest_preemption import batch as preempt_batch
            lean_text=preempt_batch(lean_text)
        if os.environ.get('SHO_DEBUG_MAP_ACTIVATION')=='1':
            from prepare_debug_map_activation import prepare as debug_map_activation
            lean_text=debug_map_activation(lean_text)
        if os.environ.get('SHO_PHYSICS_NATIVE')=='1':   # Fable PX: the physics engine (vita_game/physics, PHYS_ENTRY)
            for a in PHYSICS_TARGETS:
                d=f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
                assert lean_text.count(d)<=1,a
                lean_text=lean_text.replace(d,f'void physics_reference_{a}(void) {{ psp_body_{a}(0x{a}u); }}')
        if os.environ.get('SHO_MEMORY_KEYS_NATIVE')=='1':   # Fable M4: copy/fill primitives and the particle key builder
            for a in ('088DB4A0','089A4F78','088EF46C','088EF7B8'):
                d=f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
                assert lean_text.count(d)<=1,a
                lean_text=lean_text.replace(d,f'void native_reference_{a}(void) {{ psp_body_{a}(0x{a}u); }}')
        if os.environ.get('SHO_BODY_CAPSULES_NATIVE')=='1':   # Fable A2: collision capsule update 088087F8 is body_capsules_native.c
            d='void psp_func_088087F8(void) { psp_body_088087F8(0x088087F8u); }'
            assert lean_text.count(d)<=1
            lean_text=lean_text.replace(d,'void body_capsules_reference_088087F8(void) { psp_body_088087F8(0x088087F8u); }')
        if os.environ.get('SHO_FRUSTUM_SPHERE_NATIVE','1')=='1':   # Fable A5: camera sphere-in-frustum test (frustum_sphere_native.c)
            d='void psp_func_08974364(void) { psp_body_08974364(0x08974364u); }'
            assert lean_text.count(d)<=1
            lean_text=lean_text.replace(d,'void native_reference_08974364(void) { psp_body_08974364(0x08974364u); }')
        if os.environ.get('SHO_GLARE_NATIVE','1')=='1':   # g2: light-glare visibility 088EBF08 / 088EC0E0 (glare_native.c, ngx_glare.inc)
            for a in ('088EBF08','088EC0E0'):
                d=f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
                assert lean_text.count(d)<=1,a
                lean_text=lean_text.replace(d,f'void native_reference_{a}(void) {{ psp_body_{a}(0x{a}u); }}')
        if os.environ.get('SHO_BRIGHT_NATIVE','0' if os.environ.get('SHO_VRW')=='1' and os.environ.get('SHO_VRW_POSTFX','1')=='1' else '1')=='1':   # bright: the brightness curve 088E9BC0 (gamma_native.c, ngx_gamma.inc); off under SHO_VRW postfx (prepare_vrw.py POSTFX)
            d='void psp_func_088E9BC0(void) { psp_body_088E9BC0(0x088E9BC0u); }'
            assert lean_text.count(d)<=1
            lean_text=lean_text.replace(d,'void native_reference_088E9BC0(void) { psp_body_088E9BC0(0x088E9BC0u); }')
        if os.environ.get('SHO_SHADOW_NATIVE','1')=='1':   # shadow1: foot shadows (shadow_native.c, ngx_shadow.inc)
            for a in ('0886C8A0','088EB674','08823844',   # 08823844: streetd2 diagnostic
                      '088DAD30','088DD6A8','088F54B8','088DC644','088D7C00','0892C280','088DBDD8','08913178','08883D38','0887EA2C','0887FC84','0887FC08','08880230','08848B18','088E7B68','0887EA84','0886A1AC','088E1034','088F50E0','088B4A2C','088141A8','08881794','0889EA24'):   # 088141A8: P1 frame_close.inc (the camera director's DoRender); streetd3: stage_diag.c (088F50E0: vrw48 the item picture; 088B4A2C: vrw50 the status box)
                d=f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
                assert lean_text.count(d)<=1,a
                lean_text=lean_text.replace(d,f'void native_reference_{a}(void) {{ psp_body_{a}(0x{a}u); }}')
        if os.environ.get('SHO_CAMERA_NATIVE','1')=='1':   # fix/camera: camera begin, look-at, render state (camera_native.c)
            for a in ('08980444','0898ABE0','0897FA28'):
                d=f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
                assert lean_text.count(d)<=1,a
                lean_text=lean_text.replace(d,f'void native_reference_{a}(void) {{ psp_body_{a}(0x{a}u); }}')
        for a in ('08972E88','0897FF78','08975144','08975884','089752E4'):   # group b: camera update, render state read (hot_b_native.c; each has its own SHO_FIX_* there)
            d=f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
            assert lean_text.count(d)<=1,a
            lean_text=lean_text.replace(d,f'void native_reference_{a}(void) {{ psp_body_{a}(0x{a}u); }}')
        if os.environ.get('SHO_PLAYER_NATIVE','1')=='1':   # player: point of interest, pad, DataTriggers (player_native.c; each has its own SHO_FIX_PLAYER_* there)
            for a in ('0888F15C','0888FC1C','0884EE18','088990FC','088982F8'):
                d=f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
                assert lean_text.count(d)<=1,a
                lean_text=lean_text.replace(d,f'void native_reference_{a}(void) {{ psp_body_{a}(0x{a}u); }}')
        if os.environ.get('SHO_MSGBUS_NATIVE','1')=='1':   # mc2 msgbus: subscribe / unsubscribe / cleanup (vita_game/msgbus); the send is msglog's psp_func_0890D978 -> sho_msg_deliver
            for a in ('0890D91C','0890DA38','0890E1D8'):
                d=f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
                assert lean_text.count(d)<=1,a
                lean_text=lean_text.replace(d,f'void native_reference_{a}(void) {{ psp_body_{a}(0x{a}u); }}')
        if os.environ.get('SHO_ANIM_MC','1')=='1' and os.environ.get('SHO_A1_NATIVE')=='1':   # round 2 anim_mc: character animation advance (vita_game/anim_mc)
            for a in ('088048FC','08804700','08945A54','08805EEC','08805F98','0888B2B4'):
                d=f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
                assert lean_text.count(d)<=1,a
                lean_text=lean_text.replace(d,f'void native_reference_{a}(void) {{ psp_body_{a}(0x{a}u); }}')
        if os.environ.get('SHO_PLAYER_MC','1')=='1':   # vrw188 player_mc: heartbeat, target choice, radio (vita_game/player_mc)
            for a in ('08833A64','08835504','08833528'):
                d=f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
                assert lean_text.count(d)<=1,a
                lean_text=lean_text.replace(d,f'void native_reference_{a}(void) {{ psp_body_{a}(0x{a}u); }}')
        if os.environ.get('SHO_PLAYER_MC2','1')=='1':   # mc2 part A: the player's tick 08835CE4 (vita_game/player_mc2)
            d='void psp_func_08835CE4(void) { psp_body_08835CE4(0x08835CE4u); }'
            assert lean_text.count(d)<=1
            lean_text=lean_text.replace(d,'void native_reference_08835CE4(void) { psp_body_08835CE4(0x08835CE4u); }')
        if os.environ.get('SHO_HOT_A_NATIVE','1')=='1':   # hot group a: lighting, atomic callback, pipeline, tree links (hot_a_native.c; each has its own SHO_FIX_HOT_A_* there)
            for a,sep in (('0896E3E0',' '),('08969EE8',' '),('0896A2C0',' '),('0896A25C',' '),('0896E108',' '),('0895A32C',''),('08963B00',' '),('089650FC',' '),('08964E4C',' ')):
                d=f'void psp_func_{a}(void){sep}{{'
                assert lean_text.count(d)<=1,a
                lean_text=lean_text.replace(d,f'void native_reference_{a}(void){sep}{{')
        if os.environ.get('SHO_HOT_C_NATIVE','1')=='1':   # native-hot group c: hot game logic (hot_c_native.c; each has its own SHO_FIX_HOT_* there)
            for a in ('08805708','088E3E80','0885D1DC','08817808','0880B9B8','08876A2C','088746DC','088DFA74','088E0B3C'):
                d=f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
                assert lean_text.count(d)<=1,a
                lean_text=lean_text.replace(d,f'void native_reference_{a}(void) {{ psp_body_{a}(0x{a}u); }}')
        if os.environ.get('SHO_PORT_OPTIONS','1')=='1':   # port options: Camera / Camera speed / Noise rows (port_options_guest.c): file read, TOGGLEBUTTON type/get/set, SLIDERBUTTON read/write
            for a in ('0891448C','088C8CB0','088C8F68','088C9288','088C8130','088C8334'):
                d=f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
                assert lean_text.count(d)<=1,a
                lean_text=lean_text.replace(d,f'void native_reference_{a}(void) {{ psp_body_{a}(0x{a}u); }}')
        if BENCH_REC:   # rec1: the F2-F4 recorder's guest-ABI wrappers (sho_rec_sim.c): effect spawn/release, timed animation events, FireGun, queued object spawn
            for a in REC_WRAPPED:
                d=f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
                assert lean_text.count(d)<=1,a
                if d in lean_text:rec_wrapped_found.add(a)
                lean_text=lean_text.replace(d,f'void native_reference_{a}(void) {{ psp_body_{a}(0x{a}u); }}')
        if os.environ.get('SHO_INFLATE_HOST')=='1':   # Fable Z1: the game's zlib inflate() is inflate_host.c
            n=lean_text.count('void psp_func_089212F4(void) {')
            assert n<=1,n
            lean_text=lean_text.replace('void psp_func_089212F4(void) {','void inflate_reference_089212F4(void) {')
        if os.environ.get('SHO_A1_NATIVE')=='1':   # Fable: Codex A1 animation tree (a1n309), after every other transform
            from prepare_a1_native import prepare as a1_native
            lean_text=a1_native(lean_text)
            if os.environ.get('SHO_ANIM_VITA','1')!='0':   # Fable s2: Vita animation subsystem (anim_vita.c): billboard walk 088E31AC
                from prepare_anim_vita import prepare as anim_vita
                lean_text=anim_vita(lean_text)
        target=gen/('lean-'+p.name)
        if os.environ.get('SHO_SUBTREE_TIMER')=='1':   # P68 (Claude, diagnostic)
            from prepare_subtree_timer import prepare as subtree_timer
            lean_text=subtree_timer(lean_text)
        vrw_final.append(lean_text)
        if os.environ.get('SHO_FNPROF')=='1':   # FNPROF (diagnostic): every call statement on the guest call stack, after every other transform
            from prepare_fnprof import batch as fnprof_batch
            lean_text,fp_n=fnprof_batch(lean_text);lean_stats['fnprof_calls']=lean_stats.get('fnprof_calls',0)+fp_n
        if os.environ.get('SHO_PROF_GUEST_BIT')=='1':   # vrw212s (diagnostic): generated guest code tags sho_prof_fn with bit 0 set, natives without it (prof.log: guest vs native share); after every other transform
            import re as _re
            lean_text,gb_n=_re.subn(r'sho_prof_fn = 0x([0-9A-Fa-f]{8})u;',r'sho_prof_fn = 0x\1u | 1u;',lean_text)
            gb_e=lean_text.count('#define PSP_ENTER(a) do { sho_prof_fn = (a);')
            lean_text=lean_text.replace('#define PSP_ENTER(a) do { sho_prof_fn = (a);','#define PSP_ENTER(a) do { sho_prof_fn = (a) | 1u;')
            lean_stats['guest_bit_restores']=lean_stats.get('guest_bit_restores',0)+gb_n
            lean_stats['guest_bit_enters']=lean_stats.get('guest_bit_enters',0)+gb_e
        if not target.exists() or target.read_text()!=lean_text:target.write_text(lean_text)
        p=target
        # Large batches compile as several parallel units (split_lean.py);
        # batch-032-geometry keeps its own single-file local transforms.
        from split_lean import split as split_lean
        parts=[lean_text] if p.name=='lean-batch-032-geometry.c' else split_lean(lean_text)
        if len(parts)==1:sources.append((Path(p.name[5:]).stem,p))
        else:
            for i,part in enumerate(parts):
                piece=gen/(p.stem+f'-p{i:02d}.c')
                if not piece.exists() or piece.read_text()!=part:piece.write_text(part)
                sources.append((Path(p.name[5:]).stem+f'-p{i:02d}',piece))
    if os.environ.get('SHO_VRW')=='1':   # VRW_RULES_RU.md: every driver function of prepare_vrw.TABLE replaced exactly once
        from prepare_vrw import prepare_check as vrw_prepare_check
        vrw_prepare_check(vrw_final)
    if BENCH_REC:
        missing=sorted(set(REC_WRAPPED)-rec_wrapped_found)
        assert not missing,f'rec1 wrappers: generated psp_func_ not found for {missing}'
    stage('batch transforms');print('LEAN',json.dumps(lean_stats),flush=True)
    if PLAYER:   # the players' build: the game's code only; our runtime and native objects come prebuilt
        return compile_sources(sources+[('imports',GAME/'generated/sho_imports.c')])
    # Optional research benchmark is not linked into ordinary test builds.
    if os.environ.get('SHO_BENCH177')=='1':
        # Claude 177 (diagnostic): boot micro-benchmark of the generated code's
        # operations, compiled after the lean prelude with the game-code flags.
        prelude=(gen/'lean-batch-000.c').read_text()
        prelude=prelude[:prelude.index('static void psp_body_')]
        bench_text=prelude+'\n'+(ROOT/'vita_game/bench177.inc').read_text(encoding='utf-8')
        bench=gen/'bench177.c'
        if not bench.exists() or bench.read_text()!=bench_text:bench.write_text(bench_text)
        sources.append(('batch-bench177',bench))
    text=(ROOT/'repo/CMakeLists.txt').read_text()
    for name in re.findall(r'^    (src/\S+\.c)$',text,re.M):
        if name=='src/os.c':p=ROOT/'vita_game/os_vita.c'
        elif name=='src/mem.c':
            p=gen/'mem-fill.c'
            from prepare_mem_inline import prepare as prepare_mem_inline
            from prepare_claude_sp import prepare_memory as claude_sp_memory
            mem_text=claude_sp_memory(prepare_mem_inline((ROOT/'repo'/name).read_text(encoding='utf-8')))
            # Place the result hook AFTER the existing fast RAM/module return.
            # Other scalar widths compile this sizeof condition away entirely.
            anchor='    void *p = profile_ptr(addr, (uint32_t)sizeof(TYPE),1); '
            assert mem_text.count(anchor)==1
            slash=chr(92)
            hook=(
                '    if(sizeof(TYPE)==1 && (addr&PSP_ADDR_MASK)==0x04000780u && '+slash+'\n'
                '       !g_access_barrier_enabled && !g_access_profile && sho_mem161_ready()) { '+slash+'\n'
                '      uint8_t byte162; if(sho_mem162_read8(addr,&byte162))return (TYPE)byte162; '+slash+'\n'
                '    } '+slash+'\n')
            mem_text='#include <stdint.h>\nextern int sho_mem162_read8(uint32_t,uint8_t*);\nextern int sho_mem161_ready(void);\n'+mem_text.replace(anchor,hook+anchor)
            mem_text=(mem_text+'\n'+
                         (ROOT/'vita_game/memory_fill.inc').read_text(encoding='utf-8')+'\n'+
                         (ROOT/'vita_game/memory_lease.inc').read_text(encoding='utf-8')+'\n'+
                         (ROOT/'vita_game/memory_fused87.inc').read_text(encoding='utf-8')+'\n'+
                         (ROOT/'vita_game/claude_sp.inc').read_text(encoding='utf-8')+'\n'+
                         (ROOT/'vita_game/memory_prim161.inc').read_text(encoding='utf-8'))
            if os.environ.get('SHO_SAS_ASYNC')=='1':
                from prepare_sas_async import memory as sas_memory
                mem_text=sas_memory(mem_text,pages=os.environ.get('SHO_SAS_PAGE_FENCES')=='1')
            elif os.environ.get('SHO_SAS_GUEST_WAIT')=='1':
                from prepare_sas_guest_wait import memory as sas_memory
                mem_text=sas_memory(mem_text)
            if TOKEN_HOST_WAIT:
                from prepare_token_host_wait import memory as producer_memory
                mem_text=producer_memory(mem_text)
            p.write_text(mem_text,encoding='utf-8')
        elif name=='src/hle/sched.c':
            from prepare_scheduler import prepare as prepare_scheduler
            p=gen/'sched-watch.c'
            from prepare_hle_overhead import scheduler as prepare_hle_scheduler
            source=(ROOT/'repo'/name).read_text(encoding='utf-8')
            if os.environ.get('SHO_SAS_GUEST_WAIT')=='1' or GUEST_PREEMPT:
                from prepare_sas_scheduler import prepare as sas_scheduler
                source=sas_scheduler(source)
            source=prepare_scheduler(source)
            if os.environ.get('SHO_HLE_BOOKKEEPING','1')!='0':source=prepare_hle_scheduler(source)
            if GUEST_PREEMPT:
                from prepare_guest_preemption import scheduler as preempt_scheduler
                source=preempt_scheduler(source)
            if TOKEN_HOST_WAIT:
                from prepare_token_host_wait import scheduler as producer_scheduler
                source=producer_scheduler(source)
            p.write_text(source,encoding='utf-8')
        elif name in ('src/hle/display.c','src/hle/ktimer.c'):
            import prepare_hle_overhead
            prepare=getattr(prepare_hle_overhead,'display' if name.endswith('display.c') else 'timer')
            p=gen/(Path(name).stem+'-bookkeeping.c')
            source=(ROOT/'repo'/name).read_text(encoding='utf-8')
            source=prepare(source) if os.environ.get('SHO_HLE_BOOKKEEPING','1')!='0' else source
            if name=='src/hle/display.c' and os.environ.get('SHO_FN82')=='1':
                from prepare_vblank_trace import prepare as trace_vblank
                source=trace_vblank(source)
            p.write_text(source,encoding='utf-8')
        elif name=='src/hle/clock.c':
            # Claude 157: real-time clock reads without a 64-bit division.
            from prepare_hle157 import prepare_clock
            p=gen/'clock-us.c'
            text=prepare_clock((ROOT/'repo'/name).read_text(encoding='utf-8'))
            if not p.exists() or p.read_text(encoding='utf-8')!=text:p.write_text(text,encoding='utf-8')
        elif name=='src/hle/interrupt.c':
            # 00.27: skip the 68 KB subscription scan after HLE calls when
            # nothing can be pending (vita_game/prepare_interrupt.py).
            from prepare_interrupt import prepare as prepare_interrupt
            p=gen/'interrupt-fast.c'
            text=prepare_interrupt((ROOT/'repo'/name).read_text(encoding='utf-8'))
            if not p.exists() or p.read_text(encoding='utf-8')!=text:p.write_text(text,encoding='utf-8')
        elif name=='src/hle/sascore.c':
            # Claude 117: exact SAS mixer speed-up (vita_game/prepare_sas117.py,
            # differential test vita_game/test_sas117.py). Claude 118: voices on
            # worker threads inside the synchronous call (prepare_sas118.py,
            # sas_mt118.inc, differential test vita_game/test_sas118.py).
            from prepare_sas118 import prepare as prepare_sas118
            p=gen/'sascore-118.c'
            text=prepare_sas118((ROOT/'repo'/name).read_text(encoding='utf-8'),
                                (ROOT/'vita_game/sas_mt118.inc').read_text(encoding='utf-8'))
            if os.environ.get('SHO_SAS_ASYNC')=='1':
                from prepare_sas_async import prepare as sas_async
                p=gen/'sascore-async.c'
                text=sas_async((ROOT/'repo'/name).read_text(encoding='utf-8'),
                               (ROOT/'vita_game/sas_mt118.inc').read_text(encoding='utf-8'),
                               (ROOT/'vita_game/sas_async.inc').read_text(encoding='utf-8'))
            elif os.environ.get('SHO_SAS_GUEST_WAIT')=='1':
                from prepare_sas_guest_wait import prepare as sas_guest_wait
                p=gen/'sascore-guest-wait.c'
                text=sas_guest_wait((ROOT/'repo'/name).read_text(encoding='utf-8'))
            if not p.exists() or p.read_text(encoding='utf-8')!=text:p.write_text(text,encoding='utf-8')
        elif name=='src/hle/ge.c':
            from prepare_ge_profile import prepare as prepare_ge_profile
            p=gen/'ge-coarse-profile.c'
            from prepare_prim161 import frontend,write_sources
            source=frontend(prepare_ge_profile((ROOT/'repo'/name).read_text(encoding='utf-8')))
            if os.environ.get('SHO_GE_MATRIX_UPLOADS')=='1':
                if os.environ.get('SHO_GE_WALK_FAST')!='1':raise ValueError('Matrix upload batching requires the existing register fast path')
                from prepare_ge_walk import prepare_matrix_uploads
                expression='sho_game_ge_matrix_uploads_on' if os.environ.get('SHO_GAME_NATIVE')=='1' else '1'
                source=prepare_matrix_uploads(source,word_hook='sho_command184=q->list;',enabled_expression=expression)
                if os.environ.get('SHO_GAME_NATIVE')=='1':source='#include "game_native_control.h"\n'+source
            if TOKEN_HOST_WAIT:
                from prepare_token_host_wait import ge as producer_ge
                source=producer_ge(source)
            p.write_text(source,encoding='utf-8')
            owned,decode,_=write_sources(ROOT,gen)
            sources.extend([('runtime-ge-owned161',owned),('runtime-decode-owned161',decode)])
        elif name=='src/hle/iofilemgr.c':
            # Keep identical IO results and the PSP scheduling policy. Measure
            # the actual read body separately from its subsequent token wait.
            source=(ROOT/'repo'/name).read_text(encoding='utf-8')
            from prepare_io177 import prepare as io177   # Claude 177: async sceIoReadAsync
            source=io177(source)
            source+='\n'+(ROOT/'vita_game/io309.inc').read_text(encoding='utf-8')   # Claude 309: psp_io_locate
            before='    hle_read_body(h, dst, size);\n    io_park();'
            assert source.count(before)==1
            after='''    uint32_t profile_fd=psp_arg(0);
    unsigned profile_sectors=h->sector_mode;
    uint64_t profile_at=psp_os_mono_ns();
    hle_read_body(h, dst, size);
    uint64_t profile_done=psp_os_mono_ns();
    uint32_t profile_result=psp_cpu.r[PSP_REG_V0];
    io_park();
    game_io_read_profile(profile_fd,asked,profile_result,profile_sectors,
                         profile_done-profile_at,psp_os_mono_ns()-profile_done);'''
            p=gen/'io-profile.c'
            p.write_text('#include "game.h"\n#include <psprecomp/os.h>\n'+source.replace(before,after),encoding='utf-8')
        elif name=='src/dispatch.c' and os.environ.get('SHO_FNPROF')=='1':   # FNPROF: psp_dispatch inside a push / pop
            from prepare_fnprof import dispatch_source as fnprof_dispatch
            p=gen/'dispatch-fnprof.c'
            p.write_text(fnprof_dispatch((ROOT/'repo'/name).read_text(encoding='utf-8')),encoding='utf-8')
        elif name=='src/hle/utility.c' and NATIVE_SAVEDATA:
            from prepare_save_dialog import write as savedata_utility
            p=savedata_utility(ROOT,OUT)
        elif name=='src/hle/hle.c':
            # Instrument only the Vita build; the shared desktop runtime and
            # guest scheduling policy are not changed by boot diagnostics.
            source=(ROOT/'repo'/name).read_text(encoding='utf-8')
            changes=[
                # Profiler pseudo-NIDs: FFFF0002 pre-handler, FFFF0003 post-handler
                # bookkeeping, FFFF0001 psp_sched_tick, FFFF0004 timer/interrupt tail.
                # Set, never restored: a saved value may belong to another guest thread.
                ('void psp_hle_call(uint32_t nid) {','void psp_hle_call(uint32_t nid) {\n    sho_prof_hle=0xFFFF0002u;\n    game_watch_note(SHO_W_HLE_ENTER,nid,psp_cpu.pc);'),
                ('            g_fn[i]();','            game_watch_note(SHO_W_HLE_HANDLER,nid,psp_cpu.pc);\n            sho_prof_hle=nid;\n            g_fn[i]();\n            sho_prof_hle=0xFFFF0003u;\n            game_watch_note(SHO_W_HLE_RETURN,nid,psp_cpu.pc);'),
                ('            psp_sched_tick();','            game_watch_note(SHO_W_HLE_SCHED,nid,psp_cpu.pc);\n            sho_prof_hle=0xFFFF0001u;\n            psp_sched_tick();\n            sho_prof_hle=0xFFFF0004u;'),
                ('            g_call_depth--;','            game_watch_note(SHO_W_HLE_EXIT,nid,psp_cpu.pc);\n            sho_prof_hle=0;\n            g_call_depth--;')]
            for before,after in changes:
                assert source.count(before)==1,before
                source=source.replace(before,after)
            if os.environ.get('SHO_FN82')=='1':
                # Claude 83 (diagnostic): the game thread's HLE wall, for fn82.c.
                before='void psp_hle_call(uint32_t nid) {\n'
                assert source.count(before)==1
                source=source.replace(before,'uint64_t sho83_hle_enter(void);void sho83_hle_leave(uint64_t *t);\n'+before+
                    '    __attribute__((cleanup(sho83_hle_leave))) uint64_t sho83_t=sho83_hle_enter();\n')
            from prepare_hle_wall import prepare as prepare_hle_wall
            if os.environ.get('SHO_HLE_BOOKKEEPING')!='1':
                from prepare_hle_wall import prepare_legacy as prepare_hle_wall
            source=prepare_hle_wall(source)
            from prepare_hle157 import prepare_hle as prepare_hle157   # Claude 157: NID cache
            source=prepare_hle157(source)
            from prepare_hle_overhead import hle as prepare_hle_depth
            if os.environ.get('SHO_HLE_BOOKKEEPING','1')!='0':source=prepare_hle_depth(source)
            if GUEST_PREEMPT:
                from prepare_guest_preemption import hle as preempt_hle
                source=preempt_hle(source)
            if TOKEN_HOST_WAIT:
                from prepare_token_host_wait import hle as producer_hle
                source=producer_hle(source)
            p=gen/'hle-watch.c';p.write_text('#include "watch.h"\n#include "profiler.h"\n'+source,encoding='utf-8')
        elif TOKEN_HOST_WAIT and name=='src/hle/threadman.c':
            from prepare_token_host_wait import callbacks
            p=gen/'threadman-producer.c'
            p.write_text(callbacks((ROOT/'repo'/name).read_text(encoding='utf-8')),encoding='utf-8')
        else:p=ROOT/'repo'/name
        sources.append(('runtime-'+Path(name).stem,p))
    sources+=[('geometry',ROOT/'geometry_exact.c'),('imports',GAME/'generated/sho_imports.c')]
    sources.append(('native-geometry_stack63',ROOT/'vita_game/geometry_stack63.c'))
    if TOKEN_HOST_WAIT:sources.append(('native-token_host_wait',ROOT/'vita_game/token_host_wait.c'))
    if '--runtime-only' in sys.argv:sources=[x for x in sources if x[0].startswith('runtime-')]
    if '--game-only' in sys.argv:sources=[x for x in sources if not x[0].startswith('runtime-')]
    return compile_sources(sources)
def compile_sources(sources):
    errors=[]
    jobs=int(os.environ.get('SHO_JOBS',min(12,os.cpu_count() or 4)))   # was 4 on a 24-thread machine
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        # largest first, so no big unit starts last; link order stays as listed
        for f in concurrent.futures.as_completed([pool.submit(compile_one,x) for x in sorted(sources,key=lambda x:-x[1].stat().st_size)]):
            try:print(f.result(),flush=True)
            except Exception as e:errors.append(str(e));print(str(e),flush=True)
    if errors:raise RuntimeError(f'{len(errors)} compilation failures')
    return [OUT/(name+'.o') for name,_ in sources]
def package_write(z,path,name):
    """builder (2026-11-25): one file into the package with a fixed date (zip keeps each file's time; rc7x: same 27
    files, every date different), so that the players' VPK is byte-identical to ours."""
    info=zipfile.ZipInfo(name,date_time=(2026,1,1,0,0,0));info.compress_type=zipfile.ZIP_DEFLATED;info.external_attr=0o644<<16
    info.compress_level=info._compresslevel=z.compresslevel   # as z.write did (the package's level 1)
    with open(path,'rb') as f,z.open(info,'w',force_zip64=os.path.getsize(path)>=2**31) as o:shutil.copyfileobj(f,o,1<<20)
def player_finish():
    """builder (2026-11-25), the players' build after compile_all: the units made from the player's image besides
    the game's code (PLAYER_UNITS, through compile_one as in our build), our prebuilt objects out of libsho.a, then
    the link, velf, fself, param.sfo and the package as our build recorded them (build_record.json)."""
    record=json.loads((PLAYER/'build_record.json').read_text(encoding='utf-8'))
    gen=OUT/'generated'
    from assets import movie_table_unit
    (gen/'movie_table.h').write_text(Path(os.environ['SHO_MOVIE_TABLE']).read_text())   # the builder's table: no paths
    movie_table_unit(gen)
    from prepare_sources import debug_data
    debug_data(Path(os.environ['SHO_DEBUG_ZONES']),gen)
    from prepare_guest134 import native_source as guest134_source
    from prepare_mesh117 import native_source as mesh117_source
    for path,text in ((gen/'guest134-native.c',guest134_source([(GAME/f'generated/batch-{n}.c').read_text() for n in ('030','031')])),
                      (gen/'mesh117-native.c',mesh117_source((GAME/'generated/batch-030.c').read_text()))):
        if not path.exists() or path.read_text()!=text:path.write_text(text)
    units={'game-movie_table':gen/'movie_table.c','game-debug_data':gen/'debug_data.c','game-inflate_lift':gen/'inflate_lift.c',
           'native-guest134':gen/'guest134-native.c','native-mesh117':gen/'mesh117-native.c'}
    assert set(units)==set(PLAYER_UNITS)
    for name,source in units.items():print(compile_one((name,source)),flush=True)
    stage('player units')
    # our objects (and the other files our link read from OUT, e.g. the linker script), as built and checked by us
    result=subprocess.run([str(SDK/'bin/arm-vita-eabi-ar.exe'),'x',str(PLAYER/'libsho.a')],cwd=OUT,capture_output=True,text=True,errors='replace')
    if result.returncode:raise RuntimeError('libsho.a: '+result.stderr)
    for f in sorted((PLAYER/'out_files').rglob('*')):
        if f.is_file():
            target=OUT/f.relative_to(PLAYER/'out_files');target.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(f,target)
    def place(value):
        for mark,path in (('<OUT>',OUT),('<GAME>',GAME),('<SDK>',SDK),('<ROOT>',ROOT)):value=value.replace(mark,str(path))
        return value
    for command in record['commands']:run(command['tool'],*[place(a) for a in command['args']])
    stage('player link')
    package=Path(place(record['package']))
    with zipfile.ZipFile(package,'w',zipfile.ZIP_DEFLATED,compresslevel=1,allowZip64=True) as z:
        for path,name in record['entries']:package_write(z,place(path),name)
    print('BUILT',package,package.stat().st_size,hashlib.file_digest(package.open('rb'),'sha256').hexdigest(),flush=True)
if __name__=='__main__' or os.environ.get('SHO_BUILD_MAIN')=='1':   # builder: the players' pack imports the compiled module
    if os.environ.get('SHO_INSN_COUNT')=='1':raise RuntimeError('00.93 requires the uninstrumented 00.91 guest baseline; unset SHO_INSN_COUNT')
    from prepare_intro_assets93 import prepare as prepare_intro_assets93
    update_only='--update-only' in sys.argv
    # bright: an update build inherits the immutable sidecar from its cache_seed (build_baseline.py);
    # it needs no game image, and another image's IntroRoad would change the sidecar (USA image: other hash).
    seeded_intro=OUT/'intro_world93.bin'
    # vrw265: its output is neither packed nor read; the builder skips it (it reads SH.ARC and a RAM dump)
    intro_asset=None if os.environ.get('SHO_BUILDER')=='1' else seeded_intro if update_only and seeded_intro.is_file() else prepare_intro_assets93(OUT)
    if update_only:
        # Preserve the delivered full-game shaders/bridges. This is a boot fix,
        # not an untested import of newer replay renderer experiments.
        if not (OUT/'assets-manifest.json').is_file() or not (OUT/'generated/gxm_core.inc').is_file():
            raise RuntimeError('Code-only update requires the completed full-game build')
        baseline=OUT/'release-00.01';baseline.mkdir(exist_ok=True)
        for name in ['eboot.bin','sho_native.elf','sho_native.velf','param.sfo','build-manifest.json']:
            destination=baseline/name
            if not destination.exists():shutil.copyfile(OUT/name,destination)
        with zipfile.ZipFile(OUT/'SHO_Native_Game.vpk') as old:
            for name in ['replay_v.cg','replay_f.cg']:
                destination=baseline/name
                if not destination.exists():destination.write_bytes(old.read(name))
    intro_payload=[]
    if NATIVE_INTRO:
        from prepare_native_intro_assets import prepare as native_intro_assets
        intro_payload=native_intro_assets(ROOT,OUT)
    objects=compile_all();stage('compile_all done')
    if PLAYER:player_finish();sys.exit(0)   # the players' build ends here (player_finish)
    if '--compile-only' in sys.argv or '--runtime-only' in sys.argv or '--game-only' in sys.argv:sys.exit(0)
    if update_only:
        from assets import prepare_bridges,prepare_movie_bridge
        prepare_bridges(ROOT,OUT)
        prepare_movie_bridge(ROOT,OUT)
        from assets import movie_table_unit;movie_table_unit(OUT/'generated')   # builder: the movie table's own unit
        payload=[]
    else:
        from assets import prepare_assets
        payload=prepare_assets(ROOT,OUT)
        from prepare_sources import prepare
        prepare(ROOT,OUT)
    # The isolated live model kernel requires full float intermediates for
    # integer colour quantization. Leave replay/material compiler options alone.
    core_path=OUT/'generated/gxm_core.inc'
    core=core_path.read_text(encoding='utf8')
    from prepare_gpu_allocation import prepare as prepare_gpu_allocation
    core=prepare_gpu_allocation(core)
    core_path.write_text(core,encoding='utf8')
    model_option='if(!strcmp(file,"model_v.cg"))options.useFastprecision=0;'
    if model_option not in core:
        anchor='options.optimizationLevel=2;options.useFx=1;'
        assert core.count(anchor)==1
        core_path.write_text(core.replace(anchor,anchor+'\n  '+model_option),encoding='utf8')
    core=core_path.read_text(encoding='utf8')
    # Claude 89: internal render scale as a compile-time choice (default 2x;
    # SHO_SCALE1=1 builds the native-PSP-resolution experiment). The display
    # then runs at 480*scale x 272*scale and the Vita scaler fills the screen.
    scale_anchor='static int scale=2,shadow_on=1,scene=2;'
    if scale_anchor in core:
        core=core.replace(scale_anchor,'#ifndef SHO_RENDER_SCALE\n#define SHO_RENDER_SCALE 2\n#endif\nstatic int scale=SHO_RENDER_SCALE,shadow_on=1,scene=2;')
        core_path.write_text(core,encoding='utf8')
    # The display stays 960x544 (480x272 at pitch 1024 was rejected on device).
    bad_display='fb.width=480*scale;fb.height=272*scale;'
    if bad_display in core:
        core=core.replace(bad_display,'fb.width=960;fb.height=544;')
        core_path.write_text(core,encoding='utf8')
    resident_option='if(!strcmp(file,"resident_v93.cg")||!strcmp(file,"resident_f93.cg")||!strcmp(file,"resident_f300a.cg")||!strcmp(file,"resident_f300b.cg")||!strcmp(file,"sprite_v79.cg"))options.useFastprecision=0;'
    skin_option='if(!strcmp(file,"skin_v109.cg"))options.useFastprecision=0;'
    if skin_option not in core:core_path.write_text(core.replace(model_option,model_option+'\n  '+skin_option),encoding='utf8')
    core=core_path.read_text(encoding='utf8')
    # Claude 174: on-console cache of compiled shaders. compile_shader keys
    # the full prefixed source, file/entry name and every scalar compiler
    # option (FNV-1a 64); a hit loads the GXP from ux0:data/sho_native/shcache
    # and checks it with sceGxmProgramCheck, a miss compiles as before and
    # stores the result. A changed shader or option is a different key.
    core=core_path.read_text(encoding='utf8')
    cache_helpers=r"""/* Claude 174: compiled shader cache (see build.py). */
static uint64_t sho_shc_fnv(uint64_t h,const void *p,size_t n){const unsigned char *b=p;for(size_t i=0;i<n;i++){h^=b[i];h*=1099511628211ull;}return h;}
static uint64_t sho_shc_key(const char *file,const char *src,size_t n,const SceShaccCgCompileOptions *o){
 uint64_t h=sho_shc_fnv(14695981039346656037ull,"SHO-SHC174",10);h=sho_shc_fnv(h,file,strlen(file)+1);
 h=sho_shc_fnv(h,o->entryFunctionName,strlen(o->entryFunctionName)+1);h=sho_shc_fnv(h,&o->targetProfile,sizeof o->targetProfile);
 h=sho_shc_fnv(h,&o->locale,sizeof *o-offsetof(SceShaccCgCompileOptions,locale));return sho_shc_fnv(h,src,n);
}
static SceGxmProgram *sho_shc_load(uint64_t key){
 char path[160];snprintf(path,sizeof path,ROOT"/shcache/%016llX.gxp",(unsigned long long)key);FILE *f=fopen(path,"rb");if(!f)return NULL;
 uint32_t head[4];SceGxmProgram *p=NULL;
 if(fread(head,4,4,f)==4&&head[0]==0x31434853u&&head[1]==(uint32_t)key&&head[2]==(uint32_t)(key>>32)&&head[3]>0&&head[3]<=1048576&&(p=malloc(head[3]))){
  if(fread(p,1,head[3],f)!=head[3]||sceGxmProgramCheck(p)<0||sceGxmProgramGetSize(p)!=head[3]){free(p);p=NULL;}
 }
 fclose(f);return p;
}
static void sho_shc_store(uint64_t key,const SceGxmProgram *p){
 char path[160];sceIoMkdir(ROOT"/shcache",0777);snprintf(path,sizeof path,ROOT"/shcache/%016llX.gxp",(unsigned long long)key);
 FILE *f=fopen(path,"wb");if(!f)return;const uint32_t size=sceGxmProgramGetSize(p);
 uint32_t head[4]={0x31434853u,(uint32_t)key,(uint32_t)(key>>32),size};
 const int ok=fwrite(head,4,4,f)==4&&fwrite(p,1,size,f)==size;fclose(f);if(!ok)sceIoRemove(path);
}
"""
    fn='static SceGxmProgram *compile_shader(const char *file,int fragment,int variant){'
    if cache_helpers not in core:
        assert core.count(fn)==1
        core=core.replace(fn,cache_helpers+fn)
        compile_anchor=' SceShaccCgCallbackList callbacks;sceShaccCgInitializeCallbackList(&callbacks,SCE_SHACCCG_TRIVIAL);callbacks.openFile=open_shader;\n'
        assert core.count(compile_anchor)==1
        lookup=(' const uint64_t shc_key=sho_shc_key(file,src,n+pn,&options);SceGxmProgram *shc_hit=sho_shc_load(shc_key);\n'
                ' if(shc_hit){free(src);fprintf(log_file,"SHADER CACHE hit file=%s variant=%d key=%016llX bytes=%u\\n",file,variant,(unsigned long long)shc_key,sceGxmProgramGetSize(shc_hit));\n'
                '  fprintf(log_file,"COMPILE TIME file=%s variant=%d elapsed_ms=%.3f cached=1\\n",file,variant,(sceKernelGetProcessTimeWide()-compile_start)/1000.);fflush(log_file);mark_progress("AFTER compile_shader");return shc_hit;}\n')
        core=core.replace(compile_anchor,lookup+compile_anchor)
        store_anchor='sceShaccCgDestroyCompileOutput(out);free(src);CHECK(sceGxmProgramCheck(p));\n'
        assert core.count(store_anchor)==1
        core=core.replace(store_anchor,store_anchor+' sho_shc_store(shc_key,p);\n')
        core_path.write_text(core,encoding='utf8')
    # Claude 191: count real compiles (cache misses) for the location run, and
    # retry a failed on-device compile with lower optimisation before the
    # fatal stop. Hospital: resident_f93 variant 458 (normal 8, state 4851A)
    # hit "fatal internal error" although it compiled in an earlier run. A
    # retried program is stored under the requested key and logged.
    core=core_path.read_text(encoding='utf8')
    if 'sho_shader_compiles' not in core:
        assert core.count(fn)==1
        core=core.replace(fn,'unsigned sho_shader_compiles,sho_shader_retries;\n'+fn)
        stored=' sho_shc_store(shc_key,p);\n'
        assert core.count(stored)==1
        core=core.replace(stored,' sho_shc_store(shc_key,p);sho_shader_compiles++;\n')
        failed='fflush(log_file);if(!out->programData||!out->programSize)fatal("shader compile failed",-1);'
        assert core.count(failed)==1
        retry=('fflush(log_file);\n'
               ' for(int retry=1;(!out->programData||!out->programSize)&&retry<=2;retry++){\n'
               '  sho_shader_retries++;sceShaccCgDestroyCompileOutput(out);options.optimizationLevel=retry==1?1:0;if(retry==2)options.useFastmath=0;\n'
               '  fprintf(log_file,"SHADER RETRY file=%s variant=%d optimization=%d fastmath=%u\\n",file,variant,options.optimizationLevel,options.useFastmath);fflush(log_file);\n'
               '  out=sceShaccCgCompileProgram(&options,&callbacks,0);if(!out)fatal("shader compiler returned NULL",-1);\n'
               '  for(int i=0;i<out->diagnosticCount;i++)fprintf(log_file,"SHADER %s variant=%d level=%d %s\\n",file,variant,out->diagnostics[i].level,out->diagnostics[i].message);fflush(log_file);\n'
               ' }\n'
               ' if(!out->programData||!out->programSize)fatal("shader compile failed",-1);')
        core=core.replace(failed,retry)
        core_path.write_text(core,encoding='utf8')
    # Claude 248: extra vertex-program defines (light-configuration variants, vl248.inc).
    core=core_path.read_text(encoding='utf8')
    # Claude 248d: light-configuration variants compile on a background thread
    # (vl248.inc). Only the compiler call itself (shared compiler_input and the
    # library) is locked; the prefix, source read and shader-cache lookup stay
    # outside, so a cached compile never waits for a background one. The extra
    # defines and the loading-screen skip apply only on the variant thread.
    vl_pre=' if(!fragment&&sho_vl248_prefix){size_t vq=strlen(prefix);snprintf(prefix+vq,sizeof prefix-vq,"%s",sho_vl248_prefix);}\n'
    vl_body_fn='static SceGxmProgram *compile_shader_body(const char *file,int fragment,int variant){'
    vl_status='COMPILING %s SHADER %d",fragment?"FRAGMENT":"VERTEX",variant);loading_status(message);'
    if 'sho_vl248_owner' not in core:
        if 'compile_shader_body' in core:   # undo the 248c form
            core=core.replace('static const char *sho_vl248_prefix;\nstatic SceGxmProgram *compile_shader(const char *file,int fragment,int variant);\n'+vl_body_fn,fn)
            core=core.replace(vl_status.replace('loading_status(message);','if(!sho_vl248_prefix)loading_status(message);'),vl_status)
            core=core.replace(vl_pre,'')
            x=core.index('static SceKernelLwMutexWork sho_compile_mutex;')
            y=core.index('sho_vl248_prefix=NULL;sho_compile_lock(0);return p;\n}\n',x)+len('sho_vl248_prefix=NULL;sho_compile_lock(0);return p;\n}\n')
            core=core[:x]+core[y:]
        elif 'static const char *sho_vl248_prefix;\n'+fn in core:   # undo the 248/248b form
            core=core.replace('static const char *sho_vl248_prefix;\n'+fn,fn).replace(vl_pre,'')
        assert 'sho_vl248' not in core and 'compile_shader_body' not in core and core.count(fn)==1
        core=core.replace(fn,
            'static const char *sho_vl248_prefix;static SceUID sho_vl248_owner=-1;\n'
            'static SceKernelLwMutexWork sho_compile_mutex;static int sho_compile_mutex_ready;\n'
            'static void sho_compile_lock(int on){\n'
            ' if(!sho_compile_mutex_ready){CHECK(sceKernelCreateLwMutex(&sho_compile_mutex,"sho_compile",0,0,NULL));sho_compile_mutex_ready=1;} /* first compile: boot thread */\n'
            ' if(on)CHECK(sceKernelLockLwMutex(&sho_compile_mutex,1,NULL));else CHECK(sceKernelUnlockLwMutex(&sho_compile_mutex,1));\n'
            '}\n'+fn)
        assert core.count(vl_status)==1
        core=core.replace(vl_status,vl_status.replace('loading_status(message);','if(sceKernelGetThreadId()!=sho_vl248_owner)loading_status(message);'))
        vl_anchor=' size_t pn=strlen(prefix);char *src=malloc(n+pn+1);'
        assert core.count(vl_anchor)==1
        core=core.replace(vl_anchor,' if(!fragment&&sho_vl248_prefix&&sceKernelGetThreadId()==sho_vl248_owner){size_t vq=strlen(prefix);snprintf(prefix+vq,sizeof prefix-vq,"%s",sho_vl248_prefix);}\n'+vl_anchor)
        input_line=' compiler_input=(SceShaccCgSourceFile){file,src,(unsigned)(n+pn)};\n'
        assert core.count(input_line)==1
        core=core.replace(input_line,'')
        callbacks=' SceShaccCgCallbackList callbacks;sceShaccCgInitializeCallbackList(&callbacks,SCE_SHACCCG_TRIVIAL);callbacks.openFile=open_shader;\n'
        assert core.count(callbacks)==1
        core=core.replace(callbacks,' sho_compile_lock(1);'+input_line.lstrip()+callbacks)
        checked='sceShaccCgDestroyCompileOutput(out);free(src);CHECK(sceGxmProgramCheck(p));\n'
        assert core.count(checked)==1
        core=core.replace(checked,checked+' sho_compile_lock(0);\n')
        end_anchor='mark_progress("AFTER compile_shader");return p;\n}\n'
        assert core.count(end_anchor)==1
        core=core.replace(end_anchor,end_anchor+
            'static SceGxmProgram *compile_shader_vl248(const char *file,int variant,const char *prefix){   /* variant thread only */\n'
            ' sho_vl248_owner=sceKernelGetThreadId();sho_vl248_prefix=prefix;SceGxmProgram *p=compile_shader(file,0,variant);sho_vl248_prefix=NULL;return p;\n'
            '}\n')
        core_path.write_text(core,encoding='utf8')
    # Claude 250: the flashlight beam-only program mode (material extra bit 0).
    core=core_path.read_text(encoding='utf8')
    if 'SHO_BEAM_ONLY' not in core:
        cov='snprintf(prefix+coverage_prefix,sizeof prefix-coverage_prefix,"#define SHO_COVERAGE %u\\n",!!(pixel_state&SHO_S_COVERAGE));'
        assert core.count(cov)==1
        core=core.replace(cov,cov+'\n {size_t pb=strlen(prefix);snprintf(prefix+pb,sizeof prefix-pb,"#define SHO_BEAM_ONLY %u\\n",fragment&&(unsigned)variant>=SHO_EXPERIMENT_SHADER_COUNT?material_cache[(unsigned)variant-SHO_EXPERIMENT_SHADER_COUNT].extra&SHO_X_BEAM_ONLY:0u);}')
        core_path.write_text(core,encoding='utf8')
    # Claude 262: GXM parameter buffer size (MiB) from SHO_PB_MB; default 16 (SDK).
    core=core_path.read_text(encoding='utf8')
    pb_mb=int(os.environ.get('SHO_PB_MB','16'))
    pb_new=f'ip.parameterBufferSize={pb_mb}u*1024u*1024u;' if pb_mb!=16 else 'ip.parameterBufferSize=SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE;'
    pb_core=re.sub(r'ip\.parameterBufferSize=[^;]*;',pb_new,core,count=1)
    if pb_core!=core:core_path.write_text(pb_core,encoding='utf8');core=pb_core
    # Claude 131: log each blend factor GXM cannot express (renderer.c).
    approx_old='static SceGxmBlendFactor factor(int k,int dst,uint32_t fix){'
    approx_new='void sho_blend_approx131(int k,int dst,uint32_t fix);\n'+approx_old
    if approx_new not in core:
        assert core.count(approx_old)==1
        core=core.replace(approx_old,approx_new)
        assert core.count(' approximate_blends++;return SCE_GXM_BLEND_FACTOR_ONE;')==1
        core=core.replace(' approximate_blends++;return SCE_GXM_BLEND_FACTOR_ONE;',' approximate_blends++;sho_blend_approx131(k,dst,fix);return SCE_GXM_BLEND_FACTOR_ONE;')
        core_path.write_text(core,encoding='utf8')
    core=core_path.read_text(encoding='utf8')
    # Claude 130: native FIXB destination factor (vita_gxm/compositor.h).
    fixed_dst_old='b.colorDst=factor(d->dst,1,d->fixb);if(d->eq==1)b.colorFunc=SCE_GXM_BLEND_FUNC_SUBTRACT;else if(d->eq==2)b.colorFunc=SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT;else if(d->eq!=0)approximate_blends++;}'
    fixed_dst_new='b.colorDst=sho_fixed_dst130(d,(unsigned)base)?SCE_GXM_BLEND_FACTOR_SRC_ALPHA:factor(d->dst,1,d->fixb);if(d->eq==1)b.colorFunc=SCE_GXM_BLEND_FUNC_SUBTRACT;else if(d->eq==2)b.colorFunc=SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT;else if(d->eq!=0)approximate_blends++;}'
    if fixed_dst_new not in core:
        assert core.count(fixed_dst_old)==1
        core_path.write_text(core.replace(fixed_dst_old,fixed_dst_new),encoding='utf8')
    core=core_path.read_text(encoding='utf8')
    resident_option93=resident_option.replace('||!strcmp(file,"resident_f300a.cg")||!strcmp(file,"resident_f300b.cg")','')   # Claude 300: widen, never duplicate
    if resident_option not in core and resident_option93 in core:core_path.write_text(core.replace(resident_option93,resident_option),encoding='utf8')
    elif resident_option not in core:core_path.write_text(core.replace(model_option,model_option+'\n  '+resident_option),encoding='utf8')
    # Live-only capacity experiment. Keep replay sources, other targets and
    # command rings unchanged; update-only must apply this persistently too.
    core=core_path.read_text(encoding='utf8')
    capacity_marker='/* LIVE_SCENE_CAPACITY126 */'
    if capacity_marker not in core:
        anchor='rp.scenesPerFrame=1;rp.multisampleMode=SCE_GXM_MULTISAMPLE_NONE;rp.driverMemBlock=-1;CHECK(sceGxmCreateRenderTarget(&rp,&t->rt));'
        assert core.count(anchor)==1
        replacement='''rp.scenesPerFrame=1;rp.multisampleMode=SCE_GXM_MULTISAMPLE_NONE;rp.driverMemBlock=-1;
 /* LIVE_SCENE_CAPACITY126 */
 unsigned driver_bytes_one=0,driver_bytes_selected=0;
 CHECK(sceGxmGetRenderTargetMemSize(&rp,&driver_bytes_one));
 if(addr==0x0404C000u)rp.scenesPerFrame=8;
 CHECK(sceGxmGetRenderTargetMemSize(&rp,&driver_bytes_selected));
 CHECK(sceGxmCreateRenderTarget(&rp,&t->rt));
 if(log_file){fprintf(log_file,"GXM TARGET126 addr=%08X width=%d height=%d scenes=%u driver_bytes_one=%u driver_bytes_selected=%u\\n",(unsigned)addr,w,h,(unsigned)rp.scenesPerFrame,driver_bytes_one,driver_bytes_selected);fflush(log_file);}'''
        core_path.write_text(core.replace(anchor,replacement),encoding='utf8')
    # boot1 (Fable): the shader programs of compile_shader come from the GXPs
    # shipped in the eboot first (tour bundle + ngx_boot1_bundle.inc, renderer.c),
    # then the console cache; the per-program loading screen (a vblank wait
    # each) is shown only when a program is really compiled. Added lines only,
    # each marked BOOT1 (build_baseline.py audit strips exactly those).
    core=core_path.read_text(encoding='utf8')
    boot1_version='/* BOOT1 */ /* v3 */'
    if boot1_version not in core:
        core='\n'.join(l for l in core.split('\n') if '/* BOOT1 */' not in l)   # an older BOOT1 form: added lines only
        # After the Claude 174 helpers (their text must stay contiguous: that
        # block re-checks it on every build): a wrapper that looks in the
        # shipped bundles first, and every later sho_shc_load call uses it.
        after174='unsigned sho_shader_compiles,sho_shader_retries;\n'
        assert core.count(after174)==1
        core=core.replace(after174,'static SceGxmProgram *sho_boot1_bundle(uint64_t key);static void sho_boot1_miss(uint64_t key); '+boot1_version+'\n'
                          'static SceGxmProgram *sho_boot1_shc_load(uint64_t key){SceGxmProgram *b1=sho_boot1_bundle(key);if(b1)return b1;sho_boot1_miss(key);return sho_shc_load(key);} /* BOOT1 */\n'
                          '#define sho_shc_load sho_boot1_shc_load /* BOOT1 */\n'+after174)
        assert core.count(fn)==1
        core=core.replace(fn,'static char sho_boot1_status[80];static void sho_boot1_note(const char *m){snprintf(sho_boot1_status,sizeof sho_boot1_status,"%s",m);} /* BOOT1 */\n'
                          '#define loading_status(m) sho_boot1_note(m) /* BOOT1 */\n'+fn)
        miss=' sho_compile_lock(1);compiler_input=(SceShaccCgSourceFile){file,src,(unsigned)(n+pn)};\n'
        assert core.count(miss)==1
        core=core.replace(miss,' if(sceKernelGetThreadId()!=sho_vl248_owner&&sho_boot1_status[0])(loading_status)(sho_boot1_status); /* BOOT1 */\n'+miss)
        vl='static SceGxmProgram *compile_shader_vl248(const char *file,int variant,const char *prefix){'
        assert core.count(vl)==1
        core=core.replace(vl,'#undef loading_status /* BOOT1 */\n'+vl)
        core_path.write_text(core,encoding='utf8')
    # vrw236 (boot screen): the host's loading_status shows the game's own loading picture (ui_jpeg.c sho_boot_splash:
    # splash272.jpg from the player's disc image) instead of the status text; the message goes to the log only. Added
    # lines only, marked BOOT1 (the boot screen's mark: build_baseline.py audit strips exactly those); the old text line
    # stays as the fallback when the picture is missing.
    core=core_path.read_text(encoding='utf8')
    if '/* BOOTSPLASH2 */' not in core:
        head='static void loading_status(const char *message){\n if(!display_mem)return;\n'
        assert core.count(head)==1, 'loading_status head not found'
        core=core.replace(head,'int sho_boot_splash(uint32_t *display_mem); /* BOOT1 */ /* BOOTSPLASH2 */\n'+head+
                          ' if(sho_boot_splash((uint32_t *)display_mem)){fprintf(stderr,"BOOT status %s\\n",message);display_cpu();return;} /* BOOT1 */ /* BOOTSPLASH2 */\n')
        core_path.write_text(core,encoding='utf8')
    # Debug menu / automatic run sources: regenerated on every build, update-only too.
    from prepare_sources import prepare_debug
    prepare_debug(ROOT,OUT)
    if os.environ.get('SHO_VRW')=='1':   # VRW_RULES_RU.md: the Vita RenderWare driver, isolated and checked
        stage('before vrw gates');vrw_gates_and_objects=vrw_build(objects);stage('vrw gates + driver objects')
    for name in ['prim_executor161','prim_front161','host','renderer','copy147','debug','audio','movie','jpeg_reference','thread_selftest','watch','memory_fast','inflate_fast','profiler','wall44','bench','fpu_fast68','expand72','native_movie','movie_avc','local86','asset93','vfpu_c','early101','matrix105','matrix106','matrix107','claude_leaf','claude_pool','defer208','fn82','lean177','log126','rw184','rw189','rw115','mesh117','gu118','guest134','sound309','ngu']+(['vrw_game','vrw_oldpath'] if os.environ.get('SHO_VRW')=='1' else [])+(['heap_track'] if os.environ.get('SHO_HEAPTRACK')=='1' else [])+(['ic230'] if os.environ.get('SHO_IC230')=='1' else [])+(['membench271'] if os.environ.get('SHO_MEMBENCH')=='1' else [])+(['flash293'] if os.environ.get('SHO_FLASH293')=='1' else [])+(['ui_jpeg'] if os.environ.get('SHO_UI_RASTER_NATIVE')=='1' or os.environ.get('SHO_VRW')=='1' else []):
        source=OUT/'generated/movie-port.c' if name=='movie' else ROOT/'vita_game'/f'{name}.c'
        if name=='guest134':
            from prepare_guest134 import native_source
            text=native_source([(GAME/f'generated/batch-{n}.c').read_text() for n in ('030','031')]);source=OUT/'generated/guest134-native.c'
            if not source.exists() or source.read_text()!=text:source.write_text(text)
        if name=='mesh117':
            from prepare_mesh117 import native_source
            text=native_source((GAME/'generated/batch-030.c').read_text());source=OUT/'generated/mesh117-native.c'
            if not source.exists() or source.read_text()!=text:source.write_text(text)
        if name=='rw115':
            from prepare_rw115 import native_source
            text=native_source(source.read_text());source=OUT/'generated/rw115-native.c'
            if not source.exists() or source.read_text()!=text:source.write_text(text)
        print(compile_one(('native-'+name,source)),flush=True)
        objects.append(OUT/f'native-{name}.o')
    # builder (2026-11-25): "game-" units are made from the player's image and built on the player's PC (the
    # movie table: assets.py; the debug menu's tables: prepare_sources.py); every other object of ours can ship prebuilt
    for unit in ('movie_table','debug_data','inflate_lift'):
        print(compile_one(('game-'+unit,OUT/f'generated/{unit}.c')),flush=True)
        objects.append(OUT/f'game-{unit}.o')
    if os.environ.get('SHO_BENCH')=='1':   # bench stand S0-S2: scripted scenarios from ux0:data/sho_native/bench/run.txt, inert without it
        for unit in ('sho_bench','sho_bench_io')+(('sho_bench_rec','sho_rec_io','sho_rec_sim','sho_f1_shadow') if BENCH_REC else ()):   # SHO_BENCH_REC: the F1 recorder (sho_bench_rec.c); rec1: memory block + writer thread, F2-F4 recorder; E5b: F1 shadow mode
            print(compile_one(('native-'+unit,ROOT/'vita_game'/(unit+'.c'))),flush=True)
            objects.append(OUT/('native-'+unit+'.o'))
        if BENCH_REC:   # F1 E5b: the portable F1 core, adapter and comparison (vita_game/f1), one object each
            for unit in F1_UNITS:
                print(compile_one(('native-f1_'+unit,ROOT/'vita_game/f1'/('f1_'+unit+'.c'))),flush=True)
                objects.append(OUT/('native-f1_'+unit+'.o'))
    if os.environ.get('SHO_SUBTREE_TIMER')=='1':   # P82: psp_func_X around the renamed native-unit functions
        from prepare_subtree_timer import timer_wrappers
        wrappers=OUT/'generated/timer_wrappers.c'
        if not wrappers.exists() or wrappers.read_text()!=timer_wrappers():wrappers.write_text(timer_wrappers())
        print(compile_one(('native-timer_wrappers',wrappers)),flush=True)
        objects.append(OUT/'native-timer_wrappers.o')
    if NATIVE_INTRO:
        for name in ('native_intro_game','native_game_frame','native_scene_route','native_game_scene','native_fog_adapter','native_camera','native_fog','native_scene','native_assets','native_asset_loader','native_image','native_gpu_vita','native_world_mesh','native_world_gxm','native_fog_gxm','native_frame_gxm'):
            print(compile_one(('native-'+name,ROOT/'vita_game'/f'{name}.c')),flush=True)
            objects.append(OUT/f'native-{name}.o')
    for name in ['font_hle','origins_hle']:
        p=OUT/'generated'/f'{name}.c'
        print(compile_one(('bridge-'+name,p)),flush=True);objects.append(OUT/f'bridge-{name}.o')
    # vrw274: music decoded on the Vita from the game's own ATRAC3 stream (replaces audio_hle.c + audio/*.pcm)
    FFA=ROOT/'vita_game/third_party/ffmpeg_atrac'
    for name,src in [('native-audio_atrac',ROOT/'vita_game/audio_atrac.c'),('native-atrac_track',ROOT/'vita_game/atrac_track.c'),
                     ('native-ffatrac-atrac',FFA/'atrac.c'),('native-ffatrac-atrac3',FFA/'atrac3.c'),('native-ffatrac-shim',FFA/'sho_ffshim.c'),
                     # vrw282: the movie sound decoded on the Vita (replaces movies/*.pcm): FFmpeg's ATRAC3plus, unmodified
                     ('native-movie_at3p',ROOT/'vita_game/movie_at3p.c'),('native-ffatrac-atrac3plus',FFA/'atrac3plus.c'),
                     ('native-ffatrac-atrac3plusdec',FFA/'atrac3plusdec.c'),('native-ffatrac-atrac3plusdsp',FFA/'atrac3plusdsp.c')]:
        print(compile_one((name,src)),flush=True);objects.append(OUT/f'{name}.o')
    if os.environ.get('SHO_FRAME_DIAG')=='1':
        print(compile_one(('native-frame_diag',ROOT/'vita_game/frame_diag.c')),flush=True)
        objects.append(OUT/'native-frame_diag.o')
    if SAFE_STDIO:
        print(compile_one(('native-safe_stdio',ROOT/'vita_game/safe_stdio.c')),flush=True)
        objects.append(OUT/'native-safe_stdio.o')
    if os.environ.get('SHO_STARTUP_NATIVE_TRACE')=='1':
        print(compile_one(('native-startup_native_trace',ROOT/'vita_game/startup_native_trace.c')),flush=True)
        objects.append(OUT/'native-startup_native_trace.o')
    if os.environ.get('SHO_A2_NATIVE_FIELD')=='1' or os.environ.get('SHO_A2_NATIVE')=='1' or os.environ.get('SHO_NATIVE_PARTICLE_FIELD')=='1':
        raise ValueError('s1b: simulation_a2.c is gone; the cloud fields are cloud_native.c (SHO_PTX_NATIVE)')
    if os.environ.get('SHO_A2_NATIVE')=='1':
        for unit in ('animation_a2','particles_draw_a2'):
            print(compile_one(('native-'+unit,ROOT/'vita_game'/f'{unit}.c')),flush=True)
            objects.append(OUT/('native-'+unit+'.o'))
    if os.environ.get('SHO_NATIVE_LIT_PARTICLES')=='1':
        raise ValueError('s1b: particles_lit_native.c is gone; the lit cloud sprites are cloud_native.c (SHO_PTX_NATIVE)')
    if os.environ.get('SHO_PARTICLES_NATIVE_AB')=='1':
        if os.environ.get('SHO_NATIVE_LIT_PARTICLES')!='1' or os.environ.get('SHO_NATIVE_PARTICLE_FIELD')!='1':
            raise ValueError('N6 comparison requires both semantic particle controllers')
        print(compile_one(('native-particles_native_control',ROOT/'vita_game/particles_native_control.c')),flush=True)
        objects.append(OUT/'native-particles_native_control.o')
    if os.environ.get('SHO_GAME_NATIVE')=='1':
        for unit in ('frame_hierarchy_native','pipeline_native','game_native_control','world_link_native','light_native'):
            print(compile_one(('native-'+unit,ROOT/'vita_game'/f'{unit}.c')),flush=True)
            objects.append(OUT/('native-'+unit+'.o'))
        if os.environ.get('SHO_WORLD_SCENE','1')=='1':   # Fable s3
            print(compile_one(('native-world_scene_native',ROOT/'vita_game/world_scene_native.c')),flush=True)
            objects.append(OUT/'native-world_scene_native.o')
        if os.environ.get('SHO_WORLD_DRAW','1')=='1' and os.environ.get('SHO_NATIVE_MODEL_GEOMETRY')=='1':   # Fable s3b
            print(compile_one(('native-world_draw_native',ROOT/'vita_game/world_draw_native.c')),flush=True)
            objects.append(OUT/'native-world_draw_native.o')
    if os.environ.get('SHO_PTX_NATIVE','1')!='0':   # Fable s1: the particle subsystem; s1b: the cloud fields
        for unit in ('ptx_native','cloud_native'):
            print(compile_one(('native-'+unit,ROOT/'vita_game'/f'{unit}.c')),flush=True)
            objects.append(OUT/('native-'+unit+'.o'))
    if os.environ.get('SHO_PHYSICS_NATIVE')=='1':   # Fable PX
        for p in PHYSICS_SOURCES:
            print(compile_one(('native-physics-'+p.stem,p)),flush=True)
            objects.append(OUT/('native-physics-'+p.stem+'.o'))
    if os.environ.get('SHO_MEMORY_KEYS_NATIVE')=='1':   # Fable M4
        print(compile_one(('native-memory_keys_native',ROOT/'vita_game/memory_keys_native.c')),flush=True)
        objects.append(OUT/'native-memory_keys_native.o')
    # round 2 (services_mc): enemy/effect services as C; monster_io.inc and body_capsules_native.c call them
    print(compile_one(('native-services_mc',ROOT/'vita_game/services_mc/services_mc.c')),flush=True)
    objects.append(OUT/'native-services_mc.o')
    if os.environ.get('SHO_BODY_CAPSULES_NATIVE')=='1':   # Fable A2
        print(compile_one(('native-body_capsules_native',ROOT/'vita_game/body_capsules_native.c')),flush=True)
        objects.append(OUT/'native-body_capsules_native.o')
    if os.environ.get('SHO_FRUSTUM_SPHERE_NATIVE','1')=='1':   # Fable A5
        print(compile_one(('native-frustum_sphere_native',ROOT/'vita_game/frustum_sphere_native.c')),flush=True)
        objects.append(OUT/'native-frustum_sphere_native.o')
    if os.environ.get('SHO_GLARE_NATIVE','1')=='1':   # g2
        print(compile_one(('native-glare_native',ROOT/'vita_game/glare_native.c')),flush=True)
        objects.append(OUT/'native-glare_native.o')
    if os.environ.get('SHO_BRIGHT_NATIVE','0' if os.environ.get('SHO_VRW')=='1' and os.environ.get('SHO_VRW_POSTFX','1')=='1' else '1')=='1':   # bright: the brightness curve as Vita C (off under SHO_VRW postfx)
        print(compile_one(('native-gamma_native',ROOT/'vita_game/gamma_native.c')),flush=True)
        objects.append(OUT/'native-gamma_native.o')
    if os.environ.get('SHO_EASE_NATIVE','1')=='1':   # native/ease.c (no PSP dependency)
        print(compile_one(('pure-ease',ROOT/'vita_game/native/ease.c')),flush=True)
        objects.append(OUT/'pure-ease.o')
    if os.environ.get('SHO_PORT_OPTIONS','1')=='1':   # port options: setting + text edits (pure), the guest boundary (see the rename block)
        print(compile_one(('pure-port_options',ROOT/'vita_game/native/port_options.c')),flush=True)
        objects.append(OUT/'pure-port_options.o')
        print(compile_one(('native-port_options_guest',ROOT/'vita_game/port_options_guest.c')),flush=True)
        objects.append(OUT/'native-port_options_guest.o')
    if os.environ.get('SHO_SHADOW_NATIVE','1')=='1':   # shadow1: foot shadows as Vita C
        print(compile_one(('native-shadow_native',ROOT/'vita_game/shadow_native.c')),flush=True)
        objects.append(OUT/'native-shadow_native.o')
        print(compile_one(('native-stage_diag',ROOT/'vita_game/stage_diag.c')),flush=True)   # streetd3
        objects.append(OUT/'native-stage_diag.o')
        for unit in ('scene_cpu1','scene_world','scene_objects'):   # core split P2-P4 (2026-11-20)
            print(compile_one(('native-split_'+unit,ROOT/'vita_game'/'split'/f'{unit}.c')),flush=True)
            objects.append(OUT/('native-split_'+unit+'.o'))
    if os.environ.get('SHO_NRW','1')!='0':   # NRW WP0: native render walk contract (nrw.h); runs only with ux0:data/sho_native/nrw.txt
        for unit in ('nrw_emit','nrw_compare','nrw_walk','nrw_light','nrw_static'):   # WP4: nrw_walk (the 0896E108 unit driver); WP2: nrw_light.c, nrw_static.c
            print(compile_one(('native-'+unit,ROOT/'vita_game'/f'{unit}.c')),flush=True)
            objects.append(OUT/('native-'+unit+'.o'))
        print(compile_one(('native-nrw_texture',ROOT/'vita_game/nrw_texture.c')),flush=True)   # NRW WP1: material + texture (nrw.h)
        objects.append(OUT/'native-nrw_texture.o')
        if os.environ.get('SHO_NRW_SKIN','1')!='0':   # NRW WP3: skinned atomics (nrw_skin_bones, nrw_skin_render)
            print(compile_one(('native-nrw_skin',ROOT/'vita_game/nrw_skin.c')),flush=True)
            objects.append(OUT/'native-nrw_skin.o')
    if os.environ.get('SHO_CAMERA_NATIVE','1')=='1':   # fix/camera: the start of a camera as Vita C
        print(compile_one(('native-camera_native',ROOT/'vita_game/camera_native.c')),flush=True)
        objects.append(OUT/'native-camera_native.o')
    print(compile_one(('native-hot_b_native',ROOT/'vita_game/hot_b_native.c')),flush=True)   # group b: see the rename block above
    objects.append(OUT/'native-hot_b_native.o')
    if os.environ.get('SHO_PLAYER_NATIVE','1')=='1':   # player: see the rename block above
        print(compile_one(('native-player_native',ROOT/'vita_game/player_native.c')),flush=True)
        objects.append(OUT/'native-player_native.o')
    print(compile_one(('native-sho_jobs',ROOT/'vita_game/jobs/sho_jobs.c')),flush=True)   # vrw188: fork-join on CPU0-2 (jobs/sho_jobs.h)
    objects.append(OUT/'native-sho_jobs.o')
    print(compile_one(('native-msgbus',ROOT/'vita_game/msgbus/msgbus.c')),flush=True)   # mc2: the message bus 0890D978 (always: msglog calls sho_msg_deliver)
    objects.append(OUT/'native-msgbus.o')
    if os.environ.get('SHO_ANIM_MC','1')=='1' and os.environ.get('SHO_A1_NATIVE')=='1':   # round 2 anim_mc: see the rename block above
        for n in ('anim_mc','anim_mc_game'):
            print(compile_one((f'native-{n}',ROOT/f'vita_game/anim_mc/{n}.c')),flush=True)
            objects.append(OUT/f'native-{n}.o')
    if os.environ.get('SHO_PLAYER_MC','1')=='1':   # vrw188 player_mc: see the rename block above
        for n in ('player_mc_core','player_mc_game'):
            print(compile_one((f'native-{n}',ROOT/f'vita_game/player_mc/{n}.c')),flush=True)
            objects.append(OUT/f'native-{n}.o')
    if os.environ.get('SHO_PLAYER_MC2','1')=='1':   # mc2 part A: see the rename block above; part B player_b.c
        for n in ('pmc2_core','pmc2_tick','pmc2_game'):
            print(compile_one((f'native-{n}',ROOT/f'vita_game/player_mc2/{n}.c')),flush=True)
            objects.append(OUT/f'native-{n}.o')
        print(compile_one(('native-player_b',ROOT/'vita_game/player_mc2/player_b.c')),flush=True)
        objects.append(OUT/'native-player_b.o')
    if os.environ.get('SHO_CHARS_MC','1')!='0' and os.environ.get('SHO_MONSTER_NATIVE','1')!='0':   # vrw188 chars_mc: plain enemies' update on CPU0-2
        print(compile_one(('native-chars_mc',ROOT/'vita_game/chars_mc/chars_mc.c')),flush=True)
        objects.append(OUT/'native-chars_mc.o')
    if os.environ.get('SHO_CHARSM_MC','1')!='0' and (ROOT/'vita_game/charsm_mc/charsm_mc.c').exists():   # charsm_mc block 1: plain post-contact updates batched after the contact loop on CPU0-2 (weak hooks in physics/pn_dispatch.c; toggle ux0:data/sho_native/charsm_mc.txt)
        print(compile_one(('native-charsm_mc',ROOT/'vita_game/charsm_mc/charsm_mc.c')),flush=True)
        objects.append(OUT/'native-charsm_mc.o')
    if os.environ.get('SHO_HOT_A_NATIVE','1')=='1':   # hot group a: see the rename block above
        print(compile_one(('native-hot_a_native',ROOT/'vita_game/hot_a_native.c')),flush=True)
        objects.append(OUT/'native-hot_a_native.o')
    if os.environ.get('SHO_HOT_C_NATIVE','1')=='1':   # native-hot group c: see the rename block above
        print(compile_one(('native-hot_c_native',ROOT/'vita_game/hot_c_native.c')),flush=True)
        objects.append(OUT/'native-hot_c_native.o')
        if os.environ.get('SHO_FX_NATIVE','1')=='1':   # vrw152 F2: the effect slot tick as Vita C (weak hooks in hot_c_native.c)
            print(compile_one(('native-fx_native',ROOT/'vita_game/fx_native.c')),flush=True)
            objects.append(OUT/'native-fx_native.o')
            if os.environ.get('SHO_FX_MC','1')=='1':   # F2-MC: the effect slot loop in phases over sho_jobs (weak hook in hot_c_native.c fx_tick)
                print(compile_one(('native-fx_mc',ROOT/'vita_game/fx_mc/fx_mc.c')),flush=True)
                objects.append(OUT/'native-fx_mc.o')
                print(compile_one(('native-fx_gpu',ROOT/'vita_game/fx_mc/fx_gpu.c')),flush=True)   # FXGPU: packed effect poses (modes 1-2), stage 2 CPU skip of unread effect leaves (mode 3, the default; fx_gpu.txt)
                objects.append(OUT/'native-fx_gpu.o')
            if os.environ.get('SHO_FX_END','1')=='1':   # FX-END: effect end callbacks + release 08869CB0 as Vita C (weak hook in hot_c_native.c fx_tick)
                print(compile_one(('native-fx_end_mc',ROOT/'vita_game/fx_end_mc/fx_end_mc.c')),flush=True)
                objects.append(OUT/'native-fx_end_mc.o')
    if os.environ.get('SHO_FNPROF')=='1':   # FNPROF (diagnostic): the function cost sampler
        print(compile_one(('native-fnprof',ROOT/'vita_game/fnprof.c')),flush=True)
        objects.append(OUT/'native-fnprof.o')
    if os.environ.get('SHO_INFLATE_HOST')=='1':   # Fable Z1: zlib 1.2.3 for the game's inflate()
        for unit in ('adler32','zutil','inftrees','inffast','inflate'):
            print(compile_one(('native-zlib_'+unit,ROOT/'vita_game/third_party/zlib123'/(unit+'.c'))),flush=True)
            objects.append(OUT/('native-zlib_'+unit+'.o'))
        print(compile_one(('native-inflate_host',ROOT/'vita_game/inflate_host.c')),flush=True)
        objects.append(OUT/'native-inflate_host.o')
    if os.environ.get('SHO_A1_NATIVE')=='1':   # Fable: Codex A1 animation tree
        print(compile_one(('native-animation_a1',ROOT/'vita_game/animation_a1.c')),flush=True)
        objects.append(OUT/'native-animation_a1.o')
        if os.environ.get('SHO_ANIM_VITA','1')!='0':   # Fable s2: Vita animation subsystem
            print(compile_one(('native-anim_vita',ROOT/'vita_game/anim_vita.c')),flush=True)
            objects.append(OUT/'native-anim_vita.o')
    if os.environ.get('SHO_NATIVE_MODEL_GEOMETRY')=='1':
        for unit in ('model_geometry_native','static_model_native'):
            print(compile_one(('native-'+unit,ROOT/'vita_game'/(unit+'.c'))),flush=True)
            objects.append(OUT/('native-'+unit+'.o'))
    if os.environ.get('SHO_MODEL_COST_PROFILE')=='1':
        print(compile_one(('native-model_cost_profile',ROOT/'vita_game/model_cost_profile.c')),flush=True)
        objects.append(OUT/'native-model_cost_profile.o')
    if GUEST_COST_PROFILE:
        print(compile_one(('native-guest_cost_profile',ROOT/'vita_game/guest_cost_profile.c')),flush=True)
        objects.append(OUT/'native-guest_cost_profile.o')
    if NATIVE_SAVEDATA:
        for unit in ('save_dialog_controller','save_dialog_vita','save_dialog_scene_guard','savegame_native','menu_movie_native'):
            print(compile_one(('native-'+unit,ROOT/'vita_game'/(unit+'.c'))),flush=True)
            objects.append(OUT/('native-'+unit+'.o'))
    if os.environ.get('SHO_LOCATION_TOUR')=='1':
        print(compile_one(('native-tour_diag',ROOT/'vita_game/tour_diag.c')),flush=True)
        objects.append(OUT/'native-tour_diag.o')
    if os.environ.get('SHO_DEBUG_MAP_ACTIVATION')=='1':
        print(compile_one(('native-debug_map_activation',ROOT/'vita_game/debug_map_activation.c')),flush=True)
        objects.append(OUT/'native-debug_map_activation.o')
    if os.environ.get('SHO_FOG_SCOPE')=='1':
        print(compile_one(('native-fog_scope',ROOT/'vita_game/fog_scope.c')),flush=True)
        objects.append(OUT/'native-fog_scope.o')
    if CALLBACK_PROFILE:
        print(compile_one(('native-callback_profile',ROOT/'vita_game/callback_profile.c')),flush=True)
        objects.append(OUT/'native-callback_profile.o')
    objects.append(OUT/'lighting-plan.o')
    print(compile_one(('lighting-plan',ROOT/'gpu/lighting_plan.c')),flush=True)
    linker=OUT/'app-vita.ld';base=(SDK/'arm-vita-eabi/lib/ldscripts/armvita.x').read_text()
    anchor='  . = DATA_SEGMENT_ALIGN (0x10000, 0x10000);'
    assert base.count(anchor)==1
    linker.write_text(base.replace(anchor,'  . += 0x800000; /* Full-game SCE relocation metadata reserve. */\n'+anchor))
    libs=['pthread','SceGxm_stub','SceDisplay_stub','SceCtrl_stub','ScePower_stub','SceLibKernel_stub',
          'SceIofilemgr_stub','SceKernelModulemgr_stub','SceKernelThreadMgr_stub','SceSysmem_stub',
          'SceProcessmgr_stub','SceAudio_stub','SceJpeg_stub','SceShaccCg_stub_weak','SceAvPlayer_stub','SceVideodec_stub','SceSysmodule_stub','ScePgf_stub']   # vrw259: ScePgf (font_hle.c, the console's own PSP fonts)
    if NATIVE_SAVEDATA:libs+=['SceCommonDialog_stub','SceAppUtil_stub']
    elf=OUT/'sho_native.elf';velf=OUT/'sho_native.velf';eboot=OUT/'eboot.bin'
    # Claude 193: heap accounting diagnostic (heap_track.c), opt-in only.
    heap_wrap=[f'-Wl,--wrap={f}' for f in ('malloc','free','calloc','realloc','memalign','posix_memalign','aligned_alloc')] if os.environ.get('SHO_HEAPTRACK')=='1' else []
    if NATIVE_SAVEDATA:heap_wrap+=['-Wl,--wrap=sceDisplaySetFrameBuf','-Wl,--wrap=sceGxmInitialize','-Wl,--wrap=sceGxmBeginScene','-Wl,--wrap=sceGxmEndScene']
    stdio_wrap=[f'-Wl,--wrap={f}' for f in ('fprintf','vfprintf','printf','vprintf','fputs','fputc','putc','putchar','puts','fwrite','fflush')] if SAFE_STDIO else []
    run('arm-vita-eabi-gcc',*objects,*heap_wrap,*stdio_wrap,'-Wl,--gc-sections','-Wl,--undefined=sceUserMainThreadStackSize',
        '-Wl,--undefined=pthread_cancel','-Wl,--undefined=pthread_once','-Wl,-q','-Wl,-T,'+str(linker),
        '-Wl,-Map,'+str(OUT/'sho_native.map'),'-o',elf,*['-l'+x for x in libs],'-lm')
    from audit_run01 import audit_binary
    binary_audit=audit_binary(elf,OUT/f'tls-link-audit-{RELEASE}')
    if binary_audit['unresolved_weak_thread_symbols'] or not all(binary_audit[x] for x in [
        'gthread_proxy_matches_pthread_cancel','emutls_once_calls_pthread_once',
        'scheduler_calls_emutls','pthread_startup_constructor_present']):
        raise RuntimeError('Thread support link audit failed: '+str(binary_audit))
    (OUT/f'tls-link-audit-{RELEASE}/audit.json').write_text(json.dumps(binary_audit,indent=2),encoding='utf-8')
    stage('link + audit');run('vita-elf-create','-s',elf,velf);run('vita-make-fself',velf,eboot)   # unsafe: a safe eboot is refused ur0:data/libshacccg.suprx (rc 80010002) on a 3.60 player's console; vrw243 was unsafe too;stage('velf + fself')
    sfo=OUT/'param.sfo';run('vita-mksfoex','-s','TITLE_ID=SHONAT001','-s',f'APP_VER={VERSION}','Silent Hill Origins Native',sfo)
    # The small ZIP is for file replacement in an already installed app.
    # Do not offer it as a VPK that could replace/remove the installed assets.
    package=OUT/(f'SHO_Native_Code_Update_{RELEASE}.zip' if update_only else 'SHO_Native_Game.vpk')
    entries=[(eboot,'eboot.bin'),(sfo,'sce_sys/param.sfo'),*payload,*intro_payload]
    if NATIVE_INTRO:
        entries.extend((ROOT/'vita_game'/name,name) for name in ('native_world_v.cg','native_world_f.cg','native_fog_v.cg','native_fog_f.cg','native_intro_clear_v.cg','native_intro_clear_f.cg'))
    from packaged_shaders import replay_payload
    for shader,source in replay_payload(ROOT).items():
        verified=OUT/('packaged-'+shader)
        verified.write_bytes(source)
        entries.append((verified,shader))
    entries.append((ROOT/'vita_game/live_copy_f.cg','live_copy_f.cg'))
    entries.append((ROOT/'vita_game/model_v.cg','model_v.cg'))
    entries.append((ROOT/'vita_game/skin_v109.cg','skin_v109.cg'))
    entries.extend((ROOT/'vita_game'/name,name) for name in ('resident_v93.cg','resident_f93.cg','resident_f300a.cg','resident_f300b.cg','replay_f301a.cg','replay_f301b.cg','sprite_v79.cg'))
    # Claude 248: every light-configured vertex shader must define the VL_* macros it uses.
    for vl_name in ('model_v.cg','skin_v109.cg','resident_v93.cg'):
        vl_text=(ROOT/'vita_game'/vl_name).read_text(encoding='utf8')
        if 'VL_ON' in vl_text and '#define VL_ON geLight[4].w' not in vl_text:
            raise RuntimeError(vl_name+': VL_* macros used but not defined')
    entries.append((ROOT/'vita_game/diagnostic202_f.cg','diagnostic202_f.cg'))
    entries.append((ROOT/'vita_game/diagnostic203_f.cg','diagnostic203_f.cg'))
    # vrw265: intro_world93.bin (IntroRoad vertex arrays from the game archive) is no longer packed: no game data
    # in the code update; the runtime no longer reads it (resident93.inc).
    # vrw265: the real LiveArea art (livearea_art/, as installed by hand into ur0:appmeta) instead of the SDK's
    # hello_world placeholders, so a package install shows it; template.xml names bg0.png.
    ui=ROOT/'livearea_art/sce_sys'
    # builder: the art from the separate archive livearea_art.zip (unpacked by sho_builder.py), file by file over
    # the placeholders in livearea_art/; without it the placeholders
    art=Path(os.environ['SHO_LIVEAREA_ART']) if os.environ.get('SHO_LIVEAREA_ART') else None
    for a in ['icon0.png','pic0.png','livearea/contents/template.xml','livearea/contents/bg0.png','livearea/contents/startup.png']:entries.append(((art/a if art and (art/a).is_file() else ui/a),'sce_sys/'+a))
    # An explicit code-only baseline preserves unchanged shader bytes/cache
    # keys across worktrees with different Git newline settings. Assert their
    # content is unchanged before taking payload bytes from that archive.
    shader_payload_base=None
    if os.environ.get('SHO_BUILDER')=='1':
        # the player's builder: the shader bytes of the device-checked release, kept with our sources (builder/release_shaders)
        for i,(path,name) in enumerate(entries):
            kept=ROOT/'builder/release_shaders'/name
            if name.endswith('.cg') and kept.is_file():entries[i]=(kept,name)
    if os.environ.get('SHO_SHADER_PAYLOAD_BASE'):
        if not update_only:raise ValueError('Shader payload baseline requires --update-only')
        shader_archive=Path(os.environ['SHO_SHADER_PAYLOAD_BASE']).resolve()
        with zipfile.ZipFile(shader_archive) as baseline_shaders:
            for i,(path,name) in enumerate(entries):
                if not name.endswith('.cg'):continue
                original=baseline_shaders.read(name);current=path.read_bytes()
                if original.replace(b'\r\n',b'\n')!=current.replace(b'\r\n',b'\n'):
                    raise ValueError('Shader content differs from explicit payload baseline: '+name)
                preserved=OUT/'shader-payload'/name;preserved.parent.mkdir(parents=True,exist_ok=True)
                preserved.write_bytes(original);entries[i]=(preserved,name)
        with shader_archive.open('rb') as f:shader_digest=hashlib.file_digest(f,'sha256').hexdigest()
        shader_payload_base={'path':str(shader_archive),'sha256':shader_digest,'content_checked_ignoring_only_CRLF':True}
    with zipfile.ZipFile(package,'w',zipfile.ZIP_DEFLATED,compresslevel=1,allowZip64=True) as z:
        for i,(path,name) in enumerate(entries):
            if i%10==0:print('Package',i,'/',len(entries),name,flush=True)
            package_write(z,path,name)
    digest=hashlib.file_digest(package.open('rb'),'sha256').hexdigest()
    inputs=[*(ROOT/'vita_game').glob('*.c'),*(ROOT/'vita_game').glob('*.h'),*(ROOT/'vita_game').glob('*.py'),
            *(OUT/'generated').glob('*.c'),*(OUT/'generated').glob('*.h'),*(OUT/'generated').glob('*.inc'),
            *(ROOT/'vita_game').glob('*.inc'),*(ROOT/'vita_game').glob('*.cg'),ROOT/'vita_gxm/replay_v.cg',ROOT/'vita_gxm/replay_f.cg',
            *(ROOT/'vita_game/bench').glob('*.h')]
    if os.environ.get('SHO_DEBUG_STORY_DEFAULTS')=='1':
        inputs += [Path(os.environ.get('SHO_DEBUG_ZONES',str(ROOT/'gpu')))/'debug_story_defaults.inc',ROOT/'debug_story_catalog.py',ROOT/'extract_debug_zones.py']
    manifest_path=OUT/(f'code-update-{RELEASE}-manifest.json' if update_only else 'build-manifest.json')
    manifest_path.write_text(json.dumps({'package':str(package),'code_update_only':update_only,'sha256':digest,'bytes':package.stat().st_size,
        'shader_payload_base':shader_payload_base,
        'sources':{(str(p.relative_to(ROOT)) if p.is_relative_to(ROOT) else 'OUT/'+str(p.relative_to(OUT)) if p.is_relative_to(OUT) else str(p)):hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(inputs)},
        'configuration':{'baseline_p278':BASELINE_P278,'render_scale':1 if os.environ.get('SHO_SCALE1')=='1' else 2,'clock_requested':{'arm':444,'gpu':222,'bus':222,'xbar':166},'title_id':'SHONAT001','token_host_wait':TOKEN_HOST_WAIT,'guest_preempt':GUEST_PREEMPT,'sas_guest_wait':os.environ.get('SHO_SAS_GUEST_WAIT')=='1',
         'native_particle_field':os.environ.get('SHO_A2_NATIVE_FIELD')=='1' or os.environ.get('SHO_A2_NATIVE')=='1',
         'native_lit_particles':os.environ.get('SHO_NATIVE_LIT_PARTICLES')=='1',
         'native_particle_field_shared_wrapper':os.environ.get('SHO_NATIVE_PARTICLE_FIELD')=='1',
         'particles_native_ab':os.environ.get('SHO_PARTICLES_NATIVE_AB')=='1',
         'game_native':os.environ.get('SHO_GAME_NATIVE')=='1','game_native_ab':os.environ.get('SHO_GAME_NATIVE_AB')=='1',
         'callback_profile':CALLBACK_PROFILE,
         'native_rw_ram_reads':os.environ.get('SHO_NATIVE_RW_RAM_READS')=='1',
         'rw_ram_reads_ab':os.environ.get('SHO_RW_RAM_READS_AB')=='1',
         'native_frame_matrices':os.environ.get('SHO_NATIVE_FRAME_MATRICES')=='1',
         'native_model_geometry':os.environ.get('SHO_NATIVE_MODEL_GEOMETRY')=='1',
         'model_cost_profile':os.environ.get('SHO_MODEL_COST_PROFILE')=='1',
         'guest_cost_profile':GUEST_COST_PROFILE,
         'native_savedata':NATIVE_SAVEDATA,
         'debug_story_defaults':os.environ.get('SHO_DEBUG_STORY_DEFAULTS')=='1',
         'bench_stand':os.environ.get('SHO_BENCH')=='1','bench_rec':BENCH_REC,
         'startup_native_trace':os.environ.get('SHO_STARTUP_NATIVE_TRACE')=='1',
         'field_pair':os.environ.get('SHO_NATIVE_FIELD_PAIR')=='1','ge_matrix_uploads':os.environ.get('SHO_GE_MATRIX_UPLOADS')=='1',
         'native_a2_controllers':os.environ.get('SHO_A2_NATIVE')=='1',
         'safe_stdio':SAFE_STDIO,
         'fn82':os.environ.get('SHO_FN82')=='1','fn82_full':os.environ.get('SHO_FN82_FULL')=='1',
         'fn82_set':os.environ.get('SHO_FN82_SET','default'),'fn82_ab':os.environ.get('SHO_FN82_AB')=='1',
         'native_gpu_blit':os.environ.get('SHO_NGX_GPU_BLIT')=='1',
         'native_cpu_bypass':os.environ.get('SHO_NGX_CPU_BYPASS')=='1',
         'native_fog_solid':os.environ.get('SHO_NGX_FOG_SOLID')!='0',
         'native_fog_restored':os.environ.get('SHO_NGX_RESTORE_FOG')=='1',
         'native_debug_fast':os.environ.get('SHO_NGX_DEBUG_FAST')=='1','native_render_scale':int(os.environ.get('SHO_NGX_NATIVE_SCALE','1')) if os.environ.get('SHO_NGX_DEBUG_FAST')=='1' else (1 if os.environ.get('SHO_SCALE1')=='1' else 2),
         'native_scheduler_ready_threshold_us':50000,'native_scheduler_cooperative_budget_us':2000,
         'heap_bytes':128*1024*1024,'native_stack_max_bytes':2*1024*1024,'texture_cache_budget_bytes':32*1024*1024,'metadata_reserve_bytes':8*1024*1024,'device_test':'pending'},
        'files':[{ 'path':n,'bytes':p.stat().st_size} for p,n in entries]},indent=2))
    RECORD['package']=_ph(package);RECORD['entries']=[[_ph(p),n] for p,n in entries]
    (OUT/'build_record.json').write_text(json.dumps(RECORD,indent=1),encoding='utf-8')   # builder: see _ph
    stage('package');print('BUILT',package,package.stat().st_size,digest,flush=True)
