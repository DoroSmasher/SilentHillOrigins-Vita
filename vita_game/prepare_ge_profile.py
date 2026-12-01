"""Coarse ARM wall timing: two clock reads per PRIM/vertex batch, not per vertex.

The existing optional x86 TSC profiler stays off and untouched. All returns
are preserved by wrapping draw_prim; CPU vertex decoding/transforms are timed
before clipping and native backend callbacks. This measures inclusive wall
time, including scheduling, not hardware CPU/GPU timestamps.
"""
from prepare_vertex108 import prepare as vertex108
from prepare_weighted109 import prepare as weighted109

def prepare(source, skin_cache=False, geometry_workers=True):
    anchor='static void ge_clip_sp(const ge_sp m[4][4], const float model[3], float clip[4]) {'
    assert source.count(anchor)==1
    source=source.replace(anchor,anchor.replace('ge_clip_sp(', 'sho_ge_clip_reference66('))
    anchor='/* 1/w as the GE has it.'
    assert source.count(anchor)==1
    source=source.replace(anchor,'#include "ge_clip66.inc"\n\n'+anchor)
    anchor='static inline double ge_trunc(double x) {'
    assert source.count(anchor)==1
    source=source.replace(anchor,anchor+'''
    if (fabs(x) < 2147483648.0) {
        const double r=(double)(int32_t)x;
        return r==0.0 ? copysign(0.0,x) : r;
    }''')
    anchor='static inline double ge_floor(double x) {'
    assert source.count(anchor)==1
    source=source.replace(anchor,anchor+'''
    if (fabs(x) < 2147483648.0 && x != 0.0) {
        const int32_t i=(int32_t)x;
        return (double)i-((double)i>x);
    }''')
    anchor='static inline double ge_sum(const ge_term *t, int n) {'
    assert source.count(anchor)==1
    source=source.replace(anchor,'static inline double sho_ge_sum_reference(const ge_term *t, int n) {')
    anchor='/* A vertex\'s texture coordinates, in units, through TEXSCALE'
    assert source.count(anchor)==1
    source=source.replace(anchor,'#include "ge_sum32.inc"\n\n'+anchor)
    # 00.30: bit-exact fast directional diffuse lighting (ge_light_fast.inc).
    anchor='enum { GE_VERTEX_BATCH = 256 };'
    assert source.count(anchor)==1
    source=source.replace(anchor,'#include "ge_light_fast.inc"\n\n'+anchor)
    anchor='                light_vertex(model, nm, &o->rgba, o);'
    assert source.count(anchor)==1
    source=source.replace(anchor,'                sho_light_vertex(model, nm, &o->rgba, o);')
    # Buffer only already-clipped triangles during emission, never across the
    # next vertex decode, state command, semantic callback or guest read.
    before='be->draw(PSP_PRIM_TRIANGLES, t, 3);'
    assert source.count(before)==2
    source=source.replace(before,'sho_ge_packets_triangle(&sho_packets,be->draw,t);')
    before='''            for (uint32_t i = 2; i < decoded; i += (uint32_t)step) {'''
    assert source.count(before)==1
    source=source.replace(before,'''            sho_ge_packets_begin(&sho_packets,be->draw);
'''+before)
    before='''        } else if (type <= PSP_PRIM_LINE_STRIP) {'''
    assert source.count(before)==1
    source=source.replace(before,'''            sho_ge_packets_end(&sho_packets);
'''+before)
    anchor='static void draw_prim(uint32_t type, uint32_t count) {'
    replacement='''static void sho_draw_prim_body(uint32_t type,uint32_t count);
static void draw_prim(uint32_t type,uint32_t count) {
    uint64_t at=psp_os_mono_ns();
    sho_draw_prim_body(type,count);
    sho_prof_ge=1u;
    game_ge_prim_profile(psp_os_mono_ns()-at);
}
static void sho_draw_prim_body(uint32_t type, uint32_t count) {'''
    assert source.count(anchor)==1
    source=source.replace(anchor,replacement)
    start=source.index('static void draw_prim_transformed(')
    stop=source.index('static void sho_draw_prim_body(',start)
    vertex_source=source[start:stop]
    anchor='''        uint32_t decoded = 0;
        for (; decoded < n; decoded++) {'''
    assert vertex_source.count(anchor)==1
    vertex_source=vertex_source.replace(anchor,'''        game_ge_vertex_sample(1);
        const uint64_t sho_vertex_at=psp_os_mono_ns();
        uint32_t decoded = 0;
        for (; decoded < n; decoded++) {''')
    anchor='''        if (!decoded) break;
        g_xformed += decoded;'''
    assert vertex_source.count(anchor)==1
    vertex_source=vertex_source.replace(anchor,'''        game_ge_vertex_profile(psp_os_mono_ns()-sho_vertex_at,decoded);
        game_ge_vertex_sample(0);
        if (!decoded) break;
        g_xformed += decoded;''')
    # 00.29 profiler stages inside the CPU vertex path (one volatile store
    # each): 11 read/skin, 12 transform, 13 colour/light, 14 uv, 15 screen,
    # 16 primitive emit/clip/backend. draw_prim restores 1 (GE list).
    for before,tag in [('            const uint64_t _p0 = ge_prof_now();',11),
                       ('            const uint64_t _p1 = ge_prof_now();',12),
                       ('            const uint64_t _p2 = ge_prof_now();',13),
                       ('            const uint64_t _p3 = ge_prof_now();',14),
                       ('            const uint64_t _p4 = ge_prof_now();',15),
                       ('        const uint64_t _pe = ge_prof_now();',16)]:
        assert vertex_source.count(before)==1,before
        vertex_source=vertex_source.replace(before,before+'sho_prof_ge=%du;'%tag)
    # Keep already decoded skin/morph inputs for exact clipping fallback.
    # Only the native adapter calls this entry; the desktop GE is unchanged.
    anchor='if (be->draw_model && be->model_ok && !screen_space'
    assert vertex_source.count(anchor)==1
    # Vita's adapter has no desktop aspect/safe-area interpretation of this
    # flag. Its state/projection proof can also handle orthographic triangles.
    vertex_source=vertex_source.replace(anchor,'if (!sho_model_cpu_retry && be->draw_model && be->model_ok')
    anchor='''            const uint64_t _m0 = ge_prof_now();'''
    assert vertex_source.count(anchor)==1
    vertex_source=vertex_source.replace(anchor,anchor+'''
            const uint64_t sho_model_decode_at=psp_os_mono_ns();
            game_ge_vertex_sample(2);sho_prof_ge=23u;''')
    anchor='''            be->draw_model((int)type, mv, (int)decoded, &xs);'''
    assert vertex_source.count(anchor)==1
    vertex_source=vertex_source.replace(anchor,'''            game_ge_vertex_profile(psp_os_mono_ns()-sho_model_decode_at,decoded);
            game_ge_vertex_sample(0);sho_prof_ge=16u;
'''+anchor)
    anchor='''        psp_model_vertex mv[GE_VERTEX_BATCH], centre;'''
    assert vertex_source.count(anchor)==1
    vertex_source=vertex_source.replace(anchor,'''        sho_ge_model_begin(&xs);
'''+anchor)
    anchor='''        return;
    }

    double wvp[4][4];'''
    assert vertex_source.count(anchor)==1
    vertex_source=vertex_source.replace(anchor,'''        sho_ge_model_end();
'''+anchor)
    # Exact position-only prepass and PRIM-local memo, before light/UV work.
    anchor='''    double wvp[4][4];
    ge_wvp(wvp);
    ge_sp wsp[4][4];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) wsp[i][j] = ge_sp_of(wvp[i][j]);'''
    assert vertex_source.count(anchor)==1
    vertex_source=vertex_source.replace(anchor,'''    ge_sp wsp[4][4];
    if(sho_model_cpu_retry && sho_early_src43)memcpy(wsp,sho_early_wsp43,sizeof wsp);
    else {double wvp[4][4];ge_wvp(wvp);
        for(int i=0;i<4;i++)for(int j=0;j<4;j++)wsp[i][j]=ge_sp_of(wvp[i][j]);}''')
    anchor='''            ge_clip_sp(wsp, model, clip);'''
    assert vertex_source.count(anchor)==1
    vertex_source=vertex_source.replace(anchor,'''            if(sho_model_cpu_retry && sho_early_src43)memcpy(clip,sho_early_src43[done+decoded].clip,sizeof clip);
            else ge_clip_sp(wsp, model, clip);''')
    anchor='''            if (clip[3] > 1e-6f) clip_to_screen(clip, &sx, &sy, &sz, &o->x, &o->y);'''
    assert vertex_source.count(anchor)==1
    vertex_source=vertex_source.replace(anchor,'''            if(clip[3]>1e-6f && sho_model_cpu_retry && sho_early_src43){
                sho_pos43 *p=&sho_early_src43[done+decoded];sho_early_screen43(p,model);
                sx=p->sx;sy=p->sy;sz=p->sz;o->x=p->x;o->y=p->y;
            }
            else if (clip[3] > 1e-6f) clip_to_screen(clip, &sx, &sy, &sz, &o->x, &o->y);''')
    vertex_source=vertex_source.replace('''        sho_ge_model_begin(&xs);''','''        sho_early_begin43();sho_ge_model_begin(&xs);''')
    vertex_source=vertex_source.replace('''        sho_ge_model_end();''','''        sho_ge_model_end();sho_early_end43();''')
    helper='''
#include "rw_light184.inc"
void sho_ge_model_light_state(float out[40][4]){
    /* Called after light_setup, before guest execution resumes. All constants
       belong to this draw, never to the later draw which submits its packet. */
    memset(out,0,40*4*sizeof(float));
    if(!g_tl.lighting)return;
    out[4][3]=1;out[3][3]=(float)(g_tl.mat_alpha&255);
    out[5][3]=(float)!!(g_tl.mat_update&1);out[6][3]=(float)!!(g_tl.mat_update&2);
    /* Claude 167: specular, spot and powered-diffuse constants (model_light.h). */
    out[7][3]=(float)!!(g_tl.mat_update&4);out[33][3]=(float)!!g_tl.light_mode;
    for(int k=0;k<3;k++){out[7][k]=(float)g_ls.mat_spc[k];out[32][k]=(float)g_ls.E[k];}
    out[32][3]=g_ls.spec_k;
    for(int k=0;k<3;k++){
        for(int j=0;j<3;j++)out[k][j]=(float)g_tl.world[j*3+k];
        out[3][k]=(float)g_ls.emissive[k];out[4][k]=(float)g_ls.global_amb[k];
        out[5][k]=(float)g_ls.mat_amb[k];out[6][k]=(float)g_ls.mat_dif[k];
    }
    for(int i=0;i<4;i++){
        if(!g_tl.light[i].enable)continue;
        float (*l)[4]=out+8+i*4;l[1][3]=1;l[0][3]=(float)g_tl.light[i].type;
        for(int k=0;k<3;k++){
            /* Directional L and point translation-position use GE's own cut
               constants. g_light_eye must never be used for world lighting. */
            l[0][k]=(float)(g_tl.light[i].type==0?g_ls.light[i].L[k].v:g_ls.light[i].tp[k].v);
            l[1][k]=(float)g_ls.light[i].amb[k];l[2][k]=(float)g_ls.light[i].dif[k];
            l[3][k]=g_tl.light[i].atten[k];
            out[25+2*i][k]=(float)g_ls.light[i].spec[k];
        }
        l[2][3]=(float)g_tl.light[i].kind;
        if(g_tl.light[i].type==2){
            for(int k=0;k<3;k++)out[24+2*i][k]=(float)(g_ls.light[i].D[k].v*g_ls.light[i].d_rs);
            out[24+2*i][3]=g_tl.light[i].cutoff;out[25+2*i][3]=(float)g_ls.light[i].d_ok;
            l[3][3]=g_ls.light[i].spot_k;
        }
    }
}
void sho_ge_model_fallback(uint32_t type,const psp_model_vertex *v,uint32_t count){
    if(count>GE_VERTEX_BATCH*3u)return;
    ge_mvert decoded[GE_VERTEX_BATCH*3];sho_pos43 positions[GE_VERTEX_BATCH*3];
    uint32_t kept=0;int early=sho_early_enabled43 && type==PSP_PRIM_TRIANGLES && count%3u==0;
    int local_scope=early&&!sho_early_scope43;
    if(local_scope)sho_early_begin43();
    uint64_t at=early?psp_os_mono_ns():0;
    sho_early_stats43.calls++;sho_early_stats43.input_vertices+=count;
    if(early){
        sho_early_matrix_prepare43();
        for(uint32_t i=0;i<count;i+=3){
            sho_pos43 p[3];for(int k=0;k<3;k++)p[k]=sho_early_position43(v[i+k].pos);
            int reason=sho_early_reason43(p,v+i);sho_early_stats43.triangles[reason]++;
            if(reason>=SHO_E43_EYE)continue;
            for(int k=0;k<3;k++){
                memcpy(decoded[kept].pos,v[i+k].pos,12);memcpy(decoded[kept].nrm,v[i+k].nrm,12);
                decoded[kept].rgba=v[i+k].rgba;decoded[kept].u=v[i+k].u;decoded[kept].v=v[i+k].v;
                positions[kept++]=p[k];
            }
        }
        sho_early_stats43.prepare_ns+=psp_os_mono_ns()-at;
    }else for(uint32_t i=0;i<count;i++){
        memcpy(decoded[i].pos,v[i].pos,sizeof decoded[i].pos);
        memcpy(decoded[i].nrm,v[i].nrm,sizeof decoded[i].nrm);
        decoded[i].rgba=v[i].rgba;decoded[i].u=v[i].u;decoded[i].v=v[i].v;
        kept++;
    }
    sho_early_stats43.retained_vertices+=kept;
    if(kept){
        const ge_mvert *saved=g_mv_src;int saved_retry=sho_model_cpu_retry;sho_pos43 *saved_position=sho_early_src43;
        g_mv_src=decoded;sho_model_cpu_retry=1;sho_early_src43=early?positions:NULL;
        int co,po,to,no;int stride=vertex_layout(g_ge.vtype,&co,&po,&to,&no);
        draw_prim_transformed(type,kept,co,po,to,no,stride);
        g_mv_src=saved;sho_model_cpu_retry=saved_retry;sho_early_src43=saved_position;
    }
    if(local_scope)sho_early_end43();
}

'''
    # 00.61: reuse all exact CPU-retry attributes, scoped to the original PRIM.
    anchor='''            ge_mvert mv;
            uint32_t a = 0;'''
    assert vertex_source.count(anchor)==1
    vertex_source=vertex_source.replace(anchor,'''            ge_mvert mv;
            uint32_t retry_key61[9];unsigned retry_slot61=0;
            const int retry_cache61=sho_retry_enabled61 && sho_model_cpu_retry && g_mv_src && sho_early_scope43;
            uint32_t a = 0;''')
    anchor='''                mv = g_mv_src[done + decoded];
                memcpy(model, mv.pos, sizeof model);'''
    assert vertex_source.count(anchor)==1
    vertex_source=vertex_source.replace(anchor,anchor+'''
                if(retry_cache61){
                    retry_slot61=sho_retry_key61(&mv,retry_key61);sho_retry_lookups61++;
                    if(sho_retry_cache61[retry_slot61].epoch==sho_retry_epoch61 &&
                       !memcmp(sho_retry_cache61[retry_slot61].key,retry_key61,sizeof retry_key61)){
                        v[decoded]=sho_retry_cache61[retry_slot61].vertex;
                        memcpy(cl[decoded],sho_retry_cache61[retry_slot61].clip,sizeof cl[decoded]);
                        sho_retry_hits61++;note_colour(v[decoded].rgba);
                        if(g_tl.fog_enable)g_fog_verts++;
                        if(g_tl.lighting)g_lit_verts++;
                        if(g_tl.tex_map_mode==1)note_uv(v[decoded].u,v[decoded].v);
                        sho_retry_bounds61(&v[decoded],cl[decoded]);continue;
                    }
                }''')
    anchor='''            o->inv_w = clip[3] > 1e-6f ? 1.0f / clip[3] : 1.0f;'''
    assert vertex_source.count(anchor)==1
    vertex_source=vertex_source.replace(anchor,anchor+'''
            if(retry_cache61){
                sho_retry_cache61[retry_slot61].epoch=sho_retry_epoch61;
                memcpy(sho_retry_cache61[retry_slot61].key,retry_key61,sizeof retry_key61);
                sho_retry_cache61[retry_slot61].vertex=*o;
                memcpy(sho_retry_cache61[retry_slot61].clip,clip,sizeof clip);
            }''')
    # 00.55: split the model-path decode loop (tag 11) into attribute decode
    # (18) and exact GE UV scaling (19). Diagnostic; same calls.
    for before,after in [
        ('                if (!read_pos_model_at(vp, a, vtype, pos_off, m->pos)) break;',
         '                sho_prof_ge=18u;\n                if (!read_pos_model_at(vp, a, vtype, pos_off, m->pos)) break;'),
        ('                read_uv_model_at(vp, a, vtype, tex_off, &uv);',
         '                sho_prof_ge=19u;\n                read_uv_model_at(vp, a, vtype, tex_off, &uv);\n                sho_prof_ge=23u;')]:
        assert vertex_source.count(before)==1,before
        vertex_source=vertex_source.replace(before,after)
    # 00.57: decode-loop diagnostics (span/blended/region, PRIMs wholly off
    # screen) and plain-float model-path UV (ge_diag57.inc).
    for before,after in [
        ('sho_early_begin43();sho_ge_model_begin(&xs);',
         'sho_early_begin43();sho_ge_model_begin(&xs);\n        float sho_lo57[3]={INFINITY,INFINITY,INFINITY},sho_hi57[3]={-INFINITY,-INFINITY,-INFINITY};uint32_t sho_n57=0;'),
        ('            const uint32_t base_colour = current_colour();',
         '            sho_vtx57.batches++;if(!g_mv_src&&!vspan){sho_vtx57.null_span_batches++;sho_vtx57.null_span_vertices+=n;}\n            const uint32_t base_colour = current_colour();'),
        ('                    ge_mvert skin;',
         '                    ge_mvert skin;\n                    sho_vtx57.blended_vertices++;if(g_mv_src)sho_vtx57.source_vertices++;else if(g_vl.morph_n>1)sho_vtx57.morph_vertices++;'),
        ('                    if(!cached) {',
         '                    if(!cached) {\n                        sho_vtx57.blended_misses++;'),
        ('                read_uv_model_at(vp, a, vtype, tex_off, &uv);',
         '                sho_vtx57.plain_vertices++;sho_uv_float57(vp, a, vtype, tex_off, &uv);'),
        ('                note_colour(m->rgba);',
         '                sho_aabb57(sho_lo57,sho_hi57,m->pos);sho_n57++;\n                note_colour(m->rgba);'),
        ('        sho_ge_model_end();sho_early_end43();',
         '        sho_prim_end57(sho_lo57,sho_hi57,sho_n57,g_ge.vaddr);\n        sho_ge_model_end();sho_early_end43();')]:
        assert vertex_source.count(before)==1,before
        vertex_source=vertex_source.replace(before,after)
    vertex_source='#include "ge_diag57.inc"\n'+vertex_source
    # 00.58: skip wholly off-screen non-blended model PRIMs before decode;
    # tag 24 = skinned/morphed decode; off-screen split by blended.
    for before,after in [
        ('        psp_xform_state xs;\n        fill_xform_state(&xs);\n        if (g_prof_on > 0) g_prof_m[5] += ge_prof_now() - _x0;\n        sho_early_begin43();',
         '        if (!blended && sho_prim_offscreen58(count, stride, pos_off)) return;\n        psp_xform_state xs;\n        fill_xform_state(&xs);\n        if (g_prof_on > 0) g_prof_m[5] += ge_prof_now() - _x0;\n        sho_early_begin43();'),
        ('                    ge_mvert skin;\n',
         '                    ge_mvert skin;sho_prof_ge=24u;\n'),
        ('m->rgba=skin.rgba;m->u=skin.u;m->v=skin.v;',
         'm->rgba=skin.rgba;m->u=skin.u;m->v=skin.v;sho_prof_ge=23u;'),
        ('sho_prim_end57(sho_lo57,sho_hi57,sho_n57,g_ge.vaddr);',
         'sho_prim_end57(sho_lo57,sho_hi57,sho_n57,g_ge.vaddr,blended);')]:
        assert vertex_source.count(before)==1,before
        vertex_source=vertex_source.replace(before,after)
    source=source[:start]+'#include "ge_early43.inc"\n'+vertex_source+helper+source[stop:]
    # 00.59: float skinning on the model path only (ge_skin59.inc), weights
    # read from the span; sampled exact comparison on device.
    for before,after in [
        ('static void skin_mvert(ge_mvert *o, const float *w, int want_normal) {',
         '#include "ge_skin59.inc"\nstatic void skin_mvert(ge_mvert *o, const float *w, int want_normal) {'),
        ('    if (g_vl.w_fmt) read_weights(a, w);',
         '    if (g_vl.w_fmt) sho_read_weights59(vp, a, w);'),
        ('        if (g_vl.w_fmt) skin_mvert(o, w, want_normal);',
         '        if (g_vl.w_fmt) { if (sho_skin_float59 && !sho_skin_disabled59) sho_skin_fast59(o, w, want_normal); else { sho_skin59.exact++; skin_mvert(o, w, want_normal); } }'),
        ('else if(!read_mvert(a,vtype,col_off,pos_off,tex_off,norm_off,any_light,&skin))break;',
         'else{sho_skin_float59=1;const int ok59=read_mvert(a,vtype,col_off,pos_off,tex_off,norm_off,any_light,&skin);sho_skin_float59=0;if(!ok59)break;}')]:
        assert source.count(before)==1,before
        source=source.replace(before,after)
    # 00.89: batch decoder only after the ORIGINAL span translations.
    source=source.replace('#include "ge_diag57.inc"','#include "ge_diag57.inc"\nstatic const int sho_decode89_native_available=0;\n#include "ge_decode89.inc"')
    before='            const uint32_t vtype = g_ge.vtype;'
    assert source.count(before)==1
    source=source.replace(before,'            const uint64_t sho_span_at89=psp_os_mono_ns();\n'+before)
    before='            const uint32_t base_colour = current_colour();'
    assert source.count(before)==1
    source=source.replace(before,'            sho_decode89_span_ns+=psp_os_mono_ns()-sho_span_at89;\n'+before)
    before='            const int vertex_colour = col_off >= 0 && VT_COLOR(vtype) >= 4;'
    assert source.count(before)==1
    source=source.replace(before,before+"""
            int sho_native_batch89=0;
            if(sho_decode89_native_available && sho_local85_mode && !blended && vspan && (!isz||ispan) && stride>0 && stride<=SHO_V89_STRIDE &&
               (vspan_addr&PSP_ADDR_MASK)>=PSP_RAM_BASE && (vspan_addr&PSP_ADDR_MASK)<PSP_RAM_BASE+PSP_RAM_SIZE){
                uint8_t raw89[SHO_V89_MAX*SHO_V89_STRIDE];
                uint64_t at89=psp_os_mono_ns();
                if(!isz)memcpy(raw89,vspan,n*(unsigned)stride);
                else for(unsigned k=0;k<n;k++){
                    uint32_t ix=isz==1?ispan[k]:(uint32_t)ispan[2*k]|((uint32_t)ispan[2*k+1]<<8);
                    memcpy(raw89+k*(unsigned)stride,vspan+ix*(unsigned)stride,(unsigned)stride);
                }
                sho_decode89_gather_ns+=psp_os_mono_ns()-at89;
                sho_decode89_state state89={.pf=VT_POS(vtype),.nf=norm_off>=0?VT_NORMAL(vtype):0,
                    .tf=tex_off>=0?VT_TEX(vtype):0,.cf=vertex_colour?VT_COLOR(vtype):0,
                    .po=(unsigned)pos_off,.no=norm_off>=0?(unsigned)norm_off:0,
                    .to=tex_off>=0?(unsigned)tex_off:0,.co=col_off>=0?(unsigned)col_off:0,
                    .stride=(unsigned)stride,.normal=!!any_light,.colour=base_colour,
                    .su=g_ge.tex_scale_u,.sv=g_ge.tex_scale_v,.ou=g_ge.tex_offset_u,.ov=g_ge.tex_offset_v,
                    .tw=(float)g_ge.tex_w,.th=(float)g_ge.tex_h};
                at89=psp_os_mono_ns();
                sho_native_batch89=sho_decode89_checked_batch(&state89,raw89,n,mv);
                sho_decode89_kernel_ns+=psp_os_mono_ns()-at89;
                if(sho_native_batch89){
                    at89=psp_os_mono_ns();decoded=n;
                    for(unsigned k=0;k<n;k++){
                        if(state89.tf){note_uv(mv[k].u,mv[k].v);sho_vtx57.uv_float++;}
                        sho_aabb57(sho_lo57,sho_hi57,mv[k].pos);sho_n57++;note_colour(mv[k].rgba);
                    }
                    sho_vtx57.plain_vertices+=n;sho_decode89_notes_ns+=psp_os_mono_ns()-at89;
                }
            }
            uint64_t sho_reference_at89=psp_os_mono_ns();
""")
    before='            if (g_tl.fog_enable) g_fog_verts += decoded;'
    assert source.count(before)==1
    source=source.replace(before,'            if(!sho_native_batch89){if(blended){sho_decode89_skin_ns+=psp_os_mono_ns()-sho_reference_at89;sho_decode89_skin_vertices+=decoded;}else{sho_decode89_reference_ns+=psp_os_mono_ns()-sho_reference_at89;sho_decode89_plain_ref_vertices+=decoded;}}\n'+before)
    # 00.90 prepared retry: both AB lanes use original plain decode.
    source=source.replace('#include "ge_early43.inc"','#include "ge_early43.inc"\n#include "ge_retry90.inc"')
    before='            const uint64_t _p1 = ge_prof_now();'
    assert source.count(before)==1
    source=source.replace(before,"""            if(sho_local85_mode && sho_model_cpu_retry && g_mv_src && sho_early_src43 && g_tl.tex_map_mode==0 && g_prof_on<=0){
                sho_retry_vertex90(&mv,&sho_early_src43[done+decoded],&v[decoded],cl[decoded],screen_space,any_light);
                if(retry_cache61){
                    sho_retry_cache61[retry_slot61].epoch=sho_retry_epoch61;
                    memcpy(sho_retry_cache61[retry_slot61].key,retry_key61,sizeof retry_key61);
                    sho_retry_cache61[retry_slot61].vertex=v[decoded];
                    memcpy(sho_retry_cache61[retry_slot61].clip,cl[decoded],sizeof cl[decoded]);
                }
                continue;
            }
"""+before)
    # Asset93 runs before early43, decoding, proof and mixed CPU retry. The
    # optional weak callback leaves standalone CPU/runtime tests unchanged.
    anchor='    const int blended = g_mv_src || g_vl.w_fmt || g_vl.morph_n > 1;'
    assert source.count(anchor)==1
    source=source.replace(anchor,'''    if(sho_ge_try_resident93 && !g_mv_src && g_ge.vtype==0x1ff && stride==36 &&
       !screen_space && (type==PSP_PRIM_TRIANGLES || type==PSP_PRIM_TRIANGLE_STRIP || type==PSP_PRIM_TRIANGLE_FAN)){
        psp_xform_state native_xs;fill_xform_state(&native_xs);
        float native_uv[4]={g_ge.tex_scale_u*g_ge.tex_w,g_ge.tex_scale_v*g_ge.tex_h,
                           g_ge.tex_offset_u*g_ge.tex_w,g_ge.tex_offset_v*g_ge.tex_h};
        if(sho_ge_try_resident93(type,count,g_ge.vaddr,&native_xs,native_uv))return;
    }
'''+anchor)
    from prepare_modelcache119 import prepare as modelcache119
    from prepare_geo120 import prepare as geo120
    from prepare_cpu122 import prepare as cpu122
    from prepare_path174 import prepare as path174
    return path174('#include "game.h"\n#include "psprecomp/render.h"\n#include "psprecomp/os.h"\n#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n#include "ge_vertex108.inc"\n#include "ge_packets.h"\nextern int sho_ge_try_resident93(unsigned,unsigned,uint32_t,const psp_xform_state*,const float*) __attribute__((weak));\nextern volatile uint32_t sho_prof_ge;\nextern void sho_ge_model_begin(const psp_xform_state*);\nextern void sho_ge_model_end(void);\nstatic sho_ge_packets sho_packets;\nstatic int sho_model_cpu_retry;\n'+(cpu122(geo120(weighted109(vertex108(modelcache119(source,skin_cache=skin_cache),skin_cache=skin_cache)))) if geometry_workers else weighted109(vertex108(modelcache119(source,skin_cache=skin_cache),skin_cache=skin_cache))))
