"""Order map events after activation only for explicit debug-reset transitions."""
def debug(body):
    anchor='origins_debug_initialize_story_conditions();'
    assert body.count(anchor)==1
    return '#include "debug_map_activation.h"\n'+body.replace(anchor,anchor+'\n   sho_debug_map_arm();')

def prepare(source):
    hooks={
        '0887E660':'int entered=sho_debug_map_begin(); psp_body_0887E660(0x0887E660u); sho_debug_map_end(entered);',
        '08891CFC':'if(!sho_debug_map_defer(r_a0,r_a1)) psp_body_08891CFC(0x08891CFCu);',
        '0889061C':'sho_debug_map_destroy(r_a0); psp_body_0889061C(0x0889061Cu);',
    }
    changed=False
    for address,replacement in hooks.items():
        old=f'void psp_func_{address}(void) {{ psp_body_{address}(0x{address}u); }}'
        if old in source:
            assert source.count(old)==1
            source=source.replace(old,f'void psp_func_{address}(void) {{ {replacement} }}');changed=True
    return '#include "debug_map_activation.h"\n'+source if changed else source
