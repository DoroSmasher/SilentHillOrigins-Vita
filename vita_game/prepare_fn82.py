"""Claude 82 (diagnostic, SHO_FN82=1): time selected guest functions (fn82.c).

Wrap final generated public roots after native replacements. Interior entries
are unchanged. Native units are handled by prepare_fn82_native.py; persistent
thread lifetimes are omitted. 088DBFCC counts actual game iterations."""
FUNCTIONS = (
    # 83: frame driver 08881794 (called through a pointer) and its children
    '08881794', '08880834', '08974270', '088DC25C', '08974250',
    # children of the scene function 08880834
    '0887EA2C', '08880008', '08880230', '088EC20C', '08848B18', '088E7B68',
    # children of 08880008 (28.1 ms/frame inclusive in c83)
    '0898255C', '089655D0', '08965B9C', '0885D4F0', '08847EFC', '08847100', '0898B390',
    '0897ECBC', '088647AC',
    # 84: one level deeper in the RW dispatch and the second scene block
    '0895A32C', '08964A6C', '088E1034', '0895C9A0',
    # 87: world-sector tie sync internals and RwFreeList alloc/free (all callers)
    '08963DD8', '08963D88', '08963D08', '08964C24', '0895AB4C', '08993DD4', '089938A8',
    # 85: camera begin update -> RW dirty frame sync (08974270 5.3 ms/frame in c84)
    '089740D4', '08979DAC', '08979C3C', '08979AB8', '08979E28', '08979EB8',
    '0895A2E4', '0895BA38', '08973FAC', '0898C168', '08976CA0', '08979B98', '08974798',
    # 84: GU frame thread
    '089817CC',
    # pointer-called heavy functions from c82
    '089487AC', '08953FF4', '08952724', '08951530', '088640D0', '089962C8', '0896B728', '08864ED4',
    # 264: RW per-material GE command construction and the 10-17 sampler hot functions
    '08969034', '0896BCC8', '08965D24', '089534A8',
    '08863AF0', '08955BF0', '088DE724', '0896FA30', '088DD25C',
    '0886432C', # N3: sprite controller; slot 63 remains reserved for matrix105
)

# P2 iteration diagnosis: maintenance and scaled logic, including work outside
# the old render tree. Slots 63..68 retain their matrix/native ABI.
EXTRA_FUNCTIONS = ('088DBFCC','088DAD30','088B21A0','0889DD80','0884CD80',
 '0890D978','0890E530','088F54B8','0886C8A0','088DC644','088D7C00',
 '0892C280','088DBDD8','08913178','089DA878','089DA768','089DA7B0')

# 265: SHO_FN82_SET=rw -- children of the RW scene render (08880008 tree)
# and the pointer-called targets inside the world/object traversal.
import os as _os
if _os.environ.get('SHO_FN82_SET') == 'rw':
    FUNCTIONS = (
        '08881794', '08880834', '08880008', '08965B9C', '089655D0', '0895A32C', '089487AC',
        '08964A6C', '0896BCC8', '08953FF4', '08847EFC', '088647AC', '08880230', '088E1034',
        # 0895A32C subtree
        '0898C3C0', '0898FE00', '0898C3B4', '0898C170',
        # 089487AC subtree
        '0895C54C', '0895F0C4', '0895C9A0', '0895EF40', '0895E774', '0895F120', '0895FCCC', '0895F060',
        # 0896B728 children (atomic render callback; its loops are RW189 native)
        '0896ADC4', '0896C8B8', '0896AC54', '0898A1E8', '0898A92C', '0898A534', '0898A7E4',
        '0896F998', '0897E100', '08982C20', '08982C48', '08982C74', '0897037C', '0896A5E0',
        '0896A758', '0896A984', '0896AF54', '0896B174', '0896B44C', '0898A8EC',
        # 0896BCC8 / 089534A8 children (mesh and skinned mesh)
        '089675A4', '089675C0', '08967684', '0898255C', '08982578', '08982E6C', '089676A0',
        '08950E10', '08950CD4', '089827B0',
    )

