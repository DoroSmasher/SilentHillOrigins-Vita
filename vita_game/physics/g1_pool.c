/* Fable PX G1: the engine's small-object pools and resource arena
 * (RwFreeList and the resource-arena free path).
 *
 * Pool: elem size +0, elems per block +4, bitmap bytes +8, alignment +12,
 * block list head +16 (next +0, prev +4; the head is the sentinel), flags
 * +24 (bit 2: free empty blocks). Block: next, prev, then the bitmap (bit 7
 * of byte 0 = element 0), elements from (block + bitmap + align + 7) &
 * ~(align - 1). Engine: word 08CF8634 -> malloc at +264, free at +268.
 *   08993DD4 AllocateElementFromBitmapPool(pool, hint): first clear bit
 *            (counting at most `elems` bits per block), else a new block at
 *            the head with element 0 taken.
 *   089938A8 ReleasePoolElementAndMaybeFreeBlock(pool, p): clear p's bit in
 *            the block whose element range holds it (range test from block +
 *            bitmap + 8, as the original), free an emptied block when flagged.
 *            v0 = pool, or 0 when no block holds p.
 *   089941AC ReleaseResourceBlockAndClearOwnerHandle(res): destructor
 *            callback (+20), clear the owner handle (*(+16)), unlink from the
 *            arena list and account (engine module +4 -= size +8) then
 *            08996524 (g1_arena.c), or plain free when not listed. v0 = 1.
 * These call the engine's malloc/free, which enter the kernel (interrupt
 * suspend HLE): the run-twice shadow cannot sample them (the route diverges
 * on the HLE sequence), so this file stays out of the shadow glob; see
 * STATUS_g1.md and tests/phys_g1_pool_test.c. */
#include "g1_common.h"

void psp_func_088FDBEC(void);


static inline uint32_t g1_align_up(uint32_t a, uint32_t align) { return a & ~(align - 1u); }

PHYS_ENTRY(08993DD4)
{
    const uint32_t pool = PA0, hint = PA1;
    const uint32_t bm = phys_r32(pool + 8), head = pool + 16u;
    for (uint32_t b = phys_r32(head); b != head; b = phys_r32(b)) {
        uint32_t left = phys_r32(pool + 4);
        for (uint32_t i = 0; i < bm; i++) {
            const uint32_t byte = phys_r8(b + 8 + i);
            if (byte == 0xFFu) { left -= 8u; continue; }
            for (uint32_t bit = 0; bit < 8u && left; bit++, left--) {
                const uint32_t mask = 0x80u >> bit;
                if (byte & mask) continue;
                phys_w8(b + 8 + i, (uint8_t)(byte | mask));
                const uint32_t align = phys_r32(pool + 12), size = phys_r32(pool);
                psp_mult(i * 8u + bit, size);
                PV1 = size;
                PV0 = g1_align_up(b + bm + align + 7u, align) + psp_cpu.lo;
                return;
            }
        }
    }
    /* every block full: a new one at the head, element 0 taken */
    psp_mult(phys_r32(pool + 4), phys_r32(pool));
    const uint32_t bytes = bm + psp_cpu.lo + phys_r32(pool + 12) + 7u;
    phys_stack_push(16);
    const uint32_t fn = phys_r32(phys_r32(G1_ENGINE) + 264u);
    PA0 = bytes; PA1 = hint; PA2 = fn;
    phys_call(fn, 0x08993F24u);
    const uint32_t b = PV0;
    if (!b) { phys_stack_pop(16); PV0 = 0; return; }
    PA0 = b + 8u; PA1 = 0; PA2 = bm;
    G1_CALL(088FDBEC, 0x08993F48u);
    phys_stack_pop(16);
    const uint32_t first = phys_r32(head);
    phys_w32(b, first); phys_w32(b + 4, head);
    phys_w32(phys_r32(head) + 4, b);
    phys_w32(head, b);
    phys_w8(b + 8, 0x80u);
    const uint32_t align = phys_r32(pool + 12);
    PV0 = g1_align_up(b + bm + align + 7u, align);
}

PHYS_ENTRY(089938A8)
{
    const uint32_t pool = PA0, p = PA1, head = pool + 16u, bm = phys_r32(pool + 8);
    for (uint32_t b = phys_r32(head); b != head; b = phys_r32(b)) {
        const uint32_t data = b + bm + 8u;
        if (p < data) continue;
        psp_mult(phys_r32(pool + 4), phys_r32(pool));
        if (data + psp_cpu.lo < p) continue;
        psp_divu(p - data, phys_r32(pool));
        const uint32_t idx = psp_cpu.lo, at = b + 8u + (idx >> 3);
        const uint32_t mask = (0x80u >> (idx & 7u)) & 0xFFu;
        phys_w8(at, (uint8_t)(phys_r8(at) & ~mask));
        if (phys_r32(pool + 24) & 2u) {
            uint32_t sum = 0;   /* 08993874: the bitmap is all clear */
            for (uint32_t k = 0; k < bm; k++) sum += phys_r8(b + 8u + k);
            if (!sum) {
                const uint32_t next = phys_r32(b), prev = phys_r32(b + 4);
                phys_w32(prev, next);
                phys_w32(next + 4, phys_r32(b + 4));
                phys_stack_push(16);
                const uint32_t fn = phys_r32(phys_r32(G1_ENGINE) + 268u);
                PA0 = b; PA1 = fn;
                phys_call(fn, 0x08993990u);
                phys_stack_pop(16);
            }
        }
        PV0 = pool;
        return;
    }
    PV0 = 0;
}


PHYS_ENTRY(089941AC)
{
    const uint32_t res = PA0;
    phys_stack_push(16);
    const uint32_t dtor = phys_r32(res + 20);
    if (dtor) { PA0 = res; PA1 = dtor; phys_call(dtor, 0x089941E0u); }
    const uint32_t owner = phys_r32(res + 16);
    if (owner) phys_w32(owner, 0);
    const uint32_t next = phys_r32(res);
    if (next) {
        phys_w32(phys_r32(res + 4), next);
        phys_w32(next + 4, phys_r32(res + 4));
        const uint32_t mod = phys_r32(G1_ENGINE) + phys_r32(0x08D8D470u);
        phys_w32(mod + 4, phys_r32(mod + 4) - phys_r32(res + 8));
        g1_arena_free(phys_r32(res - 4));
    } else {
        const uint32_t fn = phys_r32(phys_r32(G1_ENGINE) + 268u);
        PA0 = phys_r32(res - 4); PA1 = fn;
        phys_call(fn, 0x0899424Cu);
    }
    phys_stack_pop(16);
    PV0 = 1;
}
