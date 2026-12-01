"""bug8 (B8): native 0898A000 (raster swizzle), 08988544 (RwRasterSetFromImage,
32-bit image -> 8888) and 08915D68 (UI JPEG -> RwImage); see rw_raster_native.inc.
The .inc is pasted right before each hooked wrapper (it is include-guarded),
so it lands in whichever split_lean part holds that function. Applied to
every batch; a batch without the wrappers is returned unchanged."""
from pathlib import Path

WRAPPERS = {
    'void psp_func_0898A000(void) { psp_body_0898A000(0x0898A000u); }':
        'void psp_func_0898A000(void) { const uint64_t t0 = sho_uir_now_us(); sho_prof_fn = 0x0898A000u; '
        'if (uir_swizzle()) { uir_count(0, t0); return; } psp_body_0898A000(0x0898A000u); uir_count(1, t0); }',
    'void psp_func_08988544(void) { psp_body_08988544(0x08988544u); }':
        'void psp_func_08988544(void) { const uint64_t t0 = sho_uir_now_us(); sho_prof_fn = 0x08988544u; '
        'if (uir_convert()) { uir_count(2, t0); return; } psp_body_08988544(0x08988544u); uir_count(3, t0); }',
    'void psp_func_08915D68(void) { psp_body_08915D68(0x08915D68u); }':
        'static void uir_orig_08915D68(void) { psp_body_08915D68(0x08915D68u); }\n'
        'void psp_func_08915D68(void) { uir_jpeg_wrapper(uir_orig_08915D68); }',
}


def prepare(source):
    hits = [w for w in WRAPPERS if w in source]
    if not hits:
        return source
    inc = (Path(__file__).resolve().parent / 'rw_raster_native.inc').read_text(encoding='utf-8')
    for w in hits:
        assert source.count(w) == 1, w
        source = source.replace(w, inc + '\n' + WRAPPERS[w])
    return source
