"""Build W215 in an owned scratch directory; reuse RAW205 game objects.

Only the runtime, the sprite producer batch and host adapters are compiled.
The reference tree and every Vita source/artefact stay untouched.
"""
from pathlib import Path
import argparse, concurrent.futures, hashlib, json, os, shutil, subprocess

ROOT=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser()
parser.add_argument('--reference-scratch',type=Path,required=True)
args=parser.parse_args()
REF=args.reference_scratch
SRC=ROOT.parent/'psprecomp-sifayne-origins'
OUT=ROOT/'bringup/vita-game/vertex-write-watch'
OUT.mkdir(parents=True,exist_ok=True)
RUNTIME=OUT/'runtime'
shutil.copytree(REF/'rt205/repo',RUNTIME,dirs_exist_ok=True)
ZIG=ROOT.parent/'silent-hill-origins-2x/native-port/psprecomp-check/tools/zig-x86_64-windows-0.15.2/zig.exe'
SDL=SRC/'tools/sdl2/SDL2-2.32.10'
ENV=os.environ.copy()
ENV['ZIG_GLOBAL_CACHE_DIR']=str(ROOT/'bringup/vita-game/zig-cache')
ENV['ZIG_LOCAL_CACHE_DIR']=str(OUT/'zig-local')

def patch(path,old,new):
    s=path.read_text(encoding='utf8',errors='surrogateescape')
    assert s.count(old)==1,(str(path),old[:80],s.count(old))
    path.write_text(s.replace(old,new),encoding='utf8',errors='surrogateescape')

def body(s,anchor):
    a=s.index(anchor);b=s.index('{',a);depth=1;end=b+1
    while depth:
        depth+=(s[end]=='{')-(s[end]=='}');end+=1
    return s[a:end]

mem=RUNTIME/'src/mem.c'
patch(mem,'void psp_mem_mark_write(uint32_t addr, uint32_t size) {',
      'void psp_mem_mark_write(uint32_t addr, uint32_t size) {\n    sho_vertex_watch_write(addr,size);')
# Force an observer even when a renderer unregisters its callback. Existing
# renderer callbacks remain intact. Legacy RAW205 generated batches use
# psp_write APIs, but this also keeps observer-aware inline paths disabled.
patch(mem,'    g_write_observer = observer;',
      '    g_write_observer = observer ? observer : sho_vertex_watch_write;')
hle=RUNTIME/'src/hle/hle.c'
patch(hle,'            g_fn[i]();',
      '            const char *watch_previous=sho_vertex_watch_hle(g_entry[i].name);\n            g_fn[i]();\n            sho_vertex_watch_hle(watch_previous);')
ge=RUNTIME/'src/hle/ge.c'
anchor='            raw205_prim(type, count);'
replacement='''            raw205_prim(type, count);
            if(count){
                int co,po,to,no;int vs=vertex_layout(g_ge.vtype,&co,&po,&to,&no);
                unsigned vertices=count,index_size=(g_ge.vtype>>11)&3u;
                if(index_size&&index_size<=2){
                    const uint8_t *ix=psp_mem_read_ptr(g_ge.iaddr,count*index_size);unsigned hi=0;
                    if(!ix){fprintf(stderr,"W215 INDEX_CAPTURE_FAILURE\\n");exit(43);}
                    for(unsigned k=0;k<count;k++){unsigned n=index_size==1?ix[k]:(unsigned)ix[k*2]|(unsigned)ix[k*2+1]<<8;if(n>hi)hi=n;}
                    vertices=hi+1;
                }
                if(vs>0&&index_size<=2)sho_vertex_watch_capture(g_ge.vaddr,vertices*(unsigned)vs,type,(unsigned)vs);
            }'''
patch(ge,anchor,replacement)

# The producer in this executable is 0886432C. The requested 0886CFAC is
# absent from these generated functions. Hook the actual sprite121 body.
generated=SRC/'bringup/generated/batch-009.c'
s=generated.read_text(encoding='utf8')
old=body(s,'static void psp_body_0886432C(')
call='psp_func_08982E6C();'
assert old.count(call)==2
new=old.replace(call,'sho_vertex_watch_mark(r_t0,r_a2*20u); '+call)
s=s.replace(old,new)
entry='void psp_func_0886432C(void) { psp_body_0886432C(0x0886432Cu); }'
assert s.count(entry)==1
s=s.replace(entry,'void psp_func_0886432C(void) { sho_vertex_watch_begin();psp_body_0886432C(0x0886432Cu);sho_vertex_watch_end(); }')
(OUT/'batch-009.c').write_text(s,encoding='utf8')
capture=body((ROOT/'vita_game/ge_capture161.inc').read_text(encoding='utf8'),'static int capture_span161(')
(OUT/'watch_capture_actual.inc').write_text(capture,encoding='utf8')
debug=REF/'debug_host_sweep.c'
shutil.copy2(debug,OUT/'debug_host.c')
patch(OUT/'debug_host.c','void run_platform_point_report(const char *tag){psp_raw205_point(tag);}',
      'void run_platform_point_report(const char *tag){psp_raw205_point(tag);sho_vertex_watch_point(tag);}')
