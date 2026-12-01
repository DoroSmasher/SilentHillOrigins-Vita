"""Keep an original control body and compare it with explicit native helper ABI."""
from prepare_local84 import prepare as local84,extract

def prepare(source):
    a,b,old=extract(source)
    candidate=local84(source)
    start=candidate.index('extern int sho_mem_read_ok, sho_mem_write_ok;',a)
    end=candidate.index('\n#undef SHO84_psp_write_f32',start)+len('\n#undef SHO84_psp_write_f32')
    body=candidate[start:end]
    before='#define SHO84_sho_geometry_classify(...) ({ SHO84_SAVE(); sho_geometry_classify(__VA_ARGS__); SHO84_LOAD(); (void)0; })'
    assert body.count(before)==1
    body=body.replace(before,'#define SHO84_sho_geometry_classify(...) sho_geometry_classify(__VA_ARGS__)')
    before='#define SHO84_sho_geometry_slide63(...) ({ SHO84_SAVE(); int result84 = sho_geometry_slide63(__VA_ARGS__); SHO84_LOAD(); result84; })'
    assert body.count(before)==1
    # The seven slots are a0,a1,a2,a3,sp,t0,t1 (sorted by local84 transform).
    after='#define SHO84_sho_geometry_slide63(...) ({ uint32_t output85[5]; int result84=sho_geometry_slide85(local84_regs[4],output85); if(result84){local84_regs[0]=output85[0];local84_regs[1]=output85[1];local84_regs[2]=output85[2];local84_regs[3]=output85[3];local84_regs[5]=output85[4];} result84; })'
    body=body.replace(before,after)
    body=body.replace('SHO84','SHO85').replace('local84','local85')
    body=body.replace('static void psp_body_08971324','static __attribute__((noinline)) void psp_local85_body_08971324')
    body=body.replace('{ r_a0 = values84[0];','{ sho_local85_save_calls++; r_a0 = values84[0];')
    body=body.replace('{ values84[0] = r_a0;','{ sho_local85_load_calls++; values84[0] = r_a0;')
    assert body.count('sho_local85_save_calls++')==1 and body.count('sho_local85_load_calls++')==1
    old=old.replace('static void psp_body_08971324','static __attribute__((noinline)) void psp_reference85_body_08971324')
    wrapper='''
__attribute__((noinline))
static void psp_body_08971324(uint32_t _entry) {
    unsigned mode85=sho_local85_mode;
    uint64_t start85=sho_local85_enter(mode85);
    if(mode85) psp_local85_body_08971324(_entry);
    else psp_reference85_body_08971324(_entry);
    sho_local85_leave(mode85,start85);
}
'''
    return source[:a]+'#include "local85.h"\n'+old+'\n'+body+'\n'+wrapper+source[b:]
