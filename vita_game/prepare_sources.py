"""Isolated adapters reuse verified desktop game commands and ELF loader."""
from pathlib import Path
import os
def debug_data(zones,gen):
    """builder (2026-11-25): the debug menu's tables from the player's image (zones, their flags, the story keys) as
    their own unit, debug_data.c, built on the player's PC; the menu's code (native-debug) sees only
    debug_data_type.h and ships prebuilt."""
    import re
    text='#include "debug_data_type.h"\n'
    z=(zones/'debug_zones.inc').read_text(encoding='utf-8')
    assert z.count('static const debug_flag debug_flags[] =')==1 and z.count('static const debug_zone debug_zones[] =')==1
    z=z.replace('static const debug_flag debug_flags[] =','const debug_flag debug_flags[] =').replace('static const debug_zone debug_zones[] =','const debug_zone debug_zones[] =')
    z=re.sub(r'^#define DEBUG_ZONE_COUNT .*$','',z,flags=re.M)
    text+=z+'const unsigned sho_debug_zone_count=sizeof debug_zones/sizeof *debug_zones;\n'
    s=zones/'debug_story_defaults.inc'
    if s.is_file():
        s=s.read_text(encoding='utf-8')
        assert s.count('static const char *const debug_story_keys[] =')==1
        s=re.sub(r'^#define DEBUG_STORY_KEY_COUNT .*$','',s.replace('static const char *const debug_story_keys[] =','const char *const debug_story_keys[] ='),flags=re.M)
        text+=s+'const unsigned sho_debug_story_key_count=sizeof debug_story_keys/sizeof *debug_story_keys;\n'
    else:text+='const char *const debug_story_keys[1];\nconst unsigned sho_debug_story_key_count=0;\n'
    path=gen/'debug_data.c'
    if not path.exists() or path.read_text(encoding='utf-8')!=text:path.write_text(text,encoding='utf-8')
def prepare_debug(root,out):
    """Debug menu and automatic run sources; cheap, also run by update-only builds."""
    gen=out/'generated';gen.mkdir(exist_ok=True)
    zones=Path(os.environ.get('SHO_DEBUG_ZONES',str(root/'gpu')))   # extract_debug_zones.py's tables (builder: --out in the work folder)
    debug_data(zones,gen)
    desktop=(root/'debug_host.c').read_text()
    wrapper=desktop[desktop.index('int origins_debug_uncapped('):desktop.index('static void queue(')]
    body=desktop[desktop.index('static void debug_frame_entry('):]
    body=body.replace('GetTickCount64()','(sceKernelGetProcessTimeWide()/1000)')
    body=body.replace('origins_desktop_request_capture();','fprintf(stderr,"DEBUG capture checkpoint\\n");')
    body=body.replace('atomic_store(&uncapped,!(limit && atoi(limit)));','atomic_store(&uncapped,0); (void)limit;')
    body=body.replace('F1=menu F2=limit F8=capture','L+R+Select=menu')
    header='''#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psprecomp/hle.h>
#include <psprecomp/dispatch.h>
#include <psp2/kernel/processmgr.h>
#include "debug_data_type.h"
static _Atomic int uncapped,pending,preset_mode=1,result,busy;
static uint32_t arena;static uint64_t ready_after;static int running_command;
extern int origins_movie_active(void),origins_movie_finished_index(void);
void origins_debug_frame(void);
'''
    if os.environ.get('SHO_DEBUG_STORY_DEFAULTS') == '1':
        from prepare_debug_story import HELPER, prepare as story_defaults
        if not (zones/'debug_story_defaults.inc').is_file():
            raise ValueError('Generate local retail metadata with extract_debug_zones.py first')
        assert HELPER.count('#include "debug_story_defaults.inc"\n')==1
        header += HELPER.replace('#include "debug_story_defaults.inc"\n','')   # the keys: debug_data.c
        body = story_defaults(body)
    if os.environ.get('SHO_DEBUG_MAP_ACTIVATION') == '1':
        if os.environ.get('SHO_DEBUG_STORY_DEFAULTS') != '1':
            raise ValueError('Debug map activation requires debug reset story defaults')
        from prepare_debug_map_activation import debug as map_activation_debug
        body=map_activation_debug(body)
    (gen/'debug-port.inc').write_text(header+wrapper+body)
    # Shared automatic location run (included by the debug body).
    run_source=(root/'auto_run.inc').read_text()
    if os.environ.get('SHO_LOCATION_TOUR')=='1':
        from prepare_location_tour import autorun as tour_autorun
        run_source=tour_autorun(run_source)
    if os.environ.get('SHO_OVERLAY_NATIVE')=='1':
        from prepare_overlay_native import autorun as overlay_autorun
        run_source=overlay_autorun(run_source)
    if os.environ.get('SHO_RUN_MANUAL_RESUME')=='1':
        # Manual reproduction must not trigger a saved automatic teleport as
        # soon as gameplay is entered. Keep the progress file intact.
        assert run_source.count(' run_resume_check();')==1
        run_source=run_source.replace(' run_resume_check();',' /* Saved tour progress is retained; start explicitly from the debug menu. */')
    (gen/'auto_run.inc').write_text(run_source)

def prepare(root,out):
    gen=out/'generated';gen.mkdir(exist_ok=True)
    prepare_debug(root,out)
    host=(root/'host_probe.c').read_text()
    loader=host[host.index('static uint32_t u32('):host.index('static void halt_firmware(')]
    (gen/'loader.inc').write_text(loader)
    # 00.25/26 contain diagnostics and rejected light-field candidates. Full
    # game builds deliberately consume the last successful working pipeline.
    import hashlib
    verified=root/'bringup/vita-gxm/releases/00.24/sources/vita_gxm/main.c'
    if not verified.is_file():verified=root/'builder/release_sources/vita_gxm_main_0024.c'   # the same file, kept with our sources
    assert hashlib.sha256(verified.read_bytes()).hexdigest()=='9a0554a6cf1b2b5aa25b58d9fa66e9fe1c5927f5842ea9deb14524ea239015ce'
    core=verified.read_text(encoding='utf8').replace('#define ROOT "ux0:data/sho_gxm"','#define ROOT "ux0:data/sho_native"').replace('_newlib_heap_size_user=64*1024*1024','_newlib_heap_size_user=128*1024*1024')
    core=core.replace('"SHO GXM TEST"','"SHO NATIVE GAME"').replace('"GXM TEST ERROR"','"SHO NATIVE ERROR"').replace('SEE UX0 DATA SHO GXM BOOT LOG','SEE UX0 DATA SHO NATIVE BOOT LOG')
    (gen/'gxm_core.inc').write_text(core)
if __name__=='__main__':
    root=Path(__file__).resolve().parents[1];prepare(root,root/'bringup/vita-game')
