"""Claude (01.05-c2): route two leaf guest functions to claude_leaf.c.

The generated definitions stay, renamed to sho_leaf_ref_*; claude_leaf.c
defines psp_func_088F9454 / psp_func_088DE630 (native, or the reference when
sho_leaf_on is 0). Declarations, direct calls and psp_register entries keep
the psp_func_* name and so reach the native function. Interior entries
(psp_at_*) still call the generated body."""
# 08995EEC/089962C8 (Claude 88, xform88.c) are no longer routed: Sol's 02.05
# native_point_transform (prepare_region136.py) owns 08995EEC.
LEAVES = ('088F9454', '088DE630', '08863AF0', '0886432C', '0886490C')


def prepare(source):
    for a in LEAVES:
        old = f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
        if old in source:
            assert source.count(old) == 1, a
            source = source.replace(old, f'void sho_leaf_ref_{a}(void) {{ psp_body_{a}(0x{a}u); }}')
    return source
