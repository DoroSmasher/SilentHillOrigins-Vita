"""P23 (Claude, 2026-10-29, diagnostic): every game message from boot.

0890D978 sends a message (a0 -> {message, data}; message+0x14 is its name,
message+0 its list of listeners: node+0 next, node+8 listener). The loading
logo is missing since boot, and after IGC11 / the mirror the game waits for a
cutscene that never starts (ZoneActivate -> startIGC12 -> playIGC12 in the
zone data). Prints "GAMEMSG t_ms name listeners=N data" for every message:
the first 20 sends of each message object, then every 1000th; a message
without listeners is dropped by the game. At most 30000 lines.

P29: inclusive time per message. The main loop (088DAD30) sends
iMsgRunningTick to every live object (characters, animation, cutscene) and
iMsgRenderScene for drawing; a top-level send's time includes all its
handlers and nested sends. Every 2 s: "PERF MSGTIME" with ms per second and
sends per second of the 12 most expensive top-level messages."""

OLD = 'void psp_func_0890D978(void) { psp_body_0890D978(0x0890D978u); }'
NEW = r'''
#ifndef SHO_MSG_HANDLERS
#define SHO_MSG_HANDLERS __SHO_MSG_HANDLERS__
#endif
#include <stdio.h>
#include <string.h>
#include <psp2/kernel/processmgr.h>
static void sho_msg_name(uint32_t msg, char *s, unsigned cap){
    const uint32_t name = msg >= 0x08800000u && msg < 0x0A000000u ? psp_read32(msg + 0x14) : 0;
    unsigned n = 0;
    if (name >= 0x08800000u && name < 0x0A000000u) for (; n + 1 < cap; n++) { const char ch = (char)psp_read8(name + n); if (!ch) break; s[n] = ch >= 32 && ch < 127 ? ch : '?'; }
    s[n] = 0;
}
#if SHO_MSG_HANDLERS
/* fab43d (diagnostic): 0890D978's listener loop natively (REA 0x890d978.c:
 * node+8 listener, listener+4 vtable, handler *(vtable+0x14) called with
 * (listener + (short)vtable+0x10, a0); then msg+0x34 = 0 and the deferred
 * cleanup 0890D91C when msg+0x30 is set), with each handler's exclusive time.
 * Per game frame (ends with the top-level iMsgFrameEnd) the handlers are
 * summed; a frame over 50 ms prints "MSGSLOW" with its 10 costliest
 * handler/message pairs, and every 2 s "PERF MSGHANDLER" ranks them. */
typedef struct { uint32_t fn, msg; uint64_t frame_us, sum_us; uint32_t calls, sum_calls; } sho_msgh_e;
static sho_msgh_e sho_msgh[1024]; static unsigned sho_msgh_n;
static uint64_t sho_msgh_child[32]; static unsigned sho_msgh_d;
static uint64_t sho_msgh_frame_start, sho_msgh_report; static unsigned sho_msgh_lines;
static sho_msgh_e *sho_msgh_get(uint32_t fn, uint32_t msg){
    for (unsigned i = 0; i < sho_msgh_n; i++) if (sho_msgh[i].fn == fn && sho_msgh[i].msg == msg) return &sho_msgh[i];
    if (sho_msgh_n == 1024) return NULL;
    sho_msgh_e *e = &sho_msgh[sho_msgh_n++]; memset(e, 0, sizeof *e); e->fn = fn; e->msg = msg; return e;
}
static void sho_msg_name(uint32_t msg, char *s, unsigned cap);
uint32_t sho_msg_deliver(uint32_t pair);
void sho_msg_call_listener(uint32_t fn, uint32_t self, uint32_t pair);
void sho_msg_cleanup(uint32_t first);
static uint32_t sho_msgh_send(uint32_t a, uint32_t msg){
    uint32_t v = 0;
    if (msg) {
        uint32_t node = psp_read32(msg);
        if (node) {
            psp_write32(msg + 0x34u, 1);
            for (; node; node = psp_read32(node)) {
                const uint32_t l = psp_read32(node + 8u);
                if (l && psp_read32(l)) {
                    const uint32_t vt = psp_read32(l + 4u), fn = psp_read32(vt + 0x14u);
                    const uint32_t self = l + (uint32_t)(int32_t)(int16_t)psp_read16(vt + 0x10u);
                    const unsigned d = sho_msgh_d < 31u ? sho_msgh_d : 31u;
                    sho_msgh_child[d + 1u] = 0; sho_msgh_d++;
                    const uint64_t h0 = sceKernelGetProcessTimeWide();
                    sho_msg_call_listener(fn, self, a);   /* msgbus: native entry or one guest call */
                    const uint64_t h1 = sceKernelGetProcessTimeWide(), in = h1 - h0;
                    sho_msgh_d--;
                    sho_msgh_e *e = sho_msgh_get(fn, msg);
                    if (e) { const uint64_t ch = sho_msgh_child[d + 1u]; e->frame_us += in > ch ? in - ch : 0; e->calls++; }
                    sho_msgh_child[d] += in;
                }
            }
            psp_write32(psp_read32(a) + 0x34u, 0);   /* the game reads the message from the pair again */
            if (psp_read32(psp_read32(a) + 0x30u)) { sho_msg_cleanup(psp_read32(psp_read32(a))); psp_write32(psp_read32(a) + 0x30u, 0); }
            v = 1;
        }
    }
    return v;
}
static void sho_msgh_top(uint32_t msg, uint64_t now){
    char s[48]; sho_msg_name(msg, s, sizeof s);
    if (strcmp(s, "iMsgFrameEnd")) return;
    const uint64_t ms_x1000 = sho_msgh_frame_start ? now - sho_msgh_frame_start : 0;
    sho_msgh_frame_start = now;
    if (ms_x1000 >= 50000u && sho_msgh_lines < 6000u) {
        sho_msgh_lines++;
        fprintf(stderr, "MSGSLOW t=%u frame_ms=%.1f", (unsigned)(now / 1000), (double)ms_x1000 / 1000.0);
        for (unsigned k = 0; k < 10; k++) {
            unsigned b = 1024; uint64_t bu = 0;
            for (unsigned i = 0; i < sho_msgh_n; i++) if (sho_msgh[i].frame_us > bu && !(sho_msgh[i].calls & 0x80000000u)) { bu = sho_msgh[i].frame_us; b = i; }
            if (b == 1024) break;
            sho_msg_name(sho_msgh[b].msg, s, sizeof s);
            fprintf(stderr, " %08X/%s=%.2f/%u", (unsigned)sho_msgh[b].fn, s, (double)bu / 1000.0, (unsigned)sho_msgh[b].calls);
            sho_msgh[b].calls |= 0x80000000u;
        }
        fprintf(stderr, "\n");
    }
    for (unsigned i = 0; i < sho_msgh_n; i++) {
        sho_msgh[i].calls &= 0x7FFFFFFFu;
        sho_msgh[i].sum_us += sho_msgh[i].frame_us; sho_msgh[i].sum_calls += sho_msgh[i].calls;
        sho_msgh[i].frame_us = 0; sho_msgh[i].calls = 0;
    }
    if (now - sho_msgh_report >= 2000000u) {
        const double sec = sho_msgh_report ? (double)(now - sho_msgh_report) / 1e6 : 2.0;
        sho_msgh_report = now;
        fprintf(stderr, "PERF MSGHANDLER t=%u", (unsigned)(now / 1000));
        for (unsigned k = 0; k < 16; k++) {
            unsigned b = 1024; uint64_t bu = 0;
            for (unsigned i = 0; i < sho_msgh_n; i++) if (sho_msgh[i].sum_us > bu) { bu = sho_msgh[i].sum_us; b = i; }
            if (b == 1024) break;
            sho_msg_name(sho_msgh[b].msg, s, sizeof s);
            fprintf(stderr, " %08X/%s=%.1fms/%.0f", (unsigned)sho_msgh[b].fn, s, (double)bu / 1000.0 / sec, (double)sho_msgh[b].sum_calls / sec);
            sho_msgh[b].sum_us = 0;
        }
        for (unsigned i = 0; i < sho_msgh_n; i++) { sho_msgh[i].sum_us = 0; sho_msgh[i].sum_calls = 0; }
        fprintf(stderr, " fields=handler/message=ms_per_s/calls_per_s\n");
    }
}
#endif
/* vrw134: an in-engine cutscene is on from the game's IGCStart to its IGCEnd (IGCActive is sent every frame, cutscene
 * or not); the automatic run waits for the end (auto_run.inc run_igc). The two are known by name the first time each
 * message is seen (whatever the log's line limit). */
volatile uint32_t sho_igc_on; volatile uint64_t sho_igc_since;
uint32_t sho_msg_deliver(uint32_t pair);   /* msgbus.c: 0890D978 as Vita C */
uint32_t sho_msglog_send(uint32_t a) {   /* P23/P29: see prepare_msglog.py; mc2: plain C, msgbus's native sends enter here too */
    static unsigned lines, nseen, depth;
    static uint32_t igc_start, igc_end;   /* vrw134 */
    static struct { uint32_t msg, count; uint64_t us, top; } seen[1024];
    static uint64_t last_report;
    const uint32_t msg = a >= 0x08800000u && a < 0x0A000000u ? psp_read32(a) : 0;
    unsigned i = 0;
    while (i < nseen && seen[i].msg != msg) i++;
    if (i == nseen && nseen < 1024) {
        seen[i].msg = msg; seen[i].count = 0; seen[i].us = 0; seen[i].top = 0; nseen++;
        if (msg) { char nm[48]; sho_msg_name(msg, nm, sizeof nm);   /* vrw134 */
            if (!strcmp(nm, "IGCStart")) igc_start = msg; else if (!strcmp(nm, "IGCEnd")) igc_end = msg; }
    }
    if (msg && msg == igc_start) { sho_igc_on = 1u; sho_igc_since = sceKernelGetProcessTimeWide(); }   /* vrw134 */
    else if (msg && msg == igc_end) sho_igc_on = 0u;
    if (lines < 30000 && msg && i < 1024) {
        const uint32_t c = ++seen[i].count;
        if (c <= 20 || c % 1000 == 0) {
            char s[48]; unsigned listeners = 0;
            sho_msg_name(msg, s, sizeof s);
            for (uint32_t node = psp_read32(msg); node >= 0x08800000u && node < 0x0A000000u && listeners < 64; node = psp_read32(node)) listeners++;
            lines++;
            fprintf(stderr, "GAMEMSG t=%u %s n=%u listeners=%u data=%08X\n", (unsigned)(sceKernelGetProcessTimeWide() / 1000), s, (unsigned)c, listeners, (unsigned)psp_read32(a + 4));
            {   /* fmv1 (diagnostic): a menu opens; ngx lists its draws (compare with a movie's pause) */
                extern void sho_overlay_diag(const char *why);
                if (!strcmp(s, "MsgActivate")) sho_overlay_diag("MsgActivate");
            }
        }
    }
    {   /* fab35d: the messages of this frame, any depth (profiler.c prints them per slow frame) */
        extern volatile uint32_t sho_msg_frame[64]; extern volatile unsigned sho_msg_frame_n;
        const unsigned k = sho_msg_frame_n; unsigned j = 0;
        while (j < k && j < 64u && sho_msg_frame[j] != msg) j++;
        if (j == k && k < 64u) { sho_msg_frame[k] = msg; sho_msg_frame_n = k + 1u; }
    }
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    depth++;
#if SHO_MSG_HANDLERS
    const uint32_t v = sho_msgh_send(a, msg);
#else
    const uint32_t v = sho_msg_deliver(a);
#endif
    depth--;
    const uint64_t t1 = sceKernelGetProcessTimeWide();
#if SHO_MSG_HANDLERS
    if (!depth) sho_msgh_top(msg, t1);
#endif
    if (i < 1024 && !depth) { seen[i].us += t1 - t0; seen[i].top++; }
    if (!depth && t1 - last_report >= 2000000u) {
        const double sec = last_report ? (double)(t1 - last_report) / 1e6 : 2.0;
        last_report = t1;
        fprintf(stderr, "PERF MSGTIME t=%u", (unsigned)(t1 / 1000));
        for (unsigned k = 0; k < 12; k++) {
            unsigned best = 1024; uint64_t bu = 0;
            for (unsigned j = 0; j < nseen; j++) if (seen[j].us > bu) { bu = seen[j].us; best = j; }
            if (best == 1024) break;
            char s[48]; sho_msg_name(seen[best].msg, s, sizeof s);
            fprintf(stderr, " %s=%.1fms/%.0f", s, (double)seen[best].us / 1000.0 / sec, (double)seen[best].top / sec);
            seen[best].us = 0; seen[best].top = 0;
        }
        for (unsigned j = 0; j < nseen; j++) { seen[j].us = 0; seen[j].top = 0; }
        fprintf(stderr, " fields=name=ms_per_s/sends_per_s\n");
    }
    return v;
}
void psp_func_0890D978(void) { r_v0 = sho_msglog_send(r_a0); }
'''


def prepare(source):
    if OLD not in source:
        return source
    assert source.count(OLD) == 1
    import os
    return source.replace(OLD, NEW.replace('__SHO_MSG_HANDLERS__', '1' if os.environ.get('SHO_MSG_HANDLERS') == '1' else '0'))