# 266: SHO_FN82_SET=rw2 -- inside the atomic AllInOne node 0896E108
if _os.environ.get('SHO_FN82_SET') == 'rw2':
    FUNCTIONS = (
        '08880008', '0895A32C', '089487AC', '0896554C', '088E0B3C', '0896F36C', '0896E108',
        # node callbacks: reinstance check, lighting, render (via jalr below)
        '0896C14C', '0896C234', '0898D3B0', '0896E3E0', '08969EE8', '0896A2C0', '0895DAD0',
        '08969D9C', '08969E4C', '0896A09C', '0896A1F4', '0896A25C', '0895AB4C',
        # render callback 0896B728 children not yet timed
        '0896ADC4', '089962C8', '0898A534', '0898A3F4', '0898A99C', '0898AABC', '0898A1E8',
        '0898A92C', '0898A8EC', '0898A7E4', '0897E100', '0896F998', '08976CA0',
        # material path
        '089675A4', '089671D0', '08969D50', '08967684', '08967398', '088DE724', '088FD6B8',
        '088FFD04', '08901794', '089675C0', '08982D04', '08982DA0', '08982E10', '08982E48',
        # GU emitters and state table
        '08982E6C', '08982C74', '0898255C', '08982578', '089823C4', '0896AC54', '0896AB84',
        # sector path
        '08965438', '089621B8',
    )


# 86: object-sync callback sites of the RW frame sync (jalr through a pointer).
JALR_FUNCS = ('08979AB8', '08979B98', '08979C3C')
if _os.environ.get('SHO_FN82_SET') == 'rw':
    JALR_FUNCS = ('08965B9C', '08964A6C', '089655D0', '0898C3C0', '089487AC', '08880008')
if _os.environ.get('SHO_FN82_SET') == 'rw2':
    JALR_FUNCS = ('0896E108', '0896F36C', '088E0B3C', '0896C14C')

# N5: no matrix/scalar/allocation/ngu per-item scopes. These coarse guest
# boundaries distinguish flashlight work while leaving Claude's units alone.
if _os.environ.get('SHO_FN82_SET') == 'n5':
    FUNCTIONS = ('08881794','08880834','08880008','08880230','088647AC',
      '0886432C','088640D0','08863AF0','089655D0','08965B9C','0896B728',
      '0895A32C','089740D4','08979C3C','089487AC','08951530','088E1034',
      '088EC20C','0887EA2C','08847100','08953FF4','0896BCC8','089534A8',
      '0886490C','08864ED4','08863E34')
    JALR_FUNCS = ()


def prepare(source, found):
    here = False
    boundary='void psp_func_088DBFCC(void) { psp_body_088DBFCC(0x088DBFCCu); }'
    if boundary in source:
        assert source.count(boundary)==1
        source=source.replace(boundary,'void psp_func_088DBFCC(void) { sho82_game_frame(); SHO82_CALL(69, 0x088DBFCCu, psp_body_088DBFCC(0x088DBFCCu)); }')
        found.add('game_frame_boundary:088DBFCC');here=True
        found.add('088DBFCC')
    step_label='L_088DB318:'
    if step_label in source:
        assert source.count(step_label)==1
        source=source.replace(step_label,step_label+' sho82_frame_step(psp_cpu.f[20], psp_read_f32(r_s2), psp_read_f32(r_s2+4), psp_read_f32(r_s2+8));',1)
        found.add('frame_step_inputs:088DB318');here=True
    for a in JALR_FUNCS:
        old = f'psp_dispatch(_target); sho_prof_fn = 0x{a}u; }}'
        n = source.count(old)
        if n:
            found.add('jalr:' + a); here = True
            source = source.replace(old, f'SHO86_JALR(_target); sho_prof_fn = 0x{a}u; }}')
    for slot, a in list(enumerate(FUNCTIONS))+[(69+i,a) for i,a in enumerate(EXTRA_FUNCTIONS) if i]:
        if a in ('088DD25C','088DC25C'):continue # persistent thread lifetime, not a frame subtree
        old = f'void psp_func_{a}(void) {{ psp_body_{a}(0x{a}u); }}'
        if old in source:
            assert source.count(old) == 1, a
            found.add(a); here = True
            source = source.replace(old, f'void psp_func_{a}(void) {{ SHO82_CALL({slot}, 0x{a}u, psp_body_{a}(0x{a}u)); }}')
        else:
            # Native roots generated by 303/306/307/308 have full bodies.
            # Keep them, including early returns; only add a cleanup scope.
            import re
            pattern=rf'\bvoid psp_func_{a}\(void\)\s*\{{'
            matches=list(re.finditer(pattern,source));assert len(matches)<=1,a
            if matches:
                at=matches[0].end();source=source[:at]+f'\n /* FN82_FINAL_ENTRY */ SHO82_SCOPE({slot},0x{a}u);\n'+source[at:]
                found.add(a);here=True
    if here:
        source = '#include "fn82.h"\n' + source
    return source
