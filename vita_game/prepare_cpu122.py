"""Owned positional work on the ordinary CPU path; preserve ordered GE effects."""
from pathlib import Path
from prepare_geo120 import once, function

def prepare(s):
    ndc=function(s,'ndc_to_screen').replace('ndc_to_screen(', 'geo122_ndc(const geo122_state *s,').replace('g_tl.','s->')
    screen=function(s,'clip_to_screen').replace('clip_to_screen(', 'geo122_screen(const geo122_state *s, ge_sp_memo memos[6],')
    screen=screen.replace('ndc_to_screen(', 'geo122_ndc(s,').replace('g_tl.','s->')
    screen=once(screen,'    static ge_sp_memo mz[2], mx[2], my[2];','    ge_sp_memo *mz=memos,*mx=memos+2,*my=memos+4;')
    body=(Path(__file__).parent/'geo_cpu122.inc').read_text().replace('/* PURE_SCREEN_HELPERS */',ndc+'\n'+screen)
    s=once(s,'static void draw_prim_transformed(',body+'\nstatic void draw_prim_transformed(')
    # Start after the existing batch timer, so copy/dispatch/join cannot vanish
    # from VERTEX108_BATCH. g_mv_src/retry/morph/skinning remain original paths.
    s=once(s,'        const uint64_t sho_vertex_at=psp_os_mono_ns();',
           '        const uint64_t sho_vertex_at=psp_os_mono_ns();\n        const int cpu122=geo122_prepare(done,n,stride,pos_off,tex_off,wsp);')
    s=once(s,'                    if (!read_pos_model_at(vp, a, g_ge.vtype, pos_off, model)) {sho_v108_end(1);break;}',
           '                    if(cpu122)memcpy(model,geo122_results[decoded].model,sizeof model);\n                    else if (!read_pos_model_at(vp, a, g_ge.vtype, pos_off, model)) {sho_v108_end(1);break;}')
    s=once(s,'                mul_4x3(g_tl.world, model, world);\n                mul_4x3(g_tl.view,  world, eye);',
           '                if(cpu122)memcpy(eye,geo122_results[decoded].eye,sizeof eye);\n                else{mul_4x3(g_tl.world, model, world);mul_4x3(g_tl.view,world,eye);}')
    s=once(s,'            else ge_clip_sp(wsp, model, clip);',
           '            else if(cpu122){geo122_accept(&geo122_results[decoded],wsp);memcpy(clip,geo122_results[decoded].clip,sizeof clip);}\n            else ge_clip_sp(wsp, model, clip);')
    s=once(s,'            else read_uv_model_at(vp, a, g_ge.vtype, tex_off, o);',
           '            else if(cpu122){o->u=geo122_results[decoded].u;o->v=geo122_results[decoded].v;if(tex_off>=0&&VT_TEX(g_ge.vtype))note_uv(o->u,o->v);}\n            else read_uv_model_at(vp, a, g_ge.vtype, tex_off, o);')
    s=once(s,'            else if (clip[3] > 1e-6f) clip_to_screen(clip, &sx, &sy, &sz, &o->x, &o->y);',
           '            else if(cpu122&&clip[3]>1e-6f){const geo122_result *r=&geo122_results[decoded];sx=r->sx;sy=r->sy;sz=r->sz;o->x=r->x;o->y=r->y;}\n            else if (clip[3] > 1e-6f) clip_to_screen(clip, &sx, &sy, &sz, &o->x, &o->y);')
    return s
