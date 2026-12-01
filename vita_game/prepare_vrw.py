"""SHO_VRW dev builds: the game's calls into the RenderWare driver go to the Vita driver.
Hash-pinned (vrw_pinned.sha256).

Generated, not written: each PSP driver function in TABLE gets a wrapper made from one
template. The template can only take arguments from the MIPS argument registers, call the
boundary function vrw_game_<name> (vrw_game.c) and put its result in v0. The PSP bodies are
never called (no fallback)."""
TABLE = [
    # (PSP driver function, boundary function, argument registers)
    ('08980444', 'camera_begin', ('a1',)),
    ('0897EAB4', 'camera_end', ()),
    ('0897EB74', 'camera_clear', ('a0', 'a1', 'a2')),
    ('0897ECEC', 'show_raster', ('a0', 'a2')),
    ('08986D48', 'raster_create', ('a1', 'a2')),
    ('08985828', 'raster_destroy', ('a1',)),
    ('089858E0', 'raster_lock', ('a0', 'a1', 'a2')),
    ('08985BD0', 'raster_unlock', ('a1',)),
    ('08985AE4', 'raster_lock_palette', ('a0', 'a1')),
    ('08985D24', 'raster_unlock_palette', ('a1',)),
    ('0898744C', 'raster_sub', ('a0', 'a1')),
    ('089856E8', 'raster_levels', ('a0', 'a1')),
    ('08985590', 'texture_set_raster', ('a0', 'a1')),
    ('08986B18', 'image_find_raster_format', ('a0', 'a1', 'a2')),
    ('08985E0C', 'raster_set_image', ('a0', 'a1')),
    ('089875C8', 'image_get_raster', ('a0', 'a1')),
    ('08985250', 'rgb_to_pixel', ('a0', 'a1', 'a2')),
    ('089853C8', 'pixel_to_rgb', ('a0', 'a1', 'a2')),
    ('08989BCC', 'texture_read', ('a0', 'a1')),
    ('08985DDC', 'raster_clear', ()),
    ('08985DE4', 'raster_clear_rect', ()),
    ('08985DEC', 'raster_render', ()),
    ('08985DF4', 'raster_render_scaled', ()),
    ('08985DFC', 'raster_render_fast', ()),
    ('08985E04', 'set_raster_context', ()),
    ('0897ED0C', 'hint', ()),
    ('08985F38', 'texture_size', ()),
    ('089898B0', 'texture_write', ()),
    ('088B7BB4', 'picture_resource', ('a0', 'a1')),
    ('088B7C8C', 'picture_file', ('a0',)),
    # N2 step 3: render states and Im2D (the RwDevice functions), the driver's blend/mip settings
    ('0897FA28', 'state_set', ('a0', 'a1')),
    ('0897FF78', 'state_get', ('a0', 'a1')),
    ('089845EC', 'im2d_line', ('a0', 'a1', 'a2', 'a3')),
    ('08984828', 'im2d_triangle', ('a0', 'a1', 'a2', 'a3', 't0')),
    ('089842C4', 'im2d_primitive', ('a0', 'a1', 'a2')),
    ('08984440', 'im2d_indexed', ('a0', 'a1', 'a2', 'a3', 't0')),
    ('0897F17C', 'blend_mode', ('a0', 'a1')),
    # N2 step 4: the render callback of the atomic and world sector pipelines (models, the world)
    ('0896B728', 'mesh_render', ('a0', 'a1', 'a2', 'a3')),
    ('089534A8', 'skin_render', ('a0', 'a1', 'a2', 'a3')),
    ('0894DF94', 'matfx_render', ('a0', 'a1', 'a2', 'a3')),
    ('08952074', 'matfx_skin_render', ('a0', 'a1', 'a2', 'a3')),
    # lights of a world sector (the sector pipeline's lighting callback; a model's: hot_a_native.c)
    ('0896F254', 'sector_lights', ('a0',)),
    # step 1 D1 (Im3D): RwIm3DTransform (+ the caller's return address), RenderIndexedPrimitive, RenderPrimitive, End
    ('0898B854', 'im3d_transform', ('a0', 'a1', 'a2', 'a3', 'ra')),
    ('0898BB50', 'im3d_indexed', ('a0', 'a1', 'a2')),
    ('0898BCC0', 'im3d_primitive', ('a0',)),
    ('0898B93C', 'im3d_end', ()),
    # step 1 blend: renderers 5 and 6 of the transparent list (the GE blend unit set directly, lost
    # under the driver): the boundary draws the atomic with the driver's own blend of an object
    ('088E1640', 'list_add', ('a0',)),
    ('088E16A8', 'list_fade', ('a0',)),
    # step 1 fog (vrw_game_fog.inc): the street's cloud fields, fog mask and composite through the driver
    ('08863E34', 'cloud_update', ('a0', 'a1')),
    ('088647AC', 'cloud_mask', ('a0',)),
    ('08864ED4', 'cloud_lit', ('a0',)),
    ('088EC20C', 'fog_composite', ('a0', 'a1', 'a2')),
    # vrw31: the room-load fade of the loading-screen thread (B27): the frame shown last, darkened, through the driver
    ('088F469C', 'load_fade1', ('a0',)),
    ('088F4460', 'load_fade2', ('a0',)),
    # vrw32: the game's CPU skin branch (more than 8 bones: the bosses): the palette by the game,
    # the vertices moved by the driver on the GPU (vrw_game_skin.inc)
    ('08952FFC', 'skin_vertices', ('a0', 'a1', 'a2')),
    # the map screen's picture: the paper and the tiles through the driver
    # (vrw_game_map.inc); x, y, zoom in the FPU registers
    ('0889B0D8', 'map_draw', ('f12', 'f13', 'f14')),
    # the room mirror (vrw_game_mirror.inc): its stencil mask (the glass into the stencil, no colour;
    # the reflection list then only there) and its lamp glint (k in f12, lamp, atomic; not drawn yet)
    ('08849058', 'mirror_mask', ()),
    ('088460B8', 'mirror_glint', ('f12', 'a0', 'a1')),
    # glare: the lamps' glare visibility (vrw_game_glare.inc): the probe answers from a GPU occlusion
    # test of the lamp's quad (the driver's Im3D draw), the clear forgets the slot's answers; slot in a1
    ('088EBF08', 'glare_probe', ('a1',)),
    ('088EC0E0', 'glare_clear', ('a1',)),
    # vrw60: the GE clear of the buffer in force (flags in a0; its callers'
    # buffers are the driver's own targets, cleared by the driver) and the copy of the PSP lamp
    # shadow map into RAM (the driver's lamp shadows do not use it): counted, nothing drawn
    ('0897ECBC', 'gu_clear', ('a0', 'ra')),
    ('088EBB54', 'lamp_readback', ()),
    # spot step (vrw_game_spot.inc; replaces the vrw33 spot and the F2 light map):
    # the game's lamps lit by the driver's spot light. Not run any more: the lamps' stencil volumes and
    # shadow compare, their PSP shadow maps, the shadows' smoothing (lamps_none); each lamp's light
    # (lamps_light) hands each lamp that is on to the driver
    ('08847EFC', 'lamps_none', ()),
    ('0884641C', 'lamps_none', ()),
    ('08848BE8', 'lamps_none', ()),
    ('08847100', 'lamps_light', ()),
]
WRAPPER = 'void psp_func_{f}(void) {{ PSP_ENTER(0x{f}u); r_v0 = (uint32_t)vrw_game_{name}({args}); }}'
DECL = 'int vrw_game_{name}({params});\n'

