"""Replace only entry of ordered native render-record replay; labels remain."""
def prepare(source):
    entry='void psp_func_08965D24(void) { psp_body_08965D24(0x08965D24u); }'
    if entry not in source:return source
    assert source.count(entry)==1
    return source.replace(entry,'extern int sho_rw115_try(void);\nvoid psp_func_08965D24(void) { if(!sho_rw115_try())psp_body_08965D24(0x08965D24u); }')

def native_source(source):
    # Reuse Claude's proven read window, not slower out-of-line RAM reads.
    # Take the definition from its owner rather than fork another helper.
    from prepare_claude_sp import HELPERS,R32,RF
    anchor='#include <stdio.h>'
    assert source.count(anchor)==1
    source=R32.sub('sho_sp_r32(',RF.sub('sho_sp_rf(',source))
    return source.replace(anchor,anchor+'\n#include <string.h>\n'+HELPERS)
