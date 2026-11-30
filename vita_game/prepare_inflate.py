"""Lift only the proven integer leaf into local registers, with checked RAM access."""
from pathlib import Path
import re

def prepare(root,out):
 import os   # builder: the game's code made from the player's image (SHO_GAME_CODE)
 source=(Path(os.environ.get('SHO_GAME_CODE',str(root/'bringup')))/'generated/batch-028.c').read_text()
 start=source.index('static void psp_body_08939A5C(')
 end=source.index('\nvoid psp_func_08939A5C(',start)
 body=source[start:end]
 assert not re.search(r'\b(?:psp_dispatch|psp_func_|psp_hle_call|psp_syscall)',body)
 assert set(re.findall(r'\b(psp_\w+)\(',body)) <= {'psp_body_08939A5C','psp_read8','psp_read16','psp_read32','psp_write8','psp_write16','psp_write32','psp_sll','psp_srl','psp_sra','psp_sltu'}
 body=body.replace('static void psp_body_08939A5C(uint32_t _entry) {','static void sho_inflate_lift(sho_ram_lease *lease) {\n uint32_t regs[32]; memcpy(regs,psp_cpu.r,sizeof regs); uint32_t pc=psp_cpu.pc; uint32_t _entry=0x08939A5Cu;')
 body=re.sub(r'PSP_(?:ENTER|MARK|LOOP|SP_CHECK)\([^;]*\);',';',body)
 body=body.replace('PSP_SP_ENTER();',';')
 body=re.sub(r'origins_probe_tick\(0x[0-9A-F]+u\);',';',body)
 body=body.replace('psp_cpu.pc','pc')
 # Correct the initial PC assignment after replacing the body references.
 body=body.replace('uint32_t pc=pc;','uint32_t pc=psp_cpu.pc;')
 names=['zero','at','v0','v1','a0','a1','a2','a3','t0','t1','t2','t3','t4','t5','t6','t7','s0','s1','s2','s3','s4','s5','s6','s7','t8','t9','k0','k1','gp','sp','fp','ra']
 for i,n in enumerate(names):body=re.sub(r'\br_'+n+r'\b',f'regs[{i}]',body)
 for bits in [8,16,32]:
  body=body.replace(f'psp_read{bits}(',f'sho_read{bits}(lease,regs,pc,')
  body=body.replace(f'psp_write{bits}(',f'sho_write{bits}(lease,regs,pc,')
 body=body.replace('return;','memcpy(psp_cpu.r,regs,sizeof regs); psp_cpu.pc=pc; return;')
 body=body.replace('if (_c) ;','if (_c) {}').replace('(regs[0] == regs[0])','1')
 text='#include "inflate_access.h"\n'+body+'\n'
 (out/'inflate-lift.inc').write_text(text)
 # builder (2026-11-25): the same function as its own unit, built on the player's PC (inflate_fast.c ships prebuilt)
 assert text.count('static void sho_inflate_lift(')==1
 unit='#include <psprecomp/dispatch.h>'+chr(10)+'#include <psprecomp/os.h>'+chr(10)+'#include "memory_lease.h"'+chr(10)+text.replace('static void sho_inflate_lift(','void sho_inflate_lift(')
 if not (out/'inflate_lift.c').exists() or (out/'inflate_lift.c').read_text()!=unit:(out/'inflate_lift.c').write_text(unit)
 return text
