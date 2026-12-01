/* Fable PX G1: the physics world's object sets and its broadphase glue.
 * An object's index is u16 obj+32; a set is a bit array (bit i of word
 * i/32). The broadphase proper (089BBxxx/089BCxxx) is guest code.
 *
 *   0899EBC8 CollectBoundedIndexedObjectPairs(world, i, out, max, buf, seen):
 *            object i = word(word(world+80) + 4i); if its group (obj+36) has
 *            it in set +100 or +92: mark i in `seen`, ask the broadphase
 *            (089BB410(word world+84, i, buf, word(world+8) & 1)) for the
 *            overlapping indices into buf (u16), write up to max pair records
 *            {obj_i, 0x8000 (u16), obj_j, 0x8000 (u16), 0} of 20 bytes.
 *            v0 = records written.
 *   0899EFA4 ReplacePhysicsObjectBroadphaseBounds(bp, obj, bounds): remove
 *            the object from the broadphase if it is in (set bp+104), insert
 *            it again with bounds when non-null; the set bit follows.
 *   0899F090 ForwardPayloadForMarkedObjectIndex(bp, obj, x): 089BCA84 when
 *            in; v0 = x or 0.
 *   0899F0F0 ForwardPhysicsBroadphaseObjectOperation(bp, obj): 089BCF60.
 *   0899ED58 CollectPhysicsBroadphasePairs(world, objs, n, out, max, mask):
 *            for every object the overlaps of 089BB410 (into word world+128,
 *            the seen set word world+112 cleared first, then each object
 *            marked), a pair with an unseen object kept when mask is 15 or
 *            mask has the bit of (in set +100, in set +92): 1 both, 2 not
 *            +100, 4 not +92, 8 neither; stops at max. v0 = pairs.
 *   0899E604 DeactivateIndexedObjectAndClearMembership(world, obj): when
 *            active in its group's set +96: vtable[20](obj), clear it in the
 *            world's set +96, world+76 -= 1. v0 = obj.
 *   0899E780 ActivatePhysicsObjectIfCapacityAllows(world, obj): already
 *            active: obj; else when world+76 < world+72 and vtable[16](obj)
 *            succeeds: set the bit, clear the flag 08CF9010, world+76 += 1,
 *            v0 = obj; a refused activation sets the flag (v0 = 0). */
#include "g1_common.h"
#include "g5_api.h"

void psp_func_089BB410(void), psp_func_089BCAFC(void), psp_func_089BC78C(void), psp_func_089BCA84(void),
     psp_func_089BCF60(void);

static inline uint32_t g1_set_word(uint32_t set_base, uint32_t i) { return set_base + (i >> 5) * 4u; }
static inline int g1_in_set(uint32_t set_base, uint32_t i) { return (phys_r32(g1_set_word(set_base, i)) >> (i & 31u)) & 1u; }

uint32_t g1_collect_pairs(uint32_t world, uint32_t i, uint32_t out, uint32_t max, uint32_t buf, uint32_t seen)
{
    const uint32_t obj = phys_r32(phys_r32(world + 80) + (i << 2)), grp = phys_r32(obj + 36);
    if (!grp) return 0;
    const uint32_t oi = phys_r16(obj + 32);
    if (!g1_in_set(phys_r32(grp + 100), oi) && !g1_in_set(phys_r32(grp + 92), oi)) return 0;
    const uint32_t w = seen + (i >> 5) * 4u;
    phys_w32(w, phys_r32(w) | (1u << (i & 31u)));
    phys_stack_push(32);
    const uint32_t n = g5_collect_partners(phys_r32(world + 84), i & 0xFFFFu, buf, seen, phys_r32(world + 8) & 1u, NULL);
    phys_stack_pop(32);
    uint32_t count = 0, rec = out;
    const uint32_t m = n < max ? n : max, table = phys_r32(world + 80);
    uint8_t *o = m && m < 0x10000u ? phys_map(out, 20u * m) : NULL;
    const uint8_t *b = n < 0x10000u ? phys_map(buf, 2u * n) : NULL;
    if (o && b && g1_apart(out, 20u * m, buf, 2u * n) && g1_apart(out, 20u * m, world + 80, 4)) {
        const uint32_t sa = table + (i << 2);
        if (g1_apart(out, 20u * m, sa, 4)) {
            const uint32_t self = phys_r32(sa);
            for (; count < m; count++) {   /* the table entries are read after the earlier records */
                const uint32_t ja = table + ((uint32_t)phys_ld16(b, 2u * count) << 2);
                if (!g1_apart(out, 20u * m, ja, 4)) break;
                uint8_t *r = o + 20u * count;
                phys_st16(r, 4, 0x8000u); phys_st16(r, 12, 0x8000u);
                phys_st32(r, 0, self); phys_st32(r, 16, 0); phys_st32(r, 8, phys_r32(ja));
            }
            if (count) phys_dirty(out, 20u * count);
            if (count == m) return count;
            rec = out + 20u * count;   /* finish an aliased tail the slow way */
        }
    }
    for (uint32_t k = count; k < n; k++) {   /* in the MIPS's access order (out may meet buf) */
        const uint32_t j = phys_r16(buf + 2u * k);
        if (count >= max) continue;
        phys_w16(rec + 4, 0x8000u);
        const uint32_t self = phys_r32(phys_r32(world + 80) + (i << 2));
        phys_w16(rec + 12, 0x8000u);
        phys_w32(rec, self);
        const uint32_t other = phys_r32(phys_r32(world + 80) + (j << 2));
        phys_w32(rec + 16, 0);
        phys_w32(rec + 8, other);
        rec += 20u; count++;
    }
    return count;
}
PHYS_ENTRY(0899EBC8) { PV0 = g1_collect_pairs(PA0, PA1, PA2, PA3, PT0, PT1); }

