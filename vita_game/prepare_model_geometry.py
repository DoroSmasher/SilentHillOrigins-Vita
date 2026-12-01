"""Route the ordinary skinned entry to semantic C after NGU installs its header.

Keep the existing header recorder and all continuation entries. The old body
remains reachable by its original interior addresses, not by the ordinary path.
"""


def prepare(source):
    dispatch_old='psp_body_08952790(0x08952790u);'
    if dispatch_old in source:
        assert source.count(dispatch_old)==1
        source='void sho_render_model_geometry_native(void);\n'+source.replace(dispatch_old,'sho_render_model_geometry_native();',1)
    static_old='psp_body_0896B728(0x0896B728u);'
    if static_old in source:
        assert source.count(static_old)==1
        # Replace only the ordinary call, preserving the installed rw184 scope.
        source='void sho_render_static_model_native(void);\n'+source.replace(static_old,'sho_render_static_model_native();',1)
    old='if(!sho_mesh117_try())psp_body_089534A8(0x089534A8u);'
    if old not in source:
        return source
    assert source.count(old)==1
    assert 'ngu_rw_mesh_header(r_a3); '+old in source, 'NGU header must precede semantic entry'
    return 'void sho_render_skinned_model_native(void);\n'+source.replace(old,'sho_render_skinned_model_native();',1)
