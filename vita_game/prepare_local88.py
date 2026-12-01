"""Pin the proven fused game body; use the 32-frame mode for geometry A/B only."""
from prepare_local87 import prepare as local87

def prepare(source):
    result=local87(source)
    before='unsigned mode85=sho_local85_mode;'
    assert result.count(before)==1
    result=result.replace('#include "local87.h"','#include "local88.h"').replace(before,'unsigned mode85=sho_local88_game_mode; /* 00.88: geometry-only A/B */')
    entry='void psp_func_08971324(void) { psp_body_08971324(0x08971324u); }'
    assert result.count(entry)==1
    return result.replace(entry,'extern int sho_early101_try(void);\nvoid psp_func_08971324(void) { if(!sho_early101_try()) psp_body_08971324(0x08971324u); }')
