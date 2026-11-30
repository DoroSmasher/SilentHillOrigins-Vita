/* The Vita RenderWare driver: an object's own blend (step 1, blend). Rules: VRW_RULES_RU.md.
 *
 * Part of the driver's interface (vrw_driver.h includes it). Some objects are drawn with a
 * blend of their own that is not a render state: the game sets it for one object's draws and
 * leaves the render states as they were. vrw_object_blend names that blend for the 3D draws
 * (vrw_mesh_draw) that follow, until it is called again with VRW_OBJ_BLEND_STATES; a frame
 * starts with the render states (an own blend still on at the frame's end is counted).
 *
 *   STATES      the render states decide (as without this call)
 *   ADD         colour = source x source alpha + destination (an additive glow); depth,
 *               alpha test, cull and fog from the render states
 *   DEPTH_ONLY  the colour buffer is not written; depth as the render states say (the first
 *               pass of a fade: the object's nearest surfaces into the depth buffer)
 *   FADE        the object at opacity alpha / 255: colour = source x opacity + destination x
 *               (1 - opacity); test != 0: only fragments whose own alpha (texture x colour,
 *               0..255) is at least ref are drawn, test 0: no alpha test; depth from the
 *               render states (the second pass of a fade: depth write off, the depth test
 *               keeps the surfaces of the first pass)
 *
 * 1 = done, 0 = refused (an unknown kind, counted). */
#ifndef VRW_BLEND_H
#define VRW_BLEND_H
#include <stdint.h>

enum { VRW_OBJ_BLEND_STATES, VRW_OBJ_BLEND_ADD, VRW_OBJ_BLEND_DEPTH_ONLY, VRW_OBJ_BLEND_FADE, VRW_OBJ_BLEND_KINDS };
int vrw_object_blend(unsigned kind, unsigned alpha, int test, unsigned ref);
/* the blend equation of the draws that follow (until the next call; a run starts with ADD):
 * colour = source x src factor (op) destination x dst factor; MIN and MAX take no factors.
 * 1 = set, 0 = refused (an equation outside this list: counted, the equation stays) */
enum { VRW_BLEND_EQ_ADD, VRW_BLEND_EQ_SUBTRACT, VRW_BLEND_EQ_REVERSE_SUBTRACT, VRW_BLEND_EQ_MIN, VRW_BLEND_EQ_MAX, VRW_BLEND_EQS };
int vrw_blend_equation(unsigned eq);
#endif