# vrw20: the game's own body runs (unchanged, its result in v0), then the
# boundary function is told what it did. RenderWare's resource entry allocator: v0 = the new
# entry (or 0), its data about to be written by the instancing that asked for it.
# vrw24: the instancing itself. 089681D4 (the generic atomic instance) and
# 089554F8 (the skin instance, chosen by 08953D04) reuse the atomic's entry when its size is the
# same and write its vertices again without 08994400: v0 = that entry (or 0).
AFTER = [
    ('08994400', 'res_new'),
    ('089681D4', 'res_changed'),
    ('089554F8', 'res_changed'),
]
AFTER_WRAPPER = 'void psp_func_{f}(void) {{ psp_body_{f}(0x{f}u); (void)vrw_game_{name}(r_v0); }}'
# the atomic pipeline's refresh 0896C14C (atomic, entry, header) is native already
# (prepare_atomic_refresh.py, run later); under SHO_VRW that script adds the same kind of call:
# whether the geometry was locked or has morph targets is read before the body, the entry is
# reported after it. Checked here: exactly once.
REFRESH_CALL = '(void)vrw_game_res_changed(vrw_entry);'

# vrw23: the game's draw buffer. sceGuDrawBufferList 089837A8 (psm, fbp,
# width) only writes GE words (the driver's sink): the boundary is told the buffer after the
# game's own code ran. Applied after prepare_ngu (build.py calls prepare_late), whose hook of the
# same function stays first.
LATE = [
    ('089837A8', 'draw_buffer', 'ngu_draw_buffer((int)r_a0, r_a1, r_a2); '),
]
LATE_WRAPPER = 'void psp_func_{f}(void) {{ const uint32_t vrw_fbp = r_a1; {pre}psp_body_{f}(0x{f}u); (void)vrw_game_{name}(vrw_fbp); }}'


