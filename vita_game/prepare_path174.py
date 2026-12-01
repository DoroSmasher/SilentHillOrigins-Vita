"""Claude 174 (diagnostic): which draw path every transformed PRIM takes.

GE draw_prim_transformed ends in one of: weighted109 GPU skin, resident93
static strip, GPU model path (or its offscreen58 skip), or the CPU vertex
loop; the model path can re-enter it for the CPU retry. Each outer PRIM is
reported with its path, primitive type, vertex type, screen-space flag,
lighting and wall time (claude174_path_note in renderer.c, shared by the
front GE and the CPU1 private executor). Behaviour is unchanged."""


def rep(source, old, new):
    assert source.count(old) == 1, old[:70]
    return source.replace(old, new)


def prepare(source):
    source = rep(source, '#include "ge_vertex108.inc"\n',
                 '#include "ge_vertex108.inc"\nstatic int sho_path174,sho_screen174;\n'
                 'extern void claude174_path_note(int,unsigned,unsigned,unsigned,int,int,uint64_t) __attribute__((weak));\n')
    source = rep(source, '    const int any_light = g_tl.lighting && any_light_enabled();\n',
                 '    const int any_light = g_tl.lighting && any_light_enabled();\n    sho_screen174=screen_space;\n')
    source = rep(source, 'sho_admission111[9][0]++;sho_admission111[9][1]+=count;return;',
                 'sho_admission111[9][0]++;sho_admission111[9][1]+=count;sho_path174=1;return;')
    source = rep(source, 'if(sho_ge_try_resident93(type,count,g_ge.vaddr,&native_xs,native_uv))return;',
                 'if(sho_ge_try_resident93(type,count,g_ge.vaddr,&native_xs,native_uv)){sho_path174=2;return;}')
    source = rep(source, '        if (!blended && sho_prim_offscreen58(count, stride, pos_off)) return;',
                 '        sho_path174=3;\n        if (!blended && sho_prim_offscreen58(count, stride, pos_off)) {sho_path174=4;return;}')
    source = rep(source, '        draw_prim_transformed(type,kept,co,po,to,no,stride);\n',
                 '        {const uint64_t t174=psp_os_mono_ns();const int outer174=sho_path174;sho_path174=0;\n'
                 '        draw_prim_transformed(type,kept,co,po,to,no,stride);\n'
                 '        if(claude174_path_note)claude174_path_note(16|sho_path174,type,g_ge.vtype,kept,sho_screen174,g_tl.lighting,psp_os_mono_ns()-t174);sho_path174=outer174;}\n')
    source = rep(source, '        draw_prim_transformed(type, count, col_off, pos_off, tex_off, norm_off, stride);\n        return;',
                 '        {const uint64_t t174=psp_os_mono_ns();sho_path174=0;sho_screen174=0;\n'
                 '        draw_prim_transformed(type, count, col_off, pos_off, tex_off, norm_off, stride);\n'
                 '        if(claude174_path_note)claude174_path_note(sho_path174,type,g_ge.vtype,count,sho_screen174,g_tl.lighting,psp_os_mono_ns()-t174);}\n        return;')
    return sprite175(source)


def sprite175(source):
    """Claude 175: native fast path for transformed SPRITES (ge_sprite175.inc).
    Claude 79: the GPU sprite path is tried first (ge_sprite79.inc, PATH174 path 6)."""
    source = rep(source, 'static void draw_prim_transformed(uint32_t type, uint32_t count,\n',
                 '#include "ge_sprite175.inc"\n#include "ge_sprite79.inc"\nstatic void draw_prim_transformed(uint32_t type, uint32_t count,\n')
    source = rep(source, '    ge_sp wsp[4][4];\n    if(sho_model_cpu_retry && sho_early_src43)memcpy(wsp,sho_early_wsp43,sizeof wsp);\n',
                 '    if(type==PSP_PRIM_SPRITES&&sho_sprite79_ge(count,col_off,pos_off,tex_off,stride,screen_space)){sho_path174=6;return;}\n'
                 '    if(type==PSP_PRIM_SPRITES&&sho_sprite175(be,count,col_off,pos_off,tex_off,stride,screen_space)){sho_path174=5;return;}\n'
                 '    ge_sp wsp[4][4];\n    if(sho_model_cpu_retry && sho_early_src43)memcpy(wsp,sho_early_wsp43,sizeof wsp);\n')
    return source
