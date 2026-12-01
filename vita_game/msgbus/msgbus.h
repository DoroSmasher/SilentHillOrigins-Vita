/* msgbus: the game's message bus as Vita C (mc round 2, 2026-11-20).
 *
 * The game (REA 0x890d978.c, 0x890e1d8.c, 0x890da38.c, 0x890d91c.c) keeps one object per message
 * name, 0x38 bytes, in its own heap:
 *   +0x00 first subscription node (the object is the list's head node: +0x10 holds priority 0xFFFF)
 *   +0x14 name string            +0x18 payload type string (or 0)   +0x1C / +0x20 their hashes (089120F4)
 *   +0x24 / +0x28 hash chain     +0x2C references                  +0x30 "a listener left during a send"
 *   +0x34 "a send is walking the list"
 * A handle (a game global such as 08D8AF98 iMsgDoRender) is { +0 message object, +4 s16 subscriptions,
 * +6 s16 references }; the "no message" object is the word at 08D8ACC0.
 * Subscription node, 0x14 bytes from the bus's pool (089F67C0, through the engine allocator 08CF8634):
 *   +0 next, +4 previous (the message object for the first), +8 listener object, +0xC count, +0x10 u16 priority
 * (descending along the list; a new node goes before the first node of priority <= its own, so it precedes
 * older nodes of the same priority).
 * A listener object: +0 non-zero while alive, +4 vtable; vtable +0x10 s16 this-adjust, +0x14 the handler.
 * A send is a pair { message object, data word } in guest memory; each live listener gets
 * handler(listener + adjust, &pair). Handlers answer queries by writing pair+4 (the pad's button queries).
 *
 * Game thread only: the bus has no lock, as in the game. */
#ifndef SHO_MSGBUS_H
#define SHO_MSGBUS_H
#include <stdint.h>

#define SHO_MSG_NONE_VAR 0x08D8ACC0u   /* word: the "no message" object */

/* A listener as plain C: self = listener object + its vtable's adjust, pair = guest address of {message, data}. */
typedef void (*sho_msg_listener_fn)(uint32_t self, uint32_t pair);

/* 0890D978: deliver the pair at guest address `pair` to every live listener of its message, in list order.
 * Returns 1 when the message had a subscription list, 0 otherwise. Listeners with a native entry are plain
 * C calls; the others are one guest call each (sho_msg_call_listener). */
uint32_t sho_msg_deliver(uint32_t pair);

/* Send from native code: as the game's inline sender (088DC508 and every other caller): nothing when the
 * handle holds the "no message" object or its list is empty. The pair lives in a small guest-memory stack
 * owned by the bus (one slot per nesting level). Returns 1 when delivered.
 *   sho_msg_send(handle, data)            handle = the game global, e.g. 0x08D8AF98
 *   sho_msg_send_obj(message, data)       message = the object itself (callers that already read it)
 *   sho_msg_query(handle, &data)          same, and data <- pair+4 after the send (the listeners' answer) */
uint32_t sho_msg_send(uint32_t handle, uint32_t data);
uint32_t sho_msg_send_obj(uint32_t message, uint32_t data);
uint32_t sho_msg_query(uint32_t handle, uint32_t *data);

/* One listener call as the dispatcher makes it (native entry or one guest boundary). */
void sho_msg_call_listener(uint32_t fn, uint32_t self, uint32_t pair);

/* 0890E1D8: subscribe `listener` to the message of `handle` with `priority`; `type` (guest string or 0) must
 * match the message's payload type when both are set. 1 subscribed (or already: count+1, or the handle holds
 * the "no message" object), 0 refused (type mismatch or no node). */
uint32_t sho_msg_subscribe(uint32_t listener, uint32_t handle, uint32_t type, uint32_t priority);
/* 0890DA38: drop one subscription of `listener`; the node goes when its count reaches 0 (deferred to the end
 * of the send when the list is being walked). */
void sho_msg_unsubscribe(uint32_t listener, uint32_t handle);
/* 0890D91C: free the nodes whose listener was cleared during a send (list from `first`). */
void sho_msg_cleanup(uint32_t first);

/* Native listeners: handler address -> C function. A built-in table (weak symbols of the subsystems that
 * export plain-argument entries) plus run-time registration. 0 when full. */
int sho_msgbus_register_native(uint32_t fn_addr, sho_msg_listener_fn fn);
sho_msg_listener_fn sho_msgbus_native_of(uint32_t fn_addr);

typedef struct {
    uint64_t sends, delivered, listener_native, listener_guest, cleanups, subscribes, unsubscribes, overflow;
} sho_msgbus_stats_t;
extern sho_msgbus_stats_t sho_msgbus_stats;

/* Diagnostic (SHO_MSGBUS_CENSUS=1 at compile time): print once per message object (and again when its
 * listener set changes, at most 4 times per message) "MSGBUS LISTENERS <name> msg=<obj> n=<count>
 * <handler>@<self>[N|G] ..." to stderr; N = native entry, G = guest boundary. */
#endif
