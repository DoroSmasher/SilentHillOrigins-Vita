"""Vita savedata storage sync; private utility/header copies, PC HLE unchanged."""
from pathlib import Path

def prepare_game(source):
    # Retain the original bodies/continuations. Public entry symbols become
    # named native boundaries; all ordinary narrow-string callers keep retail.
    for address,name in [('08916048','sho_original_narrow_text'),
                         ('088D817C','sho_original_save_crc'),
                         ('088F8390','sho_original_pack_save'),
                         ('08887F40','sho_original_movie_draw'),
                         ('08887778','sho_original_movie_pause'),
                         ('08887408','sho_original_movie_resume'),
                         ('08887BBC','sho_original_movie_sync')]:
        old='void psp_func_'+address+'(void) {'
        if old in source:
            assert source.count(old)==1
            source=source.replace(old,'void '+name+'(void) {')
    return source

def prepare_utility(source):
    old='fsync(fileno(f))';assert source.count(old)==2
    new='game_savedata_sync_storage()'
    result='#include "save_dialog_vita.h"\n'+source.replace(old,new)
    assert result.removeprefix('#include "save_dialog_vita.h"\n').replace(new,old)==source
    # A LOAD request may omit its SFO title. Recover the game's own TITLE
    # while reading slot metadata; keep SAVEDATA_TITLE as the location label.
    title_key='        const char *key=(const char *)b+k, *value=(const char *)b+d;'
    assert result.count(title_key)==1
    result=result.replace(title_key,title_key+'\n        if (!strcmp(key,"TITLE") && !sd_view.title[0])\n            snprintf(sd_view.title,sizeof sd_view.title,"%s",value);')
    # Once per actual save/load, not a hot per-frame profiler.
    begin='static void sd_execute_selection(void) {\n'
    assert result.count(begin)==1
    result=result.replace(begin,begin+'    uint64_t save_io_start=psp_os_mono_ns();\n')
    end='    sd_outcome(result,message);'
    assert result.count(end)==1
    return result.replace(end,'    fprintf(stderr,"SAVE_TIME storage_wall_us=%llu mode=%u result=%08X\\n",(unsigned long long)((psp_os_mono_ns()-save_io_start)/1000u),sd_view.mode,result);\n'+end)

def prepare_io(source):
    start=source.index('static void sd_sync_dir(const char *guest) {')
    stop=source.index('\nstatic void sd_sync_card(',start)
    original=source[start:stop]
    replacement='''static void sd_sync_dir(const char *guest) {
    (void)guest;
    if (game_savedata_sync_storage()) sd_io_error = 1;
}
'''
    result=source[:start]+replacement+source[stop:]
    old='fsync(fileno(out))';assert result.count(old)==1
    result=result.replace(old,'game_savedata_sync_storage()')
    assert result.replace(replacement,original,1).replace('game_savedata_sync_storage()',old)==source
    return result

def write(root,out):
    gen=out/'generated';gen.mkdir(exist_ok=True)
    source=root/'repo/src/hle'
    utility=gen/'savedata-utility.c'
    utility.write_text(prepare_utility((source/'utility.c').read_text()),encoding='utf-8')
    (gen/'savedata_io.h').write_text(prepare_io((source/'savedata_io.h').read_text()),encoding='utf-8')
    return utility
