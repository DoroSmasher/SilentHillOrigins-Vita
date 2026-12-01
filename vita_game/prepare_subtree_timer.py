"""P68 (Claude, 2026-10-31, diagnostic): wall-clock buckets for the game's
big subtrees (device-weighted-call-tree map), so the next native work is
chosen by measured ms. The final definition of each listed psp_func (the
generated wrapper or a native replacement) is renamed and wrapped; guest code
inside counts to the subtree's bucket (ngu_subtree_swap, ngu.c), exclusive of
nested timed subtrees and of the native ngu phases."""
import re

SUBTREES = {
    '0896554C': 0x40, '0896E108': 0x41, '0896B728': 0x42, '08979C3C': 0x43,
    '0886432C': 0x44, '08863AF0': 0x45, '089487AC': 0x46, '08971324': 0x47,
    '0896AC54': 0x48, '08951530': 0x49, '089534A8': 0x4A, '0896E3E0': 0x4B,
    '08955BF0': 0x4C,
    # P70: the levels above them, toward the main loop, and the GE/display waits.
    '088DD520': 0x60, '088DD25C': 0x61, '088DC644': 0x62, '088DC508': 0x63,
    '08846984': 0x64, '0884641C': 0x65, '089655D0': 0x66, '08863E34': 0x67,
    '088640D0': 0x68, '0897468C': 0x69, '089740D4': 0x6A, '08979DAC': 0x6B,
    '08982FCC': 0x6C, '089817CC': 0x6D,
    # P72: the main loop's three children (088DD25C).
    '088DCEF4': 0x70, '088DB48C': 0x71, '088DBFCC': 0x72,
    # P73: the render function's children (088DBFCC).
    '0890D978': 0x73, '088D7A6C': 0x74, '088DAD30': 0x75, '088F54B8': 0x76, '0886C8A0': 0x77,
    '088D7C00': 0x78, '0892C280': 0x79, '088DBDD8': 0x7A, '08913178': 0x7B,
    # P74: the game tick's (088DAD30) direct children.
    '088B21A0': 0x7C, '0884CD80': 0x7D, '0889DD80': 0x7E, '0890E530': 0x7F,
    '0890E4A4': 0x5A, '088DAA94': 0x5B, '088DB798': 0x5C, '088DCE7C': 0x5D,
    '0893D8F4': 0x5E, '08911CA8': 0x5F,
    # P82: the flashlight loop (now light_native.c) and each of its calls.
    '08880834': 0x30, '0887EA2C': 0x32, '088DC25C': 0x33, '0887FC84': 0x34,
    '08880008': 0x35, '0887FC08': 0x36, '08880230': 0x37, '088EC20C': 0x38, '08848B18': 0x39,
    '088E7B68': 0x3A, '0894EEC8': 0x3C, '08964758': 0x3D,
    # P83: the calls inside 08880008 and 08880230 (089655D0 0x66, 088EC20C 0x38 above)
    '0887FB5C': 0x2A, '0898255C': 0x2B, '08965B9C': 0x2C, '0885D4F0': 0x2D, '08848BD4': 0x2E,
    '08847EFC': 0x2F, '08847100': 0x4D, '0898B390': 0x4E, '0887FBDC': 0x4F, '089839D0': 0x53,
    '0897ECBC': 0x54, '08983C38': 0x55, '088E0E88': 0x56, '088647AC': 0x57, '088E1034': 0x58,
    '08864ED4': 0x59,
    # P82: the light sector linking (light_native.c).
    '08963B00': 0x3E, '089650FC': 0x3F,
    # P82: every so-called native function of the 2026-10-31 audit.
    # emulation in C
    '08979AB8': 0xC6, '08979B98': 0xC7, '0896586C': 0xC8, '08993874': 0xC9, '0899617C': 0xCA,
    '0898A7E4': 0xCB, '088F932C': 0xCC, '088F9568': 0xCD, '0884723C': 0xCE, '08965D24': 0xCF,
    # native call + the original body (shadow), diagnostics left in
    '0894DBC8': 0xD0, '0894DCB0': 0xD1, '0894DF94': 0xD2, '08952074': 0xD3, '089671D0': 0xD4,
    '089676A0': 0xD5, '0896BCC8': 0xD6, '0888154C': 0xD7, '0888E254': 0xD8, '088257F4': 0xD9,
    '088DA77C': 0xDA, '088DA7A0': 0xDB, '088DA7EC': 0xDC,
    # hybrid (native control, guest seams); 089534A8 0x4A and 0896B728 0x42 above
    '08952790': 0xDD,
    # semantic
    '08963DD8': 0xDE, '08964C24': 0xDF, '0895AB4C': 0xE0, '08979E28': 0xE1, '08979EB8': 0xE2,
    '0895A32C': 0xE3, '088E5FCC': 0xE4, '0896C8E4': 0xE5, '0896CA00': 0xE6, '0896CABC': 0xE7,
    '0896CBE4': 0xE8, '0893C164': 0xE9, '0893C18C': 0xEA,   # fab24t: not 08940634/089409E8 (0xEB/0xEC): endless thread loops, the bucket never closed and took other threads' time
    '088DE724': 0xED, '0888CCAC': 0xEE, '08952B68': 0xEF, '08952E24': 0xF0,
    # Fable (fab20t): the physics under 0889DD80 (0x7E, 7 ms a frame in fab19t);
    # bytes 0x13-0x20 are free of ngu_phase tags.
    '0889D99C': 0x13, '0889DA5C': 0x14, '0889DAA8': 0x15, '089B0C3C': 0x16, '089D4058': 0x17,
    '089C5C88': 0x18, '089BBB0C': 0x19, '089B0808': 0x1A, '089BA804': 0x1B, '0899BBC4': 0x1C,
    '0899B8F4': 0x1D, '089A84F0': 0x1E, '089B9DFC': 0x1F, '089AFDB0': 0x20,
}

