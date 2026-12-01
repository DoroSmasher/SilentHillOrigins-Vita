/* msgbus: the game's message bus as Vita C. Layouts and rules: msgbus.h.
 *
 * Ported (REA seeded/functions, semantic): 0890D978 send, 0890E1D8 subscribe, 0890DA38 unsubscribe,
 * 0890D91C deferred cleanup, 0890D608 / 0890D664 node get / put, 0890D8FC / 0890D90C handle counts,
 * 089120F4 string hash, 0890DC08 hashed string compare.
 * Guest calls left (each a single boundary, outside the bus):
 *   - a listener without a native entry: its handler (other subsystems' code);
 *   - the engine allocator behind the node pool, *(*(08CF8634) + 0x118 / 0x11C) (RwFreeList: subscribe and
 *     the deferred cleanup only, not on a plain send).
 * Behaviour kept from the game on purpose (the host test compares it with the generated code):
 *   - the walk reads a node's `next` after its handler returns (a listener added after the current node is
 *     called in the same send; one that leaves during the send is only cleared, the node stays linked);
 *   - after the walk the message object is read again from the pair (pair+0) for the "sending" clear and the
 *     deferred cleanup; a nested send of the same message clears "sending" and may free nodes early, as in
 *     the game;
 *   - unsubscribe starts its search at the message object itself (its +8 is 0);
 *   - subscribe counts the handle (+4) before the type test, so a refused type still counts. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <psprecomp/cpu.h>
#include <psprecomp/mem.h>
#include <psprecomp/dispatch.h>
#include "msgbus.h"

#ifndef SHO_MSGBUS_CENSUS
#define SHO_MSGBUS_CENSUS 0
#endif

extern volatile uint32_t sho_prof_fn;
#ifndef MSGBUS_HOST_TEST
uint32_t psp_sysmem_alloc(uint32_t size, int from_high) __attribute__((weak));
/* msglog (prepare_msglog.py, patched): the diagnostic wrapper around a send, plain C. Native sends enter it
 * too so its per-message timing and the cutscene flags (sho_igc_on) see every send. */
uint32_t sho_msglog_send(uint32_t pair) __attribute__((weak));
#define MB_SYSMEM psp_sysmem_alloc
#define MB_MSGLOG sho_msglog_send
#else   /* the host test links no msglog */
uint32_t psp_sysmem_alloc(uint32_t size, int from_high);
#define MB_SYSMEM psp_sysmem_alloc
#define MB_MSGLOG ((uint32_t (*)(uint32_t))0)
#endif

sho_msgbus_stats_t sho_msgbus_stats;

#define MB_FN_SEND       0x0890D978u
#define MB_NODE_COUNT    0x089F67B8u   /* nodes out */
#define MB_NODE_PEAK     0x089F67BCu   /* grows by 0x20 past the count */
#define MB_NODE_POOL     0x089F67C0u
#define MB_ENGINE        0x08CF8634u   /* engine object: +0x118 pool get(pool, hint), +0x11C pool put(pool, p) */

static inline uint32_t r32(uint32_t a) { return psp_read32(a); }
static inline void w32(uint32_t a, uint32_t v) { psp_write32(a, v); }
static inline uint32_t ru16(uint32_t a) { return psp_read16(a); }
static inline int32_t rs16(uint32_t a) { return (int16_t)psp_read16(a); }
static inline void w16(uint32_t a, uint32_t v) { psp_write16(a, (uint16_t)v); }

/* ---- the one guest boundary --------------------------------------------------------------------- */
static uint32_t mb_guest(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t ret)
{
    const uint32_t sp = psp_cpu.r[29], ra = psp_cpu.r[31];
    psp_cpu.r[4] = a0; psp_cpu.r[5] = a1; psp_cpu.r[31] = ret;
    psp_dispatch(fn);
    psp_cpu.r[29] = sp; psp_cpu.r[31] = ra;
    return psp_cpu.r[2];
}

