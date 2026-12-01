"""Claude 310: route the game's libgu calls to the native GU (ngu.c).

Each entry is a libgu function and the native call its arguments make
(EABI: integers in a0..t3, floats in f12..). In SHADOW mode the native call
runs first and the generated body still writes its GE words, so the frame
renders as before while ngu records it; ngu_check.c (lockstep only) compares
the two. The affine matrix entries and their array-draw consumer in
NATIVE_ONLY do not call their original command-writing bodies."""

F = 'psp_cpu.f'
ENABLE = {   # sceGuEnable/Disable per state: GE command -> NGU_* bit
    '089821F4': 'NGU_TEXTURE_2D', '0898221C': 'NGU_LIGHTING', '08982244': 'NGU_LIGHT0',
    '0898226C': 'NGU_LIGHT1', '08982294': 'NGU_LIGHT2', '089822BC': 'NGU_LIGHT3',
    '08982154': 'NGU_CULL_FACE', '08981FEC': 'NGU_DEPTH_TEST', '0898212C': 'NGU_BLEND',
    '08981FC4': 'NGU_ALPHA_TEST', '089820B4': 'NGU_STENCIL_TEST', '089821A4': 'NGU_FOG',
    '089821CC': 'NGU_CLIP_PLANES', '0898217C': 'NGU_DITHER', '08982104': 'NGU_COLOR_LOGIC_OP',
    '089820DC': 'NGU_COLOR_TEST', '089822E4': 'NGU_LINE_SMOOTH', '0898230C': 'NGU_PATCH_CULL_FACE',
    '08982334': 'NGU_FACE_NORMAL_REVERSE',
}
CALLS = {
    '089827B0': 'ngu_bone_matrix((int)r_a0, r_a1)',
    '0898A99C': 'ngu_set_matrix((int)r_a0, r_a1, 0)',
    '0898AABC': 'ngu_set_matrix(0, r_a0, 0)',
    '0898B1D8': 'ngu_set_matrix(3, r_a0, 0)',
    '08981E08': 'ngu_viewport((int)r_a0, (int)r_a1, (int)r_a2, (int)r_a3)',
    '08981F8C': 'ngu_offset((int)r_a0, (int)r_a1)',
    '08981E9C': 'ngu_scissor((int)r_a0, (int)r_a1, (int)r_a2, (int)r_a3)',
    '08981F28': 'ngu_scissor_set((int)r_a0, (int)r_a1, (int)r_a2, (int)r_a3)',
    '08982014': 'ngu_scissor_enable((int)r_a0)',
    '08983AD0': 'ngu_depth_range((int)r_a0, (int)r_a1)',
    '089837A8': 'ngu_draw_buffer((int)r_a0, r_a1, r_a2)',
    '0898396C': 'ngu_depth_buffer(r_a0, r_a1)',
    '08981D30': 'ngu_blend_func((int)r_a0, (int)r_a1, (int)r_a2)',
    '08981D60': 'ngu_blend_fix(0, r_a0)',
    '08981D88': 'ngu_blend_fix(1, r_a0)',
    '08981DB0': 'ngu_alpha_func((int)r_a0, (int)r_a1, (int)r_a2)',
    '08981DE0': 'ngu_depth_func((int)r_a0)',
    '08983C10': 'ngu_depth_mask((int)r_a0)',
    '08983A10': 'ngu_stencil_func((int)r_a0, (int)r_a1, (int)r_a2)',
    '08983A48': 'ngu_stencil_op((int)r_a0, (int)r_a1, (int)r_a2)',
    '08983C38': 'ngu_pixel_mask(r_a0)',
    '08982968': 'ngu_front_face((int)r_a0)',
    '08983A80': 'ngu_shade_model((int)r_a0)',
    '089826E0': f'ngu_fog({F}[12], {F}[13], r_a0)',
    '08983C8C': 'ngu_color_func((int)r_a0, r_a1, r_a2)',
    '08982A94': 'ngu_light((int)r_a0, (int)r_a1, (int)r_a2, r_a3)',
    '08982A2C': f'ngu_light_att((int)r_a0, {F}[12], {F}[13], {F}[14])',
    '08982B28': f'ngu_light_spot((int)r_a0, {F}[12], {F}[13], r_a1)',
    '08982990': 'ngu_light_color((int)r_a0, 0, r_a1)',
    '089829C4': 'ngu_light_color((int)r_a0, 1, r_a1)',
    '089829F8': 'ngu_light_color((int)r_a0, 2, r_a1)',
    '08983AA8': 'ngu_light_mode((int)r_a0)',
    '08982C20': 'ngu_ambient(r_a0, 1)',
    '08982C48': 'ngu_ambient(r_a0, 2)',
    '0898260C': 'ngu_material(0, r_a0)',
    '089825BC': 'ngu_material(1, r_a0)',
    '089825E4': 'ngu_material(2, r_a0)',
    '08982634': 'ngu_material(3, r_a0)',
    '0898268C': 'ngu_material(4, r_a0)',
    '08982594': 'ngu_color_material(r_a0)',
    '0898265C': f'ngu_specular({F}[12])',
    '08982E10': 'ngu_tex_mode((int)r_a0, (int)r_a1, (int)r_a2, (int)r_a3)',
    '08982D04': 'ngu_tex_image((int)r_a0, (int)r_a1, (int)r_a2, r_a3, r_t0)',
    '08982928': 'ngu_tex_func((int)r_a0, (int)r_a1)',
    '08982384': 'ngu_tex_double((int)r_a0)',
    '089826B8': 'ngu_tex_env_color(r_a0)',
    '08982CD4': 'ngu_tex_filter((int)r_a0, (int)r_a1)',
    '08982CA8': 'ngu_tex_wrap((int)r_a0, (int)r_a1)',
    '08983654': f'ngu_tex_level_mode((int)r_a0, {F}[12])',
    '08983708': f'ngu_tex_scale({F}[12], {F}[13])',
    '08983758': f'ngu_tex_offset({F}[12], {F}[13])',
    '089828AC': 'ngu_tex_map_mode((int)r_a0, (int)r_a1, (int)r_a2)',
    '089828F0': 'ngu_tex_proj_map_mode((int)r_a0)',
    '089836A4': 'ngu_clut_mode((int)r_a0, (int)r_a1, (int)r_a2, (int)r_a3)',
    '08982DA0': 'ngu_clut_load((int)r_a0, r_a1)',
    '08981248': 'ngu_clear_from_game(r_a0)',
    '089831CC': 'ngu_start((int)r_a0, r_a1, (int)r_a2)',
    '08982C74': 'ngu_call_list(r_a0)',
    '089833E4': 'ngu_finish()',   # fmv2: sceGuFinish, a list's exit state (ngu_call_exit)
    # sceGuCopyImage(psm, sx, sy, w, h, srcw, src, dx, dy, destw, dest): the last three on the stack
    '08983520': 'ngu_copy_image_args(r_a0, r_a1, r_a2, r_a3, r_t0, r_t1, r_t2, r_t3, psp_read32(r_sp), psp_read32(r_sp + 4u), psp_read32(r_sp + 8u))',
}
for a, bit in ENABLE.items():
    CALLS[a] = f'ngu_set_enable({bit}, (int)(r_a0 & 1u))'

