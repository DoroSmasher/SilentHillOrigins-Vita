"""Reproducible p278 + P229/P232 update; preserve the original p278 objects."""
from pathlib import Path
import hashlib,json,os,re,shutil,struct,subprocess,sys,zipfile

HERE=Path(__file__).resolve().parent
ROOT=HERE.parent
PROFILE_PATH=HERE/(sys.argv[sys.argv.index('--profile')+1] if '--profile' in sys.argv else 'baseline_p278.json')
PROFILE=json.loads(PROFILE_PATH.read_text())
# Historical baseline inputs may live in the other owner's worktree. They
# are read-only. The candidate output always belongs to this private root.
BASE=Path(PROFILE.get('baseline_inputs',str(ROOT/'bringup/vita-game'))).resolve()
OUT=(ROOT/'bringup/vita-game'/PROFILE['name']).resolve()
if not OUT.is_relative_to(ROOT/'bringup/vita-game'):
    raise ValueError('Candidate output must stay in this worktree')

def digest(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()

def audit():
    from validate import elf_symbols,validate_process_stack,sfo_fields
    release='02.20-'+PROFILE['name']
    manifest_path=OUT/f'code-update-{release}-manifest.json'
    manifest=json.loads(manifest_path.read_text())
    # The post-link audit may evolve without recompiling the game. Every
    # runtime/code-generator input must still match the build-time manifest.
    for name,sha in manifest['sources'].items():
        if name=='vita_game\\build_baseline.py':continue
        assert digest(ROOT/name)==sha,('Build input changed',name)
    config=manifest['configuration']
    assert config['baseline_p278'] and config['guest_preempt'] and config['sas_guest_wait']
    assert not config['token_host_wait'] and config['render_scale']==2
    elf=OUT/'sho_native.elf';image=elf.read_bytes();loads,symbols=elf_symbols(elf)
    # initialize() is an inlineable wrapper and may be garbage-collected.
    # The actual worker entry is address-taken and must remain linked.
    required=('psp_sched_probe_preempt','psp_sched_probe_pending','sas_mix_worker',
              'sas_async_barrier','sho_sprite121_defer','sho_defer208_on','sho_skin239_pool','sho_m278_runs')
    assert all(n in symbols for n in required),[n for n in required if n not in symbols]
    forbidden=('sho_ge_async_start','sho_cpu2_try_acquire','sho_cpu2_release')
    assert not any(n in symbols for n in forbidden),'P239 or CPU2 lease linked'
    assert ('BASELINE_PROFILE name='+PROFILE['name']+' base=p278 P229=1 P232=1 GE_async=0 CPU2_lease=0').encode() in image
    phoff=struct.unpack_from('<I',image,28)[0];phsize,phcount=struct.unpack_from('<HH',image,42)
    segments=[struct.unpack_from('<8I',image,phoff+i*phsize) for i in range(phcount)]
    def word(name):
        address=symbols[name]
        s=next(s for s in segments if s[0]==1 and s[2]<=address<s[2]+s[4])
        return struct.unpack_from('<I',image,s[1]+address-s[2])[0]
    values={n:word(n) for n in ('sho_sprite121_defer','sho_defer208_on')}
    assert all(v==1 for v in values.values()),values
    # P73: the skin pool is off by default (zero-initialised, .bss).
    assert not any(s[0]==1 and s[2]<=symbols['sho_skin239_pool']<s[2]+s[4] and symbols['sho_skin239_pool']<s[2]+s[4] and
                   struct.unpack_from('<I',image,s[1]+symbols['sho_skin239_pool']-s[2])[0] for s in segments if symbols['sho_skin239_pool']-s[2]<s[4])
    stack=validate_process_stack(OUT/'sho_native.velf',symbols['sceUserMainThreadStackSize'])
    registrations=(ROOT/'bringup/generated/batch-037.c').read_text()
    functions=set(re.findall(r'psp_register\(0x[0-9A-F]+u, (\w+)\)',registrations))
    labels=set(re.findall(r'psp_register_label\(0x[0-9A-F]+u, (\w+)\)',registrations))
    assert len(functions)>9000 and len(labels)>30000
    assert not (functions|labels)-symbols.keys(),'Missing guest entry or continuation'
    gen=OUT/'generated'
    game_units=list(gen.glob('lean-batch-*.c'))
    assert game_units and all('GUEST_PROBE(a);' in p.read_text() for p in game_units)
    sas_units=[p for p in gen.glob('*.c') if 'sas_mix_worker' in p.read_text(errors='replace')]
    assert sas_units,'P229 worker implementation missing'
    assert any('sho_skin238_loop' in p.read_text() for p in gen.glob('*guest134*.c'))
    assert any('m278_run' in p.read_text() for p in game_units)
    assert '#define SHO_F273_ENABLED' in (HERE/'f273.h').read_text()
    core,base_core=(gen/'gxm_core.inc').read_bytes(),(BASE/'generated/gxm_core.inc').read_bytes()
    # boot1: shipped-shader lookup and the deferred loading screen are added
    # lines, each marked BOOT1 (build.py); nothing else may differ.
    core=b'\n'.join(l for l in core.split(b'\n') if b'/* BOOT1 */' not in l)
    # Claude 300: the two lit A/B programs share resident_f93's precision option; nothing else.
    core=core.replace(b'||!strcmp(file,"resident_f300a.cg")||!strcmp(file,"resident_f300b.cg")',b'')
    # tour1b: MEMLEDGER role recording (one declaration line, one statement before the block record).
    core=b'\n'.join(l for l in core.split(b'\n') if b'block_role[1024];static void *block_ra[1024];   /* tentative; gpu_allocation_diagnostics.inc */' not in l)
    core=core.replace(b'block_role[nb]=gpu_allocation_role;block_ra[nb]=__builtin_return_address(0);',b'')
    if 'vita_game\\prepare_gpu_allocation.py' in PROFILE.get('allowed_source_changes',[]):
        # Claude 281: exactly one added CDRAM fallback line, nothing else.
        lines=core.split(b'\n');added=[l for l in lines if b'CDRAM_FALLBACK281' in l]
        # Claude 295: at most one added line, the 1x beam program defines.
        added295=[l for l in lines if b'#define SHO_BEAM_PASS %u' in l]
        assert len(added)==1 and len(added295)<=1 and b'\n'.join(l for l in lines if l not in added and l not in added295)==base_core
    else:assert core==base_core
    # A standalone resumption/scheduler fixture exercises the affected path.
    focused=BASE/'guest-preemption/scheduler-receipt.json'
    proof=(focused.parent/'scheduler-proof.log').read_text()
    assert 'PASS SAS native_wait_scheduler_and_recorded_mix mismatches=0' in proof
    fixture=json.loads(focused.read_text())
    # bright: the receipt names the d3-wt worktree, absent from the portable kit. A file found
    # (there, or beside the receipt) must still match; one found nowhere is listed as unverified.
    unverified=[]
    for name,sha in fixture['inputs'].items():
        local=next((p for p in (Path(name),focused.parent/Path(name).name) if p.exists()),None)
        if local is None:unverified.append(name);continue
        assert digest(local)==sha,name
    assert digest(focused.parent/'scheduler-test.exe')==fixture['exe_sha256']
    negative=(focused.parent/'stale-proof.log').read_text(errors='replace')
    assert 'caller_returned' in negative,'Missing negative control failure'
    guards=HERE/'tests/guest_preempt_arm_evidence.json'
    guard_receipt=json.loads(guards.read_text())
    assert len(guard_receipt['guarded_native_exports'])==13
    for v in guard_receipt['assembly'].values():
        assembly=Path(v['command'][v['command'].index('-o')+1])
        if not assembly.exists():assembly=focused.parent/'arm'/assembly.name
        assert digest(assembly)==v['assembly_sha256']
    package=OUT/f'SHO_Native_Code_Update_{release}.zip'
    assert digest(package)==manifest['sha256']
    with zipfile.ZipFile(BASE/'SHO_Native_Code_Update_02.20-p278.zip') as old,zipfile.ZipFile(package) as new:
        assert new.testzip() is None
        new300={'resident_f300a.cg','resident_f300b.cg','replay_f301a.cg','replay_f301b.cg'}   # Claude 300/301: the only new package entries
        # vrw265: no game data (intro_world93.bin gone) and the real LiveArea art (pic0, bg0 instead of bg.png)
        removed265={'intro_world93.bin','sce_sys/livearea/contents/bg.png'}
        added265={'sce_sys/pic0.png','sce_sys/livearea/contents/bg0.png'}
        assert set(old.namelist())-removed265==set(new.namelist())-new300-added265,(set(old.namelist())^set(new.namelist()))
        changed=[n for n in old.namelist() if n not in removed265 and old.read(n)!=new.read(n)]
        art265={'sce_sys/icon0.png','sce_sys/livearea/contents/template.xml','sce_sys/livearea/contents/startup.png'}
        assert 'eboot.bin' in changed and set(changed)-art265=={'eboot.bin'},changed
        assert new.read('eboot.bin')==(OUT/'eboot.bin').read_bytes()
        assert sfo_fields(new.read('sce_sys/param.sfo'))['APP_VER']=='02.20'
    sce=(OUT/'eboot.bin').read_bytes()
    assert sce[:4]==b'SCE\0','Missing SCE executable header'
    tls=json.loads((OUT/f'tls-link-audit-{release}/audit.json').read_text())
    assert not tls['unresolved_weak_thread_symbols']
    for key in ('gthread_proxy_matches_pthread_cancel','emutls_once_calls_pthread_once',
                'scheduler_calls_emutls','pthread_startup_constructor_present'):assert tls[key],key
    preserved=json.loads((OUT/'p278-inputs.json').read_text())
    for name,sha in preserved['preserved_artifacts'].items():assert digest(BASE/name)==sha
    receipt={'release':release,'base_commit':PROFILE['base_commit'],'configuration':config,
        'features':{'P229':True,'P232':True,'P239':False,'CPU2_lease':False,'P237':False,
                    'P244':False,'F273':False,'skin238_239':True,'palette277':True,
                    'morph278':True,'deferred208':True},
        'package':str(package),'package_sha256':digest(package),'eboot_sha256':digest(OUT/'eboot.bin'),
        'elf_sha256':digest(elf),'stack_bytes':stack,'linked_guest_functions':len(functions),
        'linked_continuations':len(labels),'P239_symbols_absent':True,'default_values':values,
        'changed_archive_entries':changed,'original_p278_artifacts_preserved':True,
        'focused_fixture_receipt_sha256':digest(focused),'focused_fixture_inputs_unverified':unverified,'guard_ARM_receipt_sha256':digest(guards),
        'profile_sha256':digest(PROFILE_PATH),'manifest_sha256':digest(manifest_path),
        'effective_profile_sha256':digest(OUT/'effective-profile.json'),
        'audit_tool_sha256':digest(Path(__file__)),
        'installed':False,'device_performance':'pending; no hardware speedup claimed'}
    (OUT/'baseline-audit.json').write_text(json.dumps(receipt,indent=2)+'\n')
    print(json.dumps(receipt,indent=2))

def main():
    archive=BASE/'SHO_Native_Code_Update_02.20-p278.zip'
    if digest(archive)!=PROFILE['base_package_sha256']:raise RuntimeError('Unexpected p278 archive')
    manifest=json.loads((BASE/'code-update-02.20-p278-manifest.json').read_text())
    allowed={'vita_game\\build.py','vita_game\\host.c','vita_game\\f273.h'}
    allowed.update(PROFILE.get('allowed_source_changes',[]))
    if PROFILE.get('source_baseline_commit'):
        # New private worktrees do not contain historical p278 generated
        # outputs. Verify their real source inputs against the requested
        # integrated source commit instead of accepting arbitrary drift.
        base=PROFILE['source_baseline_commit']
        subprocess.run(['git','merge-base','--is-ancestor',base,'HEAD'],cwd=ROOT,check=True)
        changed=subprocess.check_output(['git','diff','--name-only',base,'--',
            'vita_game','vita_gxm','gpu','repo','debug_host.c','extract_debug_zones.py','debug_story_catalog.py'],cwd=ROOT,text=True).splitlines()
        approved=set(PROFILE.get('candidate_source_changes',[]))|set(PROFILE.get('candidate_source_additions',[]))
        standalone_changes=[n for n in changed if n.startswith('vita_game/tests/')]
        drift=[n for n in changed if n not in approved and n not in standalone_changes]
        extra=subprocess.check_output(['git','ls-files','--others','--exclude-standard','--',
            'vita_game','vita_gxm','gpu','repo','debug_story_catalog.py'],cwd=ROOT,text=True).splitlines()
        # Standalone test fixtures are not inputs to the game compilation.
        standalone=[n for n in extra if n.startswith('vita_game/tests/')]
        extra=[n for n in extra if n not in standalone]
        drift += [n for n in extra if n not in approved]
        source_proof={'source_baseline_commit':base,'changed_source_files':changed,
            'new_source_files':extra,'standalone_untracked_fixtures_not_game_inputs':standalone,
            'standalone_fixture_changes_not_game_inputs':standalone_changes,
            'approved_candidate_files':sorted(approved),'unapproved_drift':drift}
        OUT.mkdir(exist_ok=True)
        (OUT/'source-baseline-audit.json').write_text(json.dumps(source_proof,indent=2)+'\n')
    else:
        drift=[n for n,sha in manifest['sources'].items() if n not in allowed and
               (not (ROOT/n).exists() or digest(ROOT/n)!=sha)]
    if drift:raise RuntimeError('Unexpected p278 input changes: '+repr(drift))
    OUT.mkdir(exist_ok=True)
    gen=OUT/'generated';gen.mkdir(exist_ok=True)
    # Seed only generated support inputs and the existing compile cache. The
    # compiler's normal source+flags hashes decide which objects can be reused.
    seed=BASE/PROFILE.get('cache_seed','.')
    for p in (seed/'generated').iterdir():
        if p.is_file() and p.suffix in ('.h','.inc'):
            target=gen/p.name
            if not target.exists():shutil.copyfile(p,target)
    for pattern in ('*.o','*.sha256','intro_world93.bin','intro-assets93.json'):
        for p in seed.glob(pattern):
            target=OUT/p.name
            if not target.exists():shutil.copyfile(p,target)
    for name in ('assets-manifest.json','eboot.bin','sho_native.elf','sho_native.velf','param.sfo','build-manifest.json'):
        if not (OUT/name).exists():shutil.copyfile(BASE/name,OUT/name)
    # The legacy updater reads the old VPK central directory for two shaders.
    # A read-only hard link avoids copying/repacking 3.5 GB of unchanged media.
    if not (OUT/'SHO_Native_Game.vpk').exists():os.link(BASE/'SHO_Native_Game.vpk',OUT/'SHO_Native_Game.vpk')
    frozen=OUT/'p278-inputs.json'
    if not frozen.exists():
        frozen.write_text(json.dumps({'base_package_sha256':PROFILE['base_package_sha256'],
            'preserved_artifacts':{n:digest(BASE/n) for n in ('eboot.bin','sho_native.elf','sho_native.velf','param.sfo')},
            'baseline_source_manifest':digest(BASE/'code-update-02.20-p278-manifest.json')},indent=2)+'\n')
    env={k:v for k,v in os.environ.items() if not k.startswith('SHO_')}
    env.update(PROFILE['environment']);env['SHO_BUILD_OUT']=str(OUT)
    (OUT/'effective-profile.json').write_text(json.dumps({**PROFILE,'output':str(OUT),
        'cleared_inherited_SHO_variables':True,'effective_environment':{k:v for k,v in env.items() if k.startswith('SHO_')}},indent=2)+'\n')
    command=[sys.executable,str(HERE/'build.py'),'--update-only']
    log=OUT/('build-'+PROFILE['name']+'.log')
    print('Building 02.20-'+PROFILE['name']+'; log: '+str(log),flush=True)
    with log.open('wb') as f:r=subprocess.run(command,cwd=ROOT,env=env,stdout=f,stderr=subprocess.STDOUT)
    if r.returncode:
        print(log.read_text(errors='replace')[-6500:]);raise SystemExit(r.returncode)
    for n,sha in json.loads(frozen.read_text())['preserved_artifacts'].items():
        if digest(BASE/n)!=sha:raise RuntimeError('Original p278 artifact changed: '+n)
    print(log.read_text(errors='replace')[-1800:])

if __name__=='__main__':
    if '--audit-only' in sys.argv:audit()
    else:main();audit()
