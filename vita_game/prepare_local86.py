"""Permit non-observing module accesses and count remaining snapshot reasons."""
from prepare_local85 import prepare as local85


GUARD_DEF = '''
static __attribute__((noinline)) int sho_local86_memory_ok(uint32_t address,unsigned bytes,int write,const uint32_t region[2]) {
 uint32_t a=address&PSP_ADDR_MASK,base=region[0],size=region[1],off=a-base;
 if(!(write?sho_mem_write_ok:sho_mem_read_ok))return 0;
 if(off<size)return size>=bytes&&off<=size-bytes;
 return a-PSP_RAM_BASE<=PSP_RAM_SIZE-bytes&&(!size||a>=base||base-a>=bytes);
}
'''


def prepare(source):
    result = local85(source).replace('#include "local85.h"', '#include "local86.h"')
    lines = result.splitlines()
    guards = [i for i, line in enumerate(lines) if line.startswith('#define SHO85_RAM')]
    assert len(guards) == 1
    # A complete access must lie either inside the module or inside main RAM
    # without crossing the module boundary. Keep using the actual memory runtime
    # for reads/writes, including its module table and all write stamps.
    lines[guards[0]] = GUARD_DEF + '#define SHO85_RAM(a,n,w) sho_local86_memory_ok(a,n,w,module86_region)'
    lines.insert(guards[0], '#define SHO85_SAVE86(k) do { sho_local86_reasons[k]++; SHO85_SAVE(); } while(0)')
    # Categorize only boundaries that are actually taken, avoiding per-access
    # counters in the accepted fast path. A scalar/vector rejected access also
    # records the reason for rejecting it; these extra counters are nested.
    for i, line in enumerate(lines):
        if line.startswith('#define SHO85_psp_read'):
            line = line.replace('SHO85_SAVE();', 'SHO85_SAVE86(0); sho_local86_reject(address84,' + ('2' if 'read16' in line else '4') + ',0,module84_base,module84_size);')
        elif line.startswith('#define SHO85_psp_write'):
            line = line.replace('SHO85_SAVE();', 'SHO85_SAVE86(1); sho_local86_reject(address84,' + ('2' if 'write16' in line else '4') + ',1,module84_base,module84_size);')
        elif line.startswith('#define SHO85_psp_lv_q'):
            line = line.replace('SHO85_SAVE();', 'SHO85_SAVE86(2); sho_local86_reject(address84&~15u,16,0,module84_base,module84_size);')
        elif line.startswith('#define SHO85_psp_func_') or line.startswith('#define SHO85_psp_unimplemented'):
            line = line.replace('SHO85_SAVE();', 'SHO85_SAVE86(3);')
        elif line.startswith('#define SHO85_LOOP'):
            line = line.replace('SHO85_SAVE();', 'SHO85_SAVE86(4);')
        elif line.strip().startswith('SHO85_SAVE();'):
            line = line.replace('SHO85_SAVE();', 'SHO85_SAVE86(5);')
        # Original memory macro had a one-statement if; keep all diagnostic
        # operations inside it after adding the second statement.
        if line.startswith('#define SHO85_psp_') and 'sho_local86_reject' in line:
            line = line.replace('if(__builtin_expect(slow84,0)) SHO85_SAVE86', 'if(__builtin_expect(slow84,0)) { SHO85_SAVE86')
            line = line.replace('module84_size); psp_', 'module84_size); } psp_')
            line = line.replace('module84_size); float result84', 'module84_size); } float result84')
            line = line.replace('module84_size); uint32_t result84', 'module84_size); } uint32_t result84')
            line = line.replace('module84_size); uint16_t result84', 'module84_size); } uint16_t result84')
        lines[i] = line
    result = '\n'.join(lines) + '\n'
    result = result.replace('SHO85_SAVE(); return;', 'SHO85_SAVE86(5); return;')
    result = result.replace('module84_base, module84_size,', 'module86_region[2],')
    result = result.replace('module84_base','module86_region[0]').replace('module84_size','module86_region[1]')
    result = result.replace('#undef SHO85_SAVE', '#undef SHO85_SAVE86\n#undef SHO85_SAVE', 1)
    assert result.count('#define SHO85_SAVE86') == 1
    return result
