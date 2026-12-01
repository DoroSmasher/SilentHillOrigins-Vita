"""Claude 238: hook skin238.inc (native packing of all vertices but the last)
into the private pack137 chain of 08955BF0, at the first entry of its loop
head L_08955D88. Applied after prepare_skin_weights (prepare_guest137)."""


def prepare(source):
    def once(a, b):
        nonlocal source
        assert source.count(a) == 1, (a, source.count(a))
        source = source.replace(a, b)
    head = 'static void pack137_08955BF0(pack137_context *__restrict__ c137) {\n'
    once(head, '#include "skin238.inc"\n' + head + ' int skin238_entered = 0;\n')
    once('L_08955D88: ; pack134_vertices++;',
         'L_08955D88: ; pack134_vertices++; if (!skin238_entered) { skin238_entered = 1; sho_skin238_loop(c137); }')
    once('void sho_guest134_report(unsigned long long frame){',
         'void sho_guest134_report(unsigned long long frame){\n sho_skin238_report(frame);')
    return source