uint32_t g1_broadphase_replace_bounds(uint32_t bp, uint32_t obj, uint32_t bounds)
{
    phys_stack_push(32);
    uint32_t oi = phys_r16(obj + 32);
    if (g1_in_set(phys_r32(bp + 104), oi)) {
        g5_tree_remove(phys_r32(bp), oi, NULL);
        oi = phys_r16(obj + 32);
    }
    if (bounds) {
        g5_tree_update(phys_r32(bp), oi, bounds, NULL);
        oi = phys_r16(obj + 32);
        const uint32_t w = g1_set_word(phys_r32(bp + 104), oi);
        phys_w32(w, phys_r32(w) | (1u << (oi & 31u)));
    } else {
        const uint32_t w = g1_set_word(phys_r32(bp + 104), oi);
        phys_w32(w, phys_r32(w) & ~(1u << (oi & 31u)));
    }
    phys_stack_pop(32);
    return bp;
}
#if defined(SHO_BENCH_REC) && !defined(PHYS_SHADOW)
extern void (*sho_rec_kin_hook)(uint32_t kind, uint32_t inst, uint32_t a, uint32_t b);   /* rec1: sho_rec_sim.c; guest calls only (the step's own go to the C function) */
PHYS_ENTRY(0899EFA4) { if (sho_rec_kin_hook) sho_rec_kin_hook(2u, PA1, PA0, PA2); PV0 = g1_broadphase_replace_bounds(PA0, PA1, PA2); }
#else
PHYS_ENTRY(0899EFA4) { PV0 = g1_broadphase_replace_bounds(PA0, PA1, PA2); }
#endif

uint32_t g1_broadphase_payload(uint32_t bp, uint32_t obj, uint32_t x)
{
    const uint32_t oi = phys_r16(obj + 32);
    if (!g1_in_set(phys_r32(bp + 104), oi)) return 0;
    phys_stack_push(16);
    g5_tree_box(phys_r32(bp), oi, x);
    phys_stack_pop(16);
    return x;
}
PHYS_ENTRY(0899F090) { PV0 = g1_broadphase_payload(PA0, PA1, PA2); }

uint32_t g1_broadphase_operation(uint32_t bp, uint32_t obj)
{
    phys_stack_push(16);
    const uint32_t group = g5_tree_group(phys_r32(bp), phys_r16(obj + 32));
    phys_stack_pop(16);
    return group;
}
PHYS_ENTRY(0899F0F0) { PV0 = g1_broadphase_operation(PA0, PA1); }