/* ---- native listeners --------------------------------------------------------------------------- */
#ifndef MSGBUS_HOST_TEST
/* Plain-argument entries exported by other subsystems (weak: absent until their patch is in). */
void sho_pad_on_message(uint32_t pad, uint32_t pair) __attribute__((weak));               /* 088990FC player_native.c */
void sho_trigger_on_message(uint32_t self, uint32_t pair) __attribute__((weak));          /* 08876A2C hot_c_native.c */
void sho_plane_trigger_on_message(uint32_t self, uint32_t pair) __attribute__((weak));    /* 088746DC hot_c_native.c */
#endif
#define MB_NATIVE_MAX 32u
static struct { uint32_t fn; sho_msg_listener_fn c; } mb_native[MB_NATIVE_MAX];
static unsigned mb_native_n;
static int mb_native_ready;
int sho_msgbus_register_native(uint32_t fn_addr, sho_msg_listener_fn fn)
{
    for (unsigned i = 0; i < mb_native_n; i++) if (mb_native[i].fn == fn_addr) { mb_native[i].c = fn; return 1; }
    if (mb_native_n == MB_NATIVE_MAX) return 0;
    mb_native[mb_native_n].fn = fn_addr; mb_native[mb_native_n].c = fn; mb_native_n++;
    return 1;
}
static void mb_native_init(void)
{
    mb_native_ready = 1;
#ifndef MSGBUS_HOST_TEST
    if (sho_pad_on_message) sho_msgbus_register_native(0x088990FCu, sho_pad_on_message);
    if (sho_trigger_on_message) sho_msgbus_register_native(0x08876A2Cu, sho_trigger_on_message);
    if (sho_plane_trigger_on_message) sho_msgbus_register_native(0x088746DCu, sho_plane_trigger_on_message);
#endif
}
sho_msg_listener_fn sho_msgbus_native_of(uint32_t fn_addr)
{
    if (!mb_native_ready) mb_native_init();
    for (unsigned i = 0; i < mb_native_n; i++) if (mb_native[i].fn == fn_addr) return mb_native[i].c;
    return 0;
}
void sho_msg_call_listener(uint32_t fn, uint32_t self, uint32_t pair)
{
    const sho_msg_listener_fn c = sho_msgbus_native_of(fn);
    if (c) {
        sho_msgbus_stats.listener_native++;
        sho_prof_fn = fn;
        c(self, pair);
    } else {
        sho_msgbus_stats.listener_guest++;
        (void)mb_guest(fn, self, pair, 0x0890D9E8u);
    }
    sho_prof_fn = MB_FN_SEND;
}

/* ---- census (diagnostic) ------------------------------------------------------------------------ */
#if SHO_MSGBUS_CENSUS
static void mb_name(uint32_t msg, char *s, unsigned cap)
{
    const uint32_t name = msg >= 0x08800000u && msg < 0x0A000000u ? r32(msg + 0x14u) : 0;
    unsigned n = 0;
    if (name >= 0x08800000u && name < 0x0A000000u)
        for (; n + 1u < cap; n++) { const char ch = (char)psp_read8(name + n); if (!ch) break; s[n] = ch >= 32 && ch < 127 ? ch : '?'; }
    s[n] = 0;
}
static void mb_census(uint32_t msg)
{
    static struct { uint32_t msg, sig; unsigned logs; } seen[512];
    static unsigned nseen;
    uint32_t sig = 0, n = 0;
    for (uint32_t node = r32(msg); node && n < 64u; node = r32(node), n++) {
        const uint32_t l = r32(node + 8u);
        sig = sig * 31u + (l && r32(l) ? r32(r32(l + 4u) + 0x14u) : 0u);
    }
    sig ^= n << 24;
    unsigned i = 0;
    while (i < nseen && seen[i].msg != msg) i++;
    if (i == nseen) { if (nseen == 512u) return; seen[nseen].msg = msg; seen[nseen].sig = ~sig; seen[nseen].logs = 0; nseen++; }
    if (seen[i].sig == sig || seen[i].logs >= 4u) return;
    seen[i].sig = sig; seen[i].logs++;
    char s[48]; mb_name(msg, s, sizeof s);
    fprintf(stderr, "MSGBUS LISTENERS %s msg=%08X n=%u", s, (unsigned)msg, (unsigned)n);
    n = 0;
    for (uint32_t node = r32(msg); node && n < 64u; node = r32(node), n++) {
        const uint32_t l = r32(node + 8u);
        if (!l || !r32(l)) { fprintf(stderr, " -"); continue; }
        const uint32_t vt = r32(l + 4u), fn = r32(vt + 0x14u);
        fprintf(stderr, " %08X@%08X/p%u[%c]", (unsigned)fn, (unsigned)(l + (uint32_t)rs16(vt + 0x10u)), (unsigned)ru16(node + 0x10u),
                sho_msgbus_native_of(fn) ? 'N' : 'G');
    }
    fprintf(stderr, "\n");
}
#endif