# RenderWare's own writers of GE words: the state they set, natively.
RW = {
    '0896BCC8': 'ngu_rw_mesh_header(r_t0)',
    '089534A8': 'ngu_rw_mesh_header(r_a3)',
    '089671D0': 'ngu_rw_material(r_a0, r_a1)',
    '089676A0': 'ngu_rw_mesh_end()',
    '0894DBC8': 'ngu_rw_uv_transform(r_a0)',   # P47: MatFX UV transform (the fire's UV animation)
    '0894DCB0': 'ngu_rw_uv_transform_end()',
    '0894DF94': 'ngu_rw_matfx_header(r_a0, r_a3)',   # P49: MatFX atomic start (the fire's vertex alpha)
    '08952074': 'ngu_rw_mesh_header(r_a3)',          # P49: MatFX skinned atomic start
}

MESH117 = 'void psp_func_089534A8(void) { if(!sho_mesh117_try())psp_body_089534A8(0x089534A8u); }'
DECL = '#include "ngu_calls.h"\n'

# P76 (Claude, 2026-10-31): the shadow GE words. The command interpreter
# draws nothing since ngu (prims are NATIVE_ONLY), yet each libgu call below
# still ran its body after the native call: words written to the guest list
# (with write stamps) and parsed again in sceGuFinish, ~7000 a frame at the
# truck. These bodies only write words at the list cursor (REA: no other
# global, no call). Kept: bodies that set libgu context (scissor, depth
# range, draw/depth buffer, tex func/double/map modes, start), the clear,
# CALL and the image copy, whose words the interpreter still executes.
import os
NO_SHADOW = os.environ.get('SHO_NGU_NO_SHADOW') == '1'
SHADOW_KEEP = {'0898A99C', '08981E9C', '08982014', '08983AD0', '089837A8', '0898396C',
               '08982928', '08982384', '089828AC', '089828F0', '08981248', '089831CC',
               '08982C74', '08983520', '089833E4'}

