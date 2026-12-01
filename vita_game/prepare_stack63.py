"""Replace only one straight-line stack slide; keep original code on refusal."""
def extract(source):
    a=source.index('    /* 08971854 ')
    b=source.index('    /* 089718CC ',a)
    original=source[a:b]
    assert original.count('psp_read_f32(')==8
    assert original.count('psp_read32(')==2
    assert original.count('psp_write32(')==10
    assert 'goto ' not in original and 'L_' not in original
    return a,b,original

def prepare(source):
    a,b,original=extract(source)
    return 'extern int sho_geometry_slide63(void);\n'+source[:a]+\
        '    if(!sho_geometry_slide63()){\n'+original+'    }\n'+source[b:]