# postfx (step 1): the frame's screen effects of the module
# 088E7740..088EA824 by the boundary (vrw_game_postfx.inc). The game's 088E7B68 (its flag tests and
# order) still calls them, and so do the other callers (088E7E90 / 088E9DEC brightness, 088E7F8C
# the loading thread's grain, 088671AC / 0885B170 the wave). Arguments: integer registers and f12
# (a float); the functions return nothing (v0 is not written). SHO_VRW_POSTFX=0: not replaced.
POSTFX = [
    ('088E8DB8', 'pfx_bloom', ('f12', 'a0', 'a1')),
    ('088E9F20', 'pfx_tone', ('a0', 'a1', 'a2')),
    ('088E74CC', 'pfx_shimmer', ('f12',)),
    ('088E99D0', 'pfx_multiply', ('f12', 'a0', 'a1')),
    ('088E9BC0', 'pfx_bright', ('f12', 'a0', 'a1')),
    ('088E9DEC', 'pfx_bright_area', ('f12', 'a0', 'a1', 'a2', 'a3', 't0')),
    ('088EA4D0', 'pfx_grain_always', ('f12', 'a0', 'a1', 'a2')),
    ('088EA824', 'pfx_grain', ('f12', 'a0', 'a1', 'a2')),
    ('088E9438', 'pfx_vignette', ('a0', 'a1', 'a2', 'a3')),
    ('088E7620', 'pfx_wave_begin', ('a0',)),
    ('088E76D8', 'pfx_wave_end', ('a0',)),
    ('088E79B8', 'pfx_label', ('a0',)),
    ('088E910C', 'pfx_grab', ('a0', 'a1', 'a2', 'a3', 't0')),
]
POSTFX_WRAPPER = 'void psp_func_{f}(void) {{ PSP_ENTER(0x{f}u); vrw_game_{name}({args}); }}'
POSTFX_DECL = 'void vrw_game_{name}({params});\n'


def postfx_on():
    import os
    return os.environ.get('SHO_VRW_POSTFX', '1') == '1'


def postfx_args(regs):
    return ', '.join('psp_cpu.f[12]' if r == 'f12' else 'r_' + r for r in regs)


