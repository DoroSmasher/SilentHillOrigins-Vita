/* The Vita RenderWare driver: blending (step 1, blend). Rules: VRW_RULES_RU.md.
 *
 * - The blend equation, the driver's own setting (vrw_blend_equation, vrw_blend.h): add,
 *   subtract (source - destination), reverse subtract (destination - source), min, max: the
 *   GPU's fixed-function equations. Min and max take no factors (min / max of source and
 *   destination): their draws get factors ONE / ONE, so the result is the same whether a GPU
 *   applies factors to them or not. Any other equation is refused (0 to the caller, the
 *   equation stays as it was), counted, the first ones logged; it is never drawn as another.
 * - Blend factors of the render states: RenderWare's eleven; any other value is refused by
 *   vrw_state_set (counted here), the state keeps its value.
 * - An object's own blend (vrw_blend.h): applied to its 3D draws over the render states.
 *   FADE draws at opacity k = alpha / 255: the GPU has no constant blend colour, so k goes into
 *   the draw's colour alpha (the fragment alpha becomes its own alpha x k, blended source alpha /
 *   one minus source alpha) and the alpha test's reference is scaled by k (own alpha >= ref is
 *   own alpha x k > ref x k - 0.5 on the 0..255 scale the fragment program rounds to). Exact
 *   where the object's own alpha is 1 (opaque meshes, the solid texels of cut-out ones); where
 *   it is below 1 the weights are own alpha x k instead of k (such draws are counted:
 *   fade_partial). */
#include <stdint.h>
#include <stdio.h>
#include "vrw_internal.h"
#include "vrw_cpu.h"
#include "vrw_blend_int.h"

/* RwBlendFunction: 1 zero .. 11 source alpha saturated */
enum { RW_BLEND_FIRST = 1, RW_BLEND_LAST = 11 };

/* the own blend in force and the blend equation (vrw_blend_equation). split: the game thread's (BL0) and the scene
 * builder's (BL1, a mark's capture: vrw_blend_use); vrw_internal.h vrw_blend_state */
static vrw_blend_state BL0 = { .eq = VRW_EQ_ADD }, BL1 = { .eq = VRW_EQ_ADD };
static inline vrw_blend_state *bl(void){ return vrw_sp_here() ? &BL1 : &BL0; }
void vrw_blend_capture(vrw_blend_state *out){ *out = BL0; }
void vrw_blend_use(const vrw_blend_state *in){ BL1 = *in; }
#define O (*bl())
unsigned vrw_object_blend_kind(void){ VQ_SYNC(); return O.kind; }   /* vrw91 */
static const char *const eq_name[5] = { "add", "subtract", "reverse_subtract", "min", "max" };
static struct {
    uint64_t sets[VRW_OBJ_BLEND_KINDS], refused, draws[VRW_OBJ_BLEND_KINDS], fade_test, fade_partial, fade_zero, left_on,
             eq_sets, eq_bad, minmax_draws, factor_refused;
} C;

static int vrw_object_blend_cpu_(unsigned kind, unsigned alpha, int test, unsigned ref);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_object_blend(unsigned kind, unsigned alpha, int test, unsigned ref){ VQ_SYNC(); VRW_CPU_T0(VRW_CPU_STATE); const int r_ = vrw_object_blend_cpu_(kind, alpha, test, ref); VRW_CPU_T1(VRW_CPU_STATE); return r_; }
static int vrw_object_blend_cpu_(unsigned kind, unsigned alpha, int test, unsigned ref){
    if (kind >= VRW_OBJ_BLEND_KINDS) { C.refused++; return 0; }
    O.kind = kind; O.alpha = alpha > 255u ? 255u : alpha; O.test = test != 0; O.ref = ref > 255u ? 255u : ref;
    C.sets[kind]++;
    return 1;
}

/* the blend equation (vrw_blend.h): the driver's own numbering, mapped to the job's equations */
_Static_assert(VRW_BLEND_EQS == 5, "vrw_blend.h equations");
static int vrw_blend_equation_cpu_(unsigned value);   /* vrw70: the driver's time on the game thread (vrw_cpu.h) */
int vrw_blend_equation(unsigned value){
    VRW_CPU_T0(VRW_CPU_STATE);
    int r_;
    if (!rec_ && vq_take()) { r_ = value < VRW_BLEND_EQS; vq_put_eq(value); }   /* vrw172: queued (vrw171d: 11 a frame, 9 waits; split: never the builder's) */
    else { VQ_SYNC(); r_ = vrw_blend_equation_cpu_(value); }
    VRW_CPU_T1(VRW_CPU_STATE); return r_;
}
int vrw_blend_equation_apply(unsigned value){ return vrw_blend_equation_cpu_(value); }
static int vrw_blend_equation_cpu_(unsigned value){
    uint8_t *const eqp = &bl()->eq;
#define eq (*eqp)
    static const uint8_t e[VRW_BLEND_EQS] = { VRW_EQ_ADD, VRW_EQ_SUBTRACT, VRW_EQ_REVERSE_SUBTRACT, VRW_EQ_MIN, VRW_EQ_MAX };
    if (value >= VRW_BLEND_EQS) {
        C.eq_bad++;
        if (C.eq_bad <= 8u) fprintf(stderr, "VRW BLEND equation %u refused, %s stays\n", value, eq_name[eq]);
        return 0;
    }
    eq = e[value]; C.eq_sets++;
    return 1;
#undef eq
}
/* vrw171: the same test, nothing counted (the game thread's answer while the queue is on) */
int vrw_blend_factor_valid(uint32_t v){ return v >= RW_BLEND_FIRST && v <= RW_BLEND_LAST; }
/* vrw_state_set: a source / destination blend value it may keep */
int vrw_blend_factor_ok(uint32_t v){ VQ_SYNC();
    if (v >= RW_BLEND_FIRST && v <= RW_BLEND_LAST) return 1;
    C.factor_refused++;
    return 0;
}

