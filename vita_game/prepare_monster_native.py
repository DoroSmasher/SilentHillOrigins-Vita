"""s4: native monster update (monster/monster_native.inc) behind the narrow boundary
sho_monster_io.h (adapters in monster_io.inc).

The three files are pasted, in that order, before the wrapper of the
character update 08826D94: a plain enemy is updated natively, every other
character runs the generated body. The wrappers of the replaced enemy
handlers 0882C4B4 (alive), 0882BE48 (turning) and 0882A748 (spawning) count
their guest entries for the PERF MONSTER line (they should stay ~0 while the
native update runs). SHO_MONSTER_NATIVE=0 at build time compiles the
fallback only; at run time the same variable switches the native path off.

s4b: world_collision.inc answers the segment query 0892DA48 from a host copy
of the level collision mesh (SHO_WCOL_NATIVE, build and run time).

s5: the AI director for plain enemies (monster/navmesh.inc + ai_director.inc,
pasted with the boundary header before the wrapper of the director tick
088A9410). The wrapper of the brain's state switch 088A6B90 asks the native
director first. The wrappers of the chase 088A8848 and attack 088A8D64
steering and of the navmesh walk 088B0A6C (now answered by the director's host
mesh through sho_nav_move) count their guest entries (PERF AIDIR; ~0 while the
native director runs). SHO_AIDIR_NATIVE=0 at build time leaves the game's director; at run time
the same variable or "0" in ux0:data/sho_native/aidir.txt does.

s4c: monster/charctl_native.inc is the plain enemies' character controller in
place of 08826FEC / 08825FC4 (SHO_CHARCTL_NATIVE=0 at build time compiles the
game's path only; at run time the same variable or "0" in
ux0:data/sho_native/charctl.txt). The wrappers of 08826FEC and 08825FC4 count
their entries for plain enemies (PERF CHARCTL guest_8826FEC / guest_8825FC4)."""
import os
from pathlib import Path
HERE = Path(__file__).resolve().parent


def _wrap(addr):
    return 'void psp_func_%s(void) { psp_body_%s(0x%su); }' % (addr, addr, addr)


def prepare(source):
    if os.environ.get('SHO_MONSTER_NATIVE', '1') != '0':
        w = _wrap('08826D94')
        if w in source:
            assert source.count(w) == 1
            inc = ''.join((HERE / 'monster' / n).read_text(encoding='utf-8') + '\n'
                          for n in ('sho_monster_io.h', 'monster_io.inc', 'charctl_native.inc', 'monster_native.inc'))
            if os.environ.get('SHO_CHARCTL_NATIVE', '1') == '0':
                inc = '#define SHO_CHARCTL_BUILD_OFF 1\n' + inc
            mc = os.environ.get('SHO_CHARS_MC', '1') != '0'   # vrw188 chars_mc: defer the plain enemies to the parallel phase
            source = source.replace(w, inc + ('int sho_chars_mc_defer(uint32_t, float);\n' if mc else '') +
                                    'void psp_func_08826D94(void) { PSP_ENTER(0x08826D94u); ' +
                                    ('if (sho_chars_mc_defer(r_a0, psp_cpu.f[12])) return; ' if mc else '') +
                                    'if (sho_mon_tick()) return; psp_body_08826D94(0x08826D94u); }')
        for i, addr in enumerate(('0882C4B4', '0882BE48', '0882A748')):
            w = _wrap(addr)
            if w in source:
                assert source.count(w) == 1
                source = source.replace(w, 'void psp_func_%s(void) { extern uint64_t sho_mon_guest_calls[3]; sho_mon_guest_calls[%d]++; '
                                        'psp_body_%s(0x%su); }' % (addr, i, addr, addr))
        for i, addr in enumerate(('08826FEC', '08825FC4')):
            w = _wrap(addr)
            if w in source:
                assert source.count(w) == 1
                source = source.replace(w, 'void psp_func_%s(void) { extern uint64_t sho_cc_guest_calls[2]; '
                                        'if (psp_read32(r_a0 + 0x3Cu) == 0x08CFAFE0u) sho_cc_guest_calls[%d]++; '
                                        'psp_body_%s(0x%su); }' % (addr, i, addr, addr))
    if os.environ.get('SHO_WCOL_NATIVE', '1') != '0':
        # s4b: world-collision segment query 0892DA48 on host data (monster/world_collision.inc).
        w = _wrap('0892DA48')
        if w in source:
            assert source.count(w) == 1
            inc = ''.join((HERE / 'monster' / n).read_text(encoding='utf-8') + '\n'
                          for n in ('sho_monster_io.h', 'world_collision.inc'))
            if os.environ.get('SHO_BENCH_REC') == '1':   # rec1: the F3 recorder sees every game query (sho_rec_sim.c PH_QUERY)
                source = source.replace(w, inc + '\nextern void (*sho_rec_query_hook)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);\n'
                                        'void psp_func_0892DA48(void) { PSP_ENTER(0x0892DA48u); const uint32_t q0 = r_a0, q1 = r_a1, q2 = r_a2, q3 = r_a3; '
                                        'if (!sho_wcol_query()) psp_body_0892DA48(0x0892DA48u); '
                                        'if (sho_rec_query_hook) sho_rec_query_hook(q0, q1, q2, q3, r_v0); }')
            else:
                source = source.replace(w, inc + '\nvoid psp_func_0892DA48(void) { PSP_ENTER(0x0892DA48u); if (sho_wcol_query()) return; '
                                        'psp_body_0892DA48(0x0892DA48u); }')
        for i, addr in enumerate(('0892D318', '0892D7E0')):
            w = _wrap(addr)
            if w in source:
                assert source.count(w) == 1
                source = source.replace(w, 'void psp_func_%s(void) { extern uint64_t sho_wcol_guest_calls[2]; sho_wcol_guest_calls[%d]++; '
                                        'psp_body_%s(0x%su); }' % (addr, i, addr, addr))
    if os.environ.get('SHO_AIDIR_NATIVE', '1') != '0' and os.environ.get('SHO_MONSTER_NATIVE', '1') != '0':
        # s5: native AI director (monster/ai_director.inc) in place of 088A9410 for plain enemies.
        w = _wrap('088A9410')
        if w in source:
            assert source.count(w) == 1
            inc = ''.join((HERE / 'monster' / n).read_text(encoding='utf-8') + '\n'
                          for n in ('sho_monster_io.h', 'navmesh.inc', 'ai_director.inc'))
            inc += '\nint sho_aidir_nav_ready(void){ return aid_on() && aid_nav_current(); }\n'   # vrw188 chars_mc
            source = source.replace(w, inc + 'void psp_func_088A9410(void) { PSP_ENTER(0x088A9410u); const int r = sho_aidir_tick(); if (r == 1) return; '
                                    'psp_body_088A9410(0x088A9410u); if (r == 2) sho_aidir_tick_restore(); }')
        w = _wrap('088A6B90')
        if w in source:
            assert source.count(w) == 1
            source = source.replace(w, 'void psp_func_088A6B90(void) { extern int sho_aidir_state_hook(void); if (sho_aidir_state_hook()) return; '
                                    'psp_body_088A6B90(0x088A6B90u); }')
        for i, addr in ((1, '088A8848'), (2, '088A8D64'), (4, '088B0A6C')):
            w = _wrap(addr)
            if w in source:
                assert source.count(w) == 1
                source = source.replace(w, 'void psp_func_%s(void) { extern uint64_t sho_aidir_guest_calls[5]; sho_aidir_guest_calls[%d]++; '
                                        'psp_body_%s(0x%su); }' % (addr, i, addr, addr))
    return source
