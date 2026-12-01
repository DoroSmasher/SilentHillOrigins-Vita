"""Instrument a private generated NGU copy. Never edit the renderer owner's source.

Every edit is an additive call or an evaluate-once expression wrapper. Reverse
edits must restore the original bytes, including its branches and expressions.
"""
import hashlib


def prepare_control(source):
    anchor='void sho_game_native_iteration_begin(void){'
    assert source.count(anchor)==1
    header='#include "model_cost_profile.h"\n'
    replacement=anchor+'\n model_cost_iteration_begin();'
    result=header+source.replace(anchor,replacement,1)
    assert result[len(header):].replace(replacement,anchor,1)==source
    return result,dict(reversed_exactly=True,iteration_boundary_hook=True,
                      source_sha256=hashlib.sha256(source.encode()).hexdigest())


def prepare(source):
    original=source;edits=[]
    def once(old,new):
        nonlocal source
        assert source.count(old)==1,old
        source=source.replace(old,new,1);edits.append((old,new))
    def value(old,kind):
        once(old,f'MODEL_COST_VALUE({kind},({old}))')
    once('void ngu_draw_array(int prim, uint32_t vtype, int count, uint32_t indices, uint32_t vertices){',
         'void ngu_draw_array(int prim, uint32_t vtype, int count, uint32_t indices, uint32_t vertices){\n'
         '    model_draw_cost draw_cost __attribute__((cleanup(model_cost_draw_end)));\n'
         '    model_cost_draw_begin(&draw_cost,vtype,(uint16_t)count,vertices);')
    once('    if(r->count&&r->vaddr){',
         '    model_cost_draw_stage(&draw_cost,MODEL_COST_INDEX_SCAN);\n    if(r->count&&r->vaddr){')
    once('        const unsigned vb=ngu_payload_vertex_size(r,ip);',
         '        const unsigned vb=ngu_payload_vertex_size(r,ip);\n'
         '        model_cost_draw_stage(&draw_cost,MODEL_COST_VERTEX_ACCESS);')
    once('        const void *shared=!produced&&vp&&vb?ngu_vcache_get(r->vaddr,vb,vp,&version):NULL;',
         '        model_cost_payload_size(vb,ib);\n'
         '        model_cost_draw_stage(&draw_cost,MODEL_COST_VERTEX_CACHE);\n'
         '        const void *shared=!produced&&vp&&vb?ngu_vcache_get(r->vaddr,vb,vp,&version):NULL;\n'
         '        model_cost_draw_stage(&draw_cost,MODEL_COST_LIST_COMPARE);')
    once('        const int cached=shared!=NULL;',
         '        model_cost_draw_stage(&draw_cost,MODEL_COST_PAYLOAD_COPY);\n        const int cached=shared!=NULL;')
    once('    if(r->count&&!ngu_capture_texture(r)){',
         '    model_cost_draw_stage(&draw_cost,MODEL_COST_TEXTURE_CAPTURE);\n    if(r->count&&!ngu_capture_texture(r)){')
    once('    ngu_stats[0]++;',
         '    model_cost_draw_stage(&draw_cost,MODEL_COST_DRAW_TAIL);\n    ngu_stats[0]++;')
    for expr,kind in [
        ('psp_mem_range_generation(vaddr,vb)','MODEL_COST_VERTEX_GENERATION'),
        ('memcmp(e->data,vp,vb)','MODEL_COST_VERTEX_VERIFY'),
        ('memcpy(e->data,vp,vb)','MODEL_COST_VERTEX_PROMOTE'),
        ('memcmp(q->vertex_data,vp,vb)','MODEL_COST_LIST_VERIFY'),
        ('psp_mem_range_generation(address,source_bytes)','MODEL_COST_TEXTURE_GENERATION'),
        ('psp_mem_range_generation(c.addr,palette_bytes)','MODEL_COST_PALETTE_GENERATION'),
        ('ngu_decode_texture_image(&t,&c,pixels,bytes/4u,&w,&h,&padded)','MODEL_COST_TEXTURE_DECODE')]:
        value(expr,kind)
    header='#include "model_cost_profile.h"\n'
    source=header+source
    restored=source[len(header):]
    for old,new in reversed(edits):
        assert restored.count(new)==1,new
        restored=restored.replace(new,old,1)
    assert restored==original
    return source,dict(source_sha256=hashlib.sha256(original.encode()).hexdigest(),
        generated_sha256=hashlib.sha256(source.encode()).hexdigest(),
        reversed_exactly=True,edits=len(edits),root_phases=8,nested_details=7)
