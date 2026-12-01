"""Private integration overlay; leave Claude's renderer/ngx source untouched.

REA 08880834: 08880008 builds the mask, then 08880230/08864ED4 draws
the separate particle phase into the reused surface. Bound replacement to
the actual call instead of carrying NF.seen until the next frame.
"""
from pathlib import Path

def game(source):
    old='sho_flash293_fog(r_a0, r_a2); psp_body_08880008(0x08880008u);'
    if old not in source:return source
    assert source.count(old)==1
    return 'extern void sho_fog_mask_end(void);\n'+source.replace(old,old+' sho_fog_mask_end();')

def executor(source):
    old='static void ngx_light_mark(const ngu_record *rec){\n'
    assert source.count(old)==1
    source=source.replace(old,old+'''    /* 08880008 has returned. Later particle/clear/copy records belong to
     * other uses of the same VRAM; do not replace them with a fog mask. */
    if(rec->vtype==SHO_FOG_MASK_END && !rec->vaddr){NF.seen=0;return;}
''')
    old='case SHO_FLASH293_FOG: ngx_vfog_mark(&l); break;'
    assert source.count(old)==1
    source=source.replace(old,'case SHO_FLASH293_FOG: NF.done=0; NF.main_ok=0; ngx_vfog_mark(&l); break;')
    return '#include "fog_scope.h"\n'+source

def renderer(root,out,source):
    gen=out/'generated';gen.mkdir(exist_ok=True)
    # Use the common source's own include context for every other dependency.
    ngx=gen/'fog-scope-ngx.inc';ngx.write_text(executor((root/'vita_game/ngx.inc').read_text()),encoding='utf8')
    old='#include "ngx.inc"';assert source.count(old)==1
    return source.replace(old,'#include "fog-scope-ngx.inc"')