/* every draw's equation (state_of): min and max without factors */
void vrw_blend_cmd(vrw_cmd *c){ VQ_SYNC();
    const uint8_t eq = bl()->eq;
    c->eq = eq;
    if (eq == VRW_EQ_MIN || eq == VRW_EQ_MAX) { c->src = c->dst = VRW_BLEND_ONE; C.minmax_draws++; }
}

/* a 3D draw under an object's own blend (vrw_draw_3d, after the render states and the blend-on
 * rule): changes the draw's blend, colour mask and alpha test; *translucent is set for a fade
 * (the draw is not opaque whatever its colours); returns the factor of the draw's colour alpha
 * (1 = unchanged). own_alpha: the texture has transparent texels. */
float vrw_blend_object(vrw_cmd *c, int *translucent, int own_alpha){ VQ_SYNC();
    const vrw_blend_state ob = *bl();   /* (split: the calling producer's) */
    switch (ob.kind) {
    case VRW_OBJ_BLEND_ADD:
        c->src = VRW_BLEND_SRC_ALPHA; c->dst = VRW_BLEND_ONE; c->eq = VRW_EQ_ADD;
        C.draws[VRW_OBJ_BLEND_ADD]++;
        return 1.0f;
    case VRW_OBJ_BLEND_DEPTH_ONLY:
        c->colour_mask = 0; c->blend_on = 0;
        C.draws[VRW_OBJ_BLEND_DEPTH_ONLY]++;
        return 1.0f;
    case VRW_OBJ_BLEND_FADE: {
        const float k = (float)ob.alpha / 255.0f;
        c->blend_on = 1; c->src = VRW_BLEND_SRC_ALPHA; c->dst = VRW_BLEND_ONE_MINUS_SRC_ALPHA; c->eq = VRW_EQ_ADD;
        if (ob.test) {   /* own alpha >= ref, on the scaled alpha: "greater than" ref x k - 0.5 */
            c->at_on = 1; c->at_lt = 0; c->at_eq = 0; c->at_gt = 1; c->at_ref = (float)ob.ref * k - 0.5f;
            C.fade_test++;
        } else c->at_on = 0;
        if (*translucent || own_alpha) C.fade_partial++;
        if (!ob.alpha) C.fade_zero++;
        *translucent = 1;
        C.draws[VRW_OBJ_BLEND_FADE]++;
        return k;
    }
    default:
        return 1.0f;
    }
}

/* the frame's end (vrw_draw_next): a frame starts with the render states */
void vrw_blend_frame(void){ VQ_SYNC();
    if (BL0.kind != VRW_OBJ_BLEND_STATES) { C.left_on++; BL0.kind = VRW_OBJ_BLEND_STATES; }
}

/* once in 300 frames (vrw_draw_report runs every 60th) */
void vrw_blend_report(void){ VQ_SYNC();
    if (vrw_frames_shown() % 300u) return;
    fprintf(stderr, "VRW BLEND own_sets add=%llu depth=%llu fade=%llu states=%llu refused=%llu draws add=%llu depth=%llu fade=%llu "
            "fade_test=%llu fade_partial=%llu fade_zero=%llu left_on=%llu eq=%s eq_sets=%llu eq_refused=%llu "
            "minmax_draws=%llu factor_refused=%llu\n",
            (unsigned long long)C.sets[VRW_OBJ_BLEND_ADD], (unsigned long long)C.sets[VRW_OBJ_BLEND_DEPTH_ONLY],
            (unsigned long long)C.sets[VRW_OBJ_BLEND_FADE], (unsigned long long)C.sets[VRW_OBJ_BLEND_STATES], (unsigned long long)C.refused,
            (unsigned long long)C.draws[VRW_OBJ_BLEND_ADD], (unsigned long long)C.draws[VRW_OBJ_BLEND_DEPTH_ONLY],
            (unsigned long long)C.draws[VRW_OBJ_BLEND_FADE], (unsigned long long)C.fade_test, (unsigned long long)C.fade_partial,
            (unsigned long long)C.fade_zero, (unsigned long long)C.left_on, eq_name[BL0.eq < 5u ? BL0.eq : 0u], (unsigned long long)C.eq_sets,
            (unsigned long long)C.eq_bad, (unsigned long long)C.minmax_draws,
            (unsigned long long)C.factor_refused);
}