/* ---- 0890D978: send ----------------------------------------------------------------------------- */
uint32_t sho_msg_deliver(uint32_t pair)
{
    sho_msgbus_stats.sends++;
    const uint32_t msg = r32(pair);
    uint32_t node = r32(msg);
    if (!node) return 0;
#if SHO_MSGBUS_CENSUS
    mb_census(msg);
#endif
    sho_msgbus_stats.delivered++;
    w32(msg + 0x34u, 1u);                                    /* sending: unsubscribes only clear their node */
    for (; node; node = r32(node)) {
        const uint32_t l = r32(node + 8u);
        if (l && r32(l)) {
            const uint32_t vt = r32(l + 4u);
            sho_msg_call_listener(r32(vt + 0x14u), l + (uint32_t)rs16(vt + 0x10u), pair);
        }
    }
    w32(r32(pair) + 0x34u, 0u);
    if (r32(r32(pair) + 0x30u)) {                            /* someone left during the send */
        sho_msg_cleanup(r32(r32(pair)));
        w32(r32(pair) + 0x30u, 0u);
    }
    return 1;
}

/* ---- native senders ----------------------------------------------------------------------------- */
#define MB_DEPTH 64u
static uint32_t mb_pairs;   /* MB_DEPTH pairs of guest memory */
static unsigned mb_depth;
static uint32_t mb_send(uint32_t msg, uint32_t data, uint32_t *answer)
{
    if (msg == r32(SHO_MSG_NONE_VAR) || !r32(msg)) return 0;
    if (!mb_pairs && MB_SYSMEM) mb_pairs = MB_SYSMEM(MB_DEPTH * 8u, 1);
    if (!mb_pairs || mb_depth == MB_DEPTH) {
        sho_msgbus_stats.overflow++;
        fprintf(stderr, "MSGBUS overflow msg=%08X depth=%u\n", (unsigned)msg, mb_depth);
        return 0;
    }
    const uint32_t pair = mb_pairs + 8u * mb_depth++;
    w32(pair, msg); w32(pair + 4u, data);
    const uint32_t v = MB_MSGLOG ? MB_MSGLOG(pair) : sho_msg_deliver(pair);
    if (answer) *answer = r32(pair + 4u);
    mb_depth--;
    return v;
}
uint32_t sho_msg_send_obj(uint32_t message, uint32_t data) { return mb_send(message, data, 0); }
uint32_t sho_msg_send(uint32_t handle, uint32_t data) { return mb_send(r32(handle), data, 0); }
uint32_t sho_msg_query(uint32_t handle, uint32_t *data) { return mb_send(r32(handle), *data, data); }