# REA absolute/camera-relative affine state transfer. These entries have no
# recompiled body call and no command-list side effects. Registers are read
# only here, at the existing game ABI boundary; native math is typed C.
NATIVE_MATRIX = {
    '0898A2EC': 'ngu_native_matrix43((int)r_a0, r_a1, 0)',
    '0898A3F4': 'ngu_native_matrix43((int)r_a0, r_a1, 1)',
}
NATIVE_ONLY = {
    **NATIVE_MATRIX,
    # Matrix consumers must use the same native snapshot on cold frames too.
    # Emitting a second draw for a command interpreter would lose the native
    # matrices and reintroduce the dependency this migration removes.
    '08982E6C': 'ngu_draw_array((int)r_a0, r_a1, (int)r_a2, r_a3, r_t0)',
}

# The raw transfer entry is distinct from 08983520 (CopyImage). Keep its
# existing VRAM/readback paths; decoded RAM RGBA frames use typed native data.
NATIVE_IMAGE = {
    '0898B2BC': 'if(!ngu_upload_rgba_image(r_a0, r_a1, r_a2, r_a3, r_t0, r_t1, r_t2, r_t3, psp_read32(r_sp), psp_read32(r_sp + 4u), psp_read32(r_sp + 8u))) psp_body_0898B2BC(0x0898B2BCu)',
}


# bug56 (B6): REA 088E910C draws the screen into 04170000 and transfers that
# rectangle to a RAM image (the inventory's status-box picture). Its records
# are marked (ngu_grab_scope): the transfer becomes a native record (ngx
# copies the GPU pixels into the RAM image) and the fog pass leaves the
# sprite alone.
GRAB = {
    '088E910C': 'ngu_grab_scope(1); psp_body_088E910C(0x088E910Cu); ngu_grab_scope(0)',
}


def prepare(source, check=False):
    hit = 0
    for address,call in GRAB.items():
        wrapper=f'void psp_func_{address}(void) {{ psp_body_{address}(0x{address}u); }}'
        if wrapper not in source:continue
        assert source.count(wrapper)==1,address
        source=source.replace(wrapper,DECL+f'void psp_func_{address}(void) {{ {call}; }}')
        hit+=1
    for address,call in {**NATIVE_ONLY, **NATIVE_IMAGE}.items():
        wrapper=f'void psp_func_{address}(void) {{ psp_body_{address}(0x{address}u); }}'
        if wrapper not in source:continue
        assert source.count(wrapper)==1,address
        source=source.replace(wrapper,DECL+f'void psp_func_{address}(void) {{ {call}; }}')
        hit+=1
    alloc='void psp_func_08982BC0(void) { psp_body_08982BC0(0x08982BC0u); }'
    if alloc in source:
        assert source.count(alloc)==1
        source=source.replace(alloc,DECL+'void psp_func_08982BC0(void) { const uint32_t ngu_bytes=r_a0; psp_body_08982BC0(0x08982BC0u); ngu_temporary_memory(r_v0,ngu_bytes); }')
        hit+=1
    for a, call in CALLS.items():
        w = f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
        if w not in source:
            continue
        assert source.count(w) == 1, a
        pre = f'const uint32_t ngu_at = psp_read32(0x08D8BA7Cu); ' if check else ''
        post = f' ngu_check_words(0x{a}u, ngu_at, psp_read32(0x08D8BA7Cu));' if check else ''
        body = '' if NO_SHADOW and not check and a not in SHADOW_KEEP else f' psp_body_{a}(0x{a}u);'
        if a == '08981248' and not check:   # P87: sceGuClear's own rectangle is not a draw (ngu_clear_sprites)
            body = f' ngu_clear_sprites(1); psp_body_{a}(0x{a}u); ngu_clear_sprites(0);'
        source = source.replace(w, DECL + f'void psp_func_{a}(void) {{ {pre}{call};{body}{post} }}')
        hit += 1
    for a, call in RW.items():
        w = f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
        alt = MESH117 if a == '089534A8' else None   # the Vita build routes it through mesh117 first
        if alt and alt in source:
            assert source.count(alt) == 1, a
            source = source.replace(alt, DECL + alt.replace('{ if(', f'{{ {call}; if('))
            hit += 1
            continue
        if w not in source:
            continue
        assert source.count(w) == 1, a
        pre = 'const uint32_t ngu_at = psp_read32(0x08D8BA7Cu); ' if check else ''
        post = f' ngu_rw_words(0x{a}u, ngu_at, psp_read32(0x08D8BA7Cu));' if check else ''
        source = source.replace(w, DECL + f'void psp_func_{a}(void) {{ {pre}{call}; psp_body_{a}(0x{a}u);{post} }}')
        hit += 1
    return source
