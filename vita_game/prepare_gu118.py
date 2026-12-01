"""Replace only the two entry emission blocks, retaining original HLE tail.

The bone/draw command bytes remain guest-visible and ordered. Interior guest
continuations never enter the native producer. This is not a direct GXM path.
"""
def prepare(source):
    if 'static void psp_body_089827B0(' not in source:
        return source
    for name,stop,helper in [('089827B0','PSP_SP_CHECK(0x089828A4u);','bone'),
                             ('08982E6C','/* 08982EE0  lw','draw')]:
        start=source.index('static void psp_body_'+name+'(')
        end=source.index('\n/* ---------------------------------------------------------------',start)
        body=source[start:end]
        label='L_'+name+': ;'
        assert body.count(label)==1
        body=body.replace(label,label+f'\n    if(sho_gu118_{helper}())goto L_gu118_{helper};',1)
        pos=body.index(stop)
        # Preserve indentation and the original epilogue / stall-update code.
        line=body.rfind('\n',0,pos)+1
        body=body[:line]+f'L_gu118_{helper}: ;\n'+body[line:]
        source=source[:start]+body+source[end:]
    return 'extern int sho_gu118_bone(void),sho_gu118_draw(void);\n'+source