/* ---- subscriptions ------------------------------------------------------------------------------ */
static uint32_t mb_hash(uint32_t s)   /* 089120F4 */
{
    uint32_t h = 0;
    if (s) for (int8_t c; (c = (int8_t)psp_read8(s)) != 0; s++) h = (h << 1) ^ (uint32_t)(int32_t)c;
    return h;
}
static int mb_same(uint32_t h1, uint32_t h2, uint32_t s1, uint32_t s2)   /* 0890DC08: hash then text */
{
    if (h1 != h2) return 0;
    for (;; s1++, s2++) {
        const uint8_t a = psp_read8(s1), b = psp_read8(s2);
        if (!a || !b) return a == b;
        if (a != b) return 0;
    }
}
static uint32_t mb_node_get(void)   /* 0890D608 */
{
    const uint32_t n = r32(MB_NODE_COUNT) + 1u;
    w32(MB_NODE_COUNT, n);
    if ((int32_t)r32(MB_NODE_PEAK) < (int32_t)n) w32(MB_NODE_PEAK, r32(MB_NODE_PEAK) + 0x20u);
    return mb_guest(r32(r32(MB_ENGINE) + 0x118u), r32(MB_NODE_POOL), 0x00040000u, 0x0890D658u);
}
static void mb_node_put(uint32_t node)   /* 0890D664 */
{
    if (!node) return;
    w32(MB_NODE_COUNT, r32(MB_NODE_COUNT) - 1u);
    (void)mb_guest(r32(r32(MB_ENGINE) + 0x11Cu), r32(MB_NODE_POOL), node, 0x0890D69Cu);
}
void sho_msg_cleanup(uint32_t node)   /* 0890D91C */
{
    sho_msgbus_stats.cleanups++;
    while (node) {
        const uint32_t next = r32(node);
        if (!r32(node + 8u)) {
            const uint32_t prev = r32(node + 4u);
            if (prev) w32(prev, next);
            if (next) w32(next + 4u, prev);
            mb_node_put(node);
        }
        node = next;
    }
}
uint32_t sho_msg_subscribe(uint32_t listener, uint32_t handle, uint32_t type, uint32_t priority)   /* 0890E1D8 */
{
    sho_msgbus_stats.subscribes++;
    priority &= 0xFFFFu;
    const uint32_t msg = r32(handle);
    if (msg == r32(SHO_MSG_NONE_VAR)) return 1;
    w16(handle + 4u, ru16(handle + 4u) + 1u);                       /* 0890D8FC */
    for (uint32_t node = r32(r32(handle)); node; node = r32(node))
        if (r32(node + 8u) == listener) { w32(node + 0xCu, r32(node + 0xCu) + 1u); return 1; }
    if (type && r32(msg + 0x18u) && !mb_same(r32(msg + 0x20u), mb_hash(type), r32(msg + 0x18u), type)) return 0;
    const uint32_t node = mb_node_get();
    if (!node) return 0;
    w32(node, 0); w32(node + 4u, 0); w32(node + 8u, listener); w32(node + 0xCu, 1u); w16(node + 0x10u, priority);
    uint32_t prev = r32(handle);
    for (uint32_t cur = r32(prev); cur; prev = cur, cur = r32(cur))
        if (ru16(prev + 0x10u) >= priority && ru16(cur + 0x10u) <= priority) {
            w32(prev, node); w32(node + 4u, prev); w32(cur + 4u, node); w32(node, cur);
            return 1;
        }
    w32(prev, node); w32(node + 4u, prev);
    return 1;
}
void sho_msg_unsubscribe(uint32_t listener, uint32_t handle)   /* 0890DA38 */
{
    sho_msgbus_stats.unsubscribes++;
    const uint32_t msg = r32(handle);
    if (msg == r32(SHO_MSG_NONE_VAR) || !rs16(handle + 4u) || !r32(msg + 0x14u)) return;
    uint32_t node = msg, next;
    for (;; node = next) {
        if (!node) return;
        next = r32(node);
        if (r32(node + 8u) == listener) break;
    }
    w16(handle + 4u, ru16(handle + 4u) - 1u);                       /* 0890D90C */
    const uint32_t left = r32(node + 0xCu) - 1u;
    w32(node + 0xCu, left);
    if (left) return;
    if (r32(msg + 0x34u)) {                                         /* mid-send: clear, free at the end */
        w32(node + 8u, 0);
        w32(msg + 0x30u, 1u);
        return;
    }
    const uint32_t prev = r32(node + 4u);
    if (prev) w32(prev, next);
    if (next) w32(next + 4u, prev);
    mb_node_put(node);
}

/* ---- guest-ABI entries (the generated ones become native_reference_*) ---------------------------- */
#ifndef SHO_MSGBUS_NO_GUEST_ENTRIES
void psp_func_0890D91C(void) { sho_msg_cleanup(psp_cpu.r[4]); }
void psp_func_0890E1D8(void) { psp_cpu.r[2] = sho_msg_subscribe(psp_cpu.r[4], psp_cpu.r[5], psp_cpu.r[6], psp_cpu.r[7]); }
void psp_func_0890DA38(void) { sho_msg_unsubscribe(psp_cpu.r[4], psp_cpu.r[5]); }
/* 0890D978 itself: psp_func_0890D978 stays msglog's (prepare_msglog.py), which calls sho_msg_deliver. */
#ifdef SHO_MSGBUS_OWN_SEND_ENTRY
void psp_func_0890D978(void) { psp_cpu.r[2] = sho_msg_deliver(psp_cpu.r[4]); }
#endif
#endif