# P82: functions defined in native units (not in the generated text). In timer
# builds the unit is compiled with psp_func_X renamed to sho_timed_X and
# timer_wrappers() supplies psp_func_X around it.
UNIT_TIMED = {
    'claude_leaf': {'088DE630': 0xC0, '088F9454': 0xC1, '0886432C': 0x44, '08863AF0': 0x45, '0886490C': 0xC2},
    'matrix105': {'08991D30': 0xC3},
    'memory_fast': {'088FDBEC': 0xC4},
    'inflate_fast': {'08939A5C': 0xC5},
}


def timer_wrappers():
    out = ['/* P82: subtree timers around functions defined in native units (prepare_subtree_timer.py) */',
           'unsigned ngu_subtree_swap(unsigned bucket);']
    for unit in UNIT_TIMED.values():
        for fn, bucket in unit.items():
            out.append('void sho_timed_%s(void);' % fn)
            out.append('void psp_func_%s(void) { const unsigned s = ngu_subtree_swap(0x%02Xu); sho_timed_%s(); ngu_subtree_swap(s); }' % (fn, bucket, fn))
    return '\n'.join(out) + '\n'


def listeners(source):
    # P74: 0890D978 broadcasts a game message; each listener call gets a bucket
    # per target (ngu_target_dispatch, ngu.c).
    m = re.search(r'^static void psp_body_0890D978\(uint32_t _entry\) \{', source, re.M)
    if not m:
        return source
    end =source.index('\n}\n', m.end())
    body = source[m.end():end]
    call = 'psp_dispatch(_target); sho_prof_fn = 0x0890D978u;'
    assert body.count(call) == 1, body.count(call)
    body = body.replace(call, 'ngu_target_dispatch(_target); sho_prof_fn = 0x0890D978u;')
    return source[:m.start()] + 'void ngu_target_dispatch(uint32_t target);\n' + source[m.start():m.end()] + body + source[end:]


def prepare(source):
    source = listeners(source)
    for fn, bucket in SUBTREES.items():
        m = re.search(r'^void psp_func_%s\(void\)\s*\{' % fn, source, re.M)
        if not m:
            continue
        # vrw83d: a function the VRW driver replaced or wraps (its definition line calls vrw_game_*,
        # prepare_vrw.prepare_check counts that exact line) is left as it is; its time counts to its caller's bucket
        if 'vrw_game_' in source[m.start():source.find('\n', m.start())]:
            continue
        inner = 'sho_timed_%s' % fn
        source = source[:m.start()] + 'void %s(void) {' % inner + source[m.end():]
        wrapper = ('\nunsigned ngu_subtree_swap(unsigned bucket);\nvoid %s(void);\n'
                   'void psp_func_%s(void) { const unsigned s = ngu_subtree_swap(0x%02Xu); %s(); ngu_subtree_swap(s); }   /* P68 timer */\n'
                   % (inner, fn, bucket, inner))
        source = source + wrapper
    return source
