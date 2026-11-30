"""Route the complete A1 native tree after the C309 transforms.

Keep original bodies/interior entries as explicit references; registrations,
direct calls and animation format vtables retain public psp_func_* symbols.
"""
from pathlib import Path
import re

_SOURCE=Path(__file__).parent/'animation_a1.c'
_LIST=Path(__file__).parent/'animation_a1_targets.txt'   # builder (2026-11-25): the players' pack has the list, not the C file
TARGETS=tuple(re.findall(r'^void psp_func_([0-9A-F]{8})\(void\)',_SOURCE.read_text(),re.M)) if _SOURCE.is_file() else \
        tuple(_LIST.read_text().split())

def prepare(source):
    for address in TARGETS:
        pattern=r'\bvoid psp_func_'+address+r'\(void\)\s*\{'
        matches=list(re.finditer(pattern,source))
        if not matches:continue
        assert len(matches)==1,address
        source=re.sub(pattern,f'void a1_reference_{address}(void) {{',source,count=1)
    return source
