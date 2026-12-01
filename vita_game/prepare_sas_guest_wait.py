"""Media Engine SAS: in-place sources, private result, native guest wait."""
from pathlib import Path
from prepare_sas_async import prepare as staged
ROOT=Path(__file__).resolve().parent

def prepare(source):
    return staged(source,(ROOT/'sas_mt118.inc').read_text(encoding='utf-8'),
                  (ROOT/'sas_guest_wait.inc').read_text(encoding='utf-8'),guest_wait=True)

def memory(source):
    # The worker borrows RAM sources. Lifetime changes must join first. There
    # are deliberately no per-access guards or changes to inline RAM flags.
    for signature in ['int psp_mem_init(void) {','void psp_mem_free(void) {',
                      'int psp_mem_map_module(uint32_t base, uint32_t size) {']:
        assert source.count(signature)==1
        source=source.replace(signature,signature+'sas_async_barrier(SAS_BARRIER_RESET);')
    return '#include "sas_async.h"\n'+source
