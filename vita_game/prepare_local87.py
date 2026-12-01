"""Replace guard+access with a single fused fast operation; keep slow fallback."""
from prepare_local86 import prepare as local86, GUARD_DEF


def prepare(source):
    result = local86(source).replace('#include "local86.h"', '#include "local87.h"')
    assert result.count(GUARD_DEF) == 1
    result = result.replace(GUARD_DEF, '')
    lines = result.splitlines()
    for i, line in enumerate(lines):
        if line.startswith('#define SHO85_psp_read'):
            name = line.split('(', 1)[0].split()[-1]
            kind = 'uint16_t' if 'read16' in name else 'float' if 'f32' in name else 'uint32_t'
            width = 2 if kind == 'uint16_t' else 4
            convert = 'psp_bits_to_f32((uint32_t)fused87)' if kind == 'float' else f'({kind})fused87'
            slow = name.replace('SHO85_', '')
            lines[i] = f'#define {name}(a) ({{ uint32_t address84=(a); uint64_t fused87=sho_read{width*8}_87(address84); {kind} result84={convert}; if(__builtin_expect(!(fused87>>32),0)){{ SHO85_SAVE86(0); sho_local86_reject(address84,{width},0,module86_region[0],module86_region[1]); result84={slow}(address84); SHO85_LOAD(); }} result84; }})'
        elif line.startswith('#define SHO85_psp_write'):
            name = line.split('(', 1)[0].split()[-1]
            width = 2 if 'write16' in name else 4
            value = 'psp_f32_to_bits(value84)' if 'f32' in name else 'value84'
            slow = name.replace('SHO85_', '')
            lines[i] = f'#define {name}(a,v) ({{ uint32_t address84=(a); __auto_type value84=(v); if(__builtin_expect(!sho_write{width*8}_87(address84,{value}),0)){{ SHO85_SAVE86(1); sho_local86_reject(address84,{width},1,module86_region[0],module86_region[1]); {slow}(address84,value84); SHO85_LOAD(); }} (void)0; }})'
        elif line.startswith('#define SHO85_psp_lv_q'):
            lines[i] = '#define SHO85_psp_lv_q(v,a) ({ uint32_t address84=(a),vector84=(v); if(__builtin_expect(!sho_lv_q87(vector84,address84),0)){ SHO85_SAVE86(2); sho_local86_reject(address84&~15u,16,0,module86_region[0],module86_region[1]); psp_lv_q(vector84,address84); SHO85_LOAD(); } (void)0; })'
        elif line.startswith('#define SHO85_RAM'):
            lines[i] = ''
    result = '\n'.join(lines) + '\n'
    assert 'sho_local86_memory_ok' not in result
    assert 'sho_read32_87' in result and 'sho_lv_q87' in result
    return result