def prepare_late(source):
    for f, name, pre in LATE:
        old = 'void psp_func_%s(void) { %spsp_body_%s(0x%su); }' % (f, pre, f, f)
        if old not in source:
            continue
        assert source.count(old) == 1
        at = source.index(old)
        source = source[:at] + DECL.format(name=name, params='uint32_t') + LATE_WRAPPER.format(f=f, name=name, pre=pre) + source[at + len(old):]
    return source


def prepare(source):
    for f, name, regs in TABLE:
        old = 'void psp_func_%s(void) { psp_body_%s(0x%su); }' % (f, f, f)
        if old not in source:
            continue   # in another batch file: replaced there (prepare_check counts all of them)
        assert source.count(old) == 1
        decl = DECL.format(name=name, params=', '.join('float' if r.startswith('f') else 'uint32_t' for r in regs) or 'void')
        new = WRAPPER.format(f=f, name=name, args=', '.join(('psp_cpu.f[%s]' % r[1:]) if r.startswith('f') else 'r_' + r for r in regs))
        at = source.index(old)
        source = source[:at] + decl + new + source[at + len(old):]
    for f, name, regs in (POSTFX if postfx_on() else []):
        old = 'void psp_func_%s(void) { psp_body_%s(0x%su); }' % (f, f, f)
        if old not in source:
            continue   # in another batch file
        assert source.count(old) == 1
        params = ', '.join('float' if r == 'f12' else 'uint32_t' for r in regs)
        at = source.index(old)
        source = source[:at] + POSTFX_DECL.format(name=name, params=params) + POSTFX_WRAPPER.format(f=f, name=name, args=postfx_args(regs)) + source[at + len(old):]
    for f, name in AFTER:
        old = 'void psp_func_%s(void) { psp_body_%s(0x%su); }' % (f, f, f)
        if old not in source:
            continue
        assert source.count(old) == 1
        new = AFTER_WRAPPER.format(f=f, name=name)
        at = source.index(old)
        source = source[:at] + DECL.format(name=name, params='uint32_t') + new + source[at + len(old):]
    return source


def prepare_check(sources):
    """Every function of TABLE replaced exactly once across the generated sources; the build fails otherwise."""
    for f, name, regs in TABLE:
        new = 'r_v0 = (uint32_t)vrw_game_%s(' % name
        hits = sum(s.count('void psp_func_%s(void) { PSP_ENTER(0x%su); %s' % (f, f, new)) for s in sources)
        if hits != 1:
            raise SystemExit('VRW_GEN: %s (%s) replaced %d times, expected 1' % (f, name, hits))
    for f, name in AFTER:
        new = AFTER_WRAPPER.format(f=f, name=name)
        hits = sum(s.count(new) for s in sources)
        if hits != 1:
            raise SystemExit('VRW_GEN: %s (%s) wrapped %d times, expected 1' % (f, name, hits))
    for f, name, pre in LATE:
        hits = sum(s.count(LATE_WRAPPER.format(f=f, name=name, pre=pre)) for s in sources)
        if hits != 1:
            raise SystemExit('VRW_GEN: %s (%s) wrapped after ngu %d times, expected 1' % (f, name, hits))
    for f, name, regs in (POSTFX if postfx_on() else []):
        hits = sum(s.count(POSTFX_WRAPPER.format(f=f, name=name, args=postfx_args(regs))) for s in sources)
        if hits != 1:
            raise SystemExit('VRW_GEN: postfx %s (%s) replaced %d times, expected 1' % (f, name, hits))
    hits = sum(s.count(REFRESH_CALL) for s in sources)
    if hits != 1:
        raise SystemExit('VRW_GEN: 0896C14C refresh call present %d times, expected 1 (SHO_ATOMIC_REFRESH_NATIVE must stay on)' % hits)
    print('VRW_GEN ok: %d driver functions replaced, %d + 1 + %d wrapped' % (len(TABLE), len(AFTER), len(LATE)), flush=True)