uint32_t g1_collect_broadphase_pairs(uint32_t world, uint32_t objs, uint32_t n, uint32_t out, uint32_t max, uint32_t mask)
{
    if (!mask) return 0;
    for (uint32_t k = 0; k < phys_r32(world + 4); k++) phys_w32(phys_r32(world + 112) + 4u * k, 0);
    phys_stack_push(64);
    uint32_t count = 0;
    for (uint32_t k = 0; k < n; k++) {
        const uint32_t oi = phys_r16(phys_r32(objs + 4u * k) + 32);
        const uint32_t m = g5_collect_partners(phys_r32(world + 84), oi, phys_r32(world + 128), phys_r32(world + 112),
                                               phys_r32(world + 8) & 1u, NULL);
        const uint32_t w = g1_set_word(phys_r32(world + 112), oi);
        phys_w32(w, phys_r32(w) | (1u << (oi & 31u)));
        uint32_t rec = out + 20u * count;
        for (uint32_t j = 0; j < m; j++) {
            const uint32_t other = phys_r16(phys_r32(world + 128) + 2u * j);
            if (g1_in_set(phys_r32(world + 112), other)) continue;
            if (mask != 15u) {
                const uint32_t bit = 1u << (other & 31u), wo = (other >> 5) * 4u;
                const uint32_t t3 = !(phys_r32(phys_r32(world + 100) + wo) & bit) + 1u;
                const uint32_t t1 = 2u * !(phys_r32(phys_r32(world + 92) + wo) & bit);
                if (!(mask & (t3 << t1))) continue;
            }
            const uint32_t table = phys_r32(world + 80);
            const uint32_t self = phys_r32(table + (oi << 2));
            phys_w16(rec + 4, 0x8000u);
            phys_w32(rec, self);
            const uint32_t o = phys_r32(phys_r32(world + 80) + (other << 2));
            phys_w16(rec + 12, 0x8000u);
            phys_w32(rec + 8, o);
            phys_w32(rec + 16, 0);
            rec += 20u;
            if (++count == max) { phys_stack_pop(64); return count; }
        }
    }
    phys_stack_pop(64);
    return count;
}
PHYS_ENTRY(0899ED58) { PV0 = g1_collect_broadphase_pairs(PA0, PA1, PA2, PA3, PT0, PT1); }

#ifdef PHYS_SHADOW
#define PHYS_SHADOW_BUILD 1
#else
#define PHYS_SHADOW_BUILD 0
#endif
uint32_t g1_deactivate_object(uint32_t world, uint32_t obj)
{
    const uint32_t grp = phys_r32(obj + 36);
    if (!grp || !g1_in_set(phys_r32(grp + 96), phys_r16(obj + 32))) return obj;
    if (phys_r32(obj) == 0x08CF8FD8u && !PHYS_SHADOW_BUILD) {
        /* mc round 2: the physics object's "deactivate" (vtable +20 08997898) as C: its body goes
         * back on its world's free list (0899DA44 -> 0899E52C), the part forgets it, the class's
         * live count (vtable +12) goes down */
        const uint32_t part = phys_r32(obj + 16), ref = phys_r32(part + 4), bw = phys_r32(ref);
        const uint32_t n = phys_r32(bw + 0x2C);
        phys_w32(bw + 0x2C, n + 1u);
        phys_w32(phys_r32(bw + 0x28) + 4u * n, ref);
        phys_w32(part + 4, 0);
        phys_w32(0x08CF8FD8u + 12u, phys_r32(0x08CF8FD8u + 12u) - 1u);
    } else {
        phys_stack_push(16);
        const uint32_t fn = phys_r32(phys_r32(obj) + 20);
        PA0 = obj; PA1 = fn;
        phys_call(fn, 0x0899E670u);
        phys_stack_pop(16);
    }
    const uint32_t oi = phys_r16(obj + 32), w = g1_set_word(phys_r32(world + 96), oi);
    phys_w32(w, phys_r32(w) & ~(1u << (oi & 31u)));
    phys_w32(world + 76, phys_r32(world + 76) - 1u);
    return obj;
}
PHYS_ENTRY(0899E604) { PV0 = g1_deactivate_object(PA0, PA1); }

uint32_t g1_activate_object(uint32_t world, uint32_t obj)
{
    const uint32_t grp = phys_r32(obj + 36);
    if (grp && g1_in_set(phys_r32(grp + 96), phys_r16(obj + 32))) return obj;
    uint32_t r = 0;
    if (phys_r32(world + 76) < phys_r32(world + 72)) {
        phys_stack_push(16);
        const uint32_t fn = phys_r32(phys_r32(obj) + 16);
        PA0 = obj; PA1 = fn;
        phys_call(fn, 0x0899E80Cu);
        phys_stack_pop(16);
        if (PV0) {
            const uint32_t oi = phys_r16(obj + 32), w = g1_set_word(phys_r32(world + 96), oi);
            phys_w32(w, phys_r32(w) | (1u << (oi & 31u)));
            phys_w32(0x08CF9010u, 0);
            phys_w32(world + 76, phys_r32(world + 76) + 1u);
            r = obj;
        } else if (!phys_r32(0x08CF9010u)) phys_w32(0x08CF9010u, 1);
    }
    return r;
}
PHYS_ENTRY(0899E780) { PV0 = g1_activate_object(PA0, PA1); }
