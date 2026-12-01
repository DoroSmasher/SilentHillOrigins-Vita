"""P20 (Claude, 2026-10-29, diagnostic): the game's own debug log, 0888E254.

The retail game keeps the calls (level, printf format, arguments) but the
function body is empty. The IGC trigger reports its steps through it
("IGCTrigger[%s]: Starting IGC", "IGC End", "StreamFail Skip Reqeust",
"Waiting for something (stream startup or music fade)"): the mirror's
cutscene never ends, and these lines say where it stops. Prints
"GAMELOG level text" with %s/%d/%x/%f from a2, a3, t0, t1; at most 20000 lines."""

OLD = 'void psp_func_0888E254(void) { psp_body_0888E254(0x0888E254u); }'
NEW = r'''
#include <stdio.h>
#include <string.h>
static void sho_igclog_str(uint32_t a, char *out, unsigned cap){
    unsigned n = 0;
    if (a >= 0x08800000u && a < 0x0A000000u) for (; n + 1 < cap; n++) { const char c = (char)psp_read8(a + n); if (!c) break; out[n] = c >= 32 && c < 127 ? c : '?'; }
    out[n] = 0;
}
void psp_func_0888E254(void) {   /* P20: see prepare_igclog.py */
    static unsigned lines;
    if (lines >= 20000) return;
    char fmt[160], line[400]; unsigned o = 0, k = 0;
    sho_igclog_str(r_a1, fmt, sizeof fmt);
    const uint32_t args[4] = { r_a2, r_a3, r_t0, r_t1 };
    for (const char *p = fmt; *p && o + 64 < sizeof line; p++) {
        if (*p != '%' || !p[1]) { line[o++] = *p; continue; }
        p++; while (*p && strchr("0123456789.-l", *p)) p++;
        const uint32_t v = k < 4 ? args[k++] : 0;
        if (*p == 's') { char s[64]; sho_igclog_str(v, s, sizeof s); o += (unsigned)snprintf(line + o, sizeof line - o, "%s", s); }
        else if (*p == 'd' || *p == 'i') o += (unsigned)snprintf(line + o, sizeof line - o, "%d", (int)v);
        else if (*p == 'f') o += (unsigned)snprintf(line + o, sizeof line - o, "<f>");
        else o += (unsigned)snprintf(line + o, sizeof line - o, "%X", (unsigned)v);
    }
    line[o] = 0; lines++;
    fprintf(stderr, "GAMELOG %d %s\n", (int)r_a0, line);
}
'''


def prepare(source):
    if OLD not in source:
        return source
    assert source.count(OLD) == 1
    return source.replace(OLD, NEW)