run_dir=(OUT/'run').as_posix();(OUT/'run').mkdir(exist_ok=True)
patch(OUT/'debug_host.c','CreateDirectoryA("bringup/run",NULL);return "bringup/run";',
      'return '+json.dumps(run_dir)+';')
patch(OUT/'debug_host.c',' auto_run_frame(object(manager,200)&&object(flow,340)&&!origins_movie_active()&&psp_read32(flow+156)==0x1B&&!psp_read32(manager+24));',
      ' auto_run_frame(object(manager,200)&&object(flow,340)&&!origins_movie_active()&&psp_read32(flow+156)==0x1B&&!psp_read32(manager+24));\n if(run.phase==RUN_DONE){fprintf(stderr,"W215 SWEEP DONE\\n");exit(0);}')
auto=Path(os.environ['SHO_AUTO_RUN'])
shutil.copy2(auto,OUT/'auto_run.inc')
patch(OUT/'auto_run.inc','  int zone=run_point_zone(run.point);\n  run.load_us=',
      '  int zone=run_point_zone(run.point);\n  sho_vertex_watch_zone(zone,debug_zones[zone].zone,run.point);\n  run.load_us=')
shutil.copy2(SRC/'host_probe.c',OUT/'host.c')
patch(OUT/'host.c','psp_hle_init();origins_hle_register();register_missing_import_guards();',
      'psp_hle_init();origins_hle_register();register_missing_import_guards();psp_mem_set_write_observer(sho_vertex_watch_write);sho_vertex_watch_init();')

common=[str(ZIG),'cc','-std=gnu11','-O2','-fno-sanitize=undefined','-DPSPRECOMP_TRACE','-DHAVE_SDL2','-DHAVE_SHO_GPU','-DSDL_MAIN_HANDLED',
        '-DSHO_RENDER_SCALE=1','-DSHO_DEBUG_HOST','-I'+str(RUNTIME/'include'),'-I'+str(SRC/'gpu'),'-I'+str(SDL/'include'),
        '-I'+str(SRC/'bringup/generated'),'-I'+str(SRC),'-I'+str(ROOT/'vita_game'),'-I'+str(OUT)]
watch=ROOT/'vita_game/vertex_write_watch.c'
units=sorted((RUNTIME/'src').glob('*.c'))+sorted((RUNTIME/'src/hle').glob('*.c'))
units += [OUT/'batch-009.c',OUT/'host.c',OUT/'debug_host.c',watch]
units += [SRC/n for n in ['font_hle.c','movie_hle.c','audio_hle.c','origins_hle.c','bringup/generated/sho_imports.c','gpu/surface_pool.c','gpu/lighting_plan.c','camera_probe.c']]
units += [SRC/f'gpu/{n}.c' for n in ['render_gl','bridge','desktop']]

def compile_unit(item):
    i,source=item;obj=OUT/f'unit-{i}.o';log=OUT/f'unit-{i}.log'
    flags=[] if source==watch else ['-include',str(ROOT/'vita_game/vertex_write_watch.h')]
    command=[*common,*flags,'-c',str(source),'-o',str(obj)]
    signature=hashlib.sha256(source.read_bytes()+repr(command).encode()+(ROOT/'vita_game/vertex_write_watch.h').read_bytes()).hexdigest()
    stamp=obj.with_suffix('.sha256')
    if obj.exists() and stamp.exists() and stamp.read_text()==signature:return obj
    r=subprocess.run(command,cwd=SRC,env=ENV,capture_output=True)
    log.write_bytes(r.stdout+r.stderr)
    if r.returncode:raise RuntimeError(str(source)+'\n'+log.read_text(errors='replace')[-3500:])
    stamp.write_text(signature);return obj

with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
    objects=list(pool.map(compile_unit,enumerate(units)))
objects += [REF/'sweep/batch-022.o' if p.name=='batch-022.o' else p for p in sorted((SRC/'bringup/fast').glob('batch-*.o')) if p.name!='batch-009.o']
assert len(list((SRC/'bringup/fast').glob('batch-*.o')))==38
exe=OUT/'vertex-write-watch.exe'
command=[*common,*map(str,objects),'-luser32','-lgdi32',str(SDL/'lib/x64/SDL2.lib'),'-o',str(exe)]
r=subprocess.run(command,cwd=SRC,env=ENV,capture_output=True);(OUT/'link.log').write_bytes(r.stdout+r.stderr)
if r.returncode:raise RuntimeError((OUT/'link.log').read_text(errors='replace')[-4000:])
shutil.copy2(SDL/'lib/x64/SDL2.dll',OUT/'SDL2.dll')
inputs=units+[Path(__file__),ROOT/'vita_game/vertex_write_watch.h',ROOT/'vita_game/prim_inputs161.h',ROOT/'vita_game/ge_capture161.inc',OUT/'watch_capture_actual.inc',SRC/'bringup/generated/sho_funcs.h',auto,generated,REF/'sweep/batch-022.o']+list((RUNTIME/'include').rglob('*.h'))+objects
(OUT/'build-receipt.json').write_text(json.dumps({'reference_scratch':str(REF),'reused_game_batches':37,'producer':'0886432C','requested_address_absent':'0886CFAC','sources':{str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs},'executable':str(exe),'sha256':hashlib.sha256(exe.read_bytes()).hexdigest()},indent=2),encoding='utf8')
print(exe,flush=True)
