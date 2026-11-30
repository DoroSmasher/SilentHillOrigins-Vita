/* The boundary's part of step 1, blend: two renderers of the game's transparent list drawn with
 * the driver's own blend of an object (vrw/vrw_blend.h). Included at the end of vrw_game.c (its
 * helpers rd32 / call); the two functions replace the game's (prepare_vrw.py TABLE).
 *
 * The transparent list (088E1034 walks it, 088E0D2C draws an entry): an entry of kind 0 is an
 * atomic drawn by one of seven renderers, table 089F5424[mode], mode = the atomic's list block
 * +0x10 (0..6). Renderers 0-4 set render states (vrw_state_set already has them) and call
 * 088E0A20. Renderers 5 and 6 set the GE's blend unit directly and mark the PSP driver's blend
 * as clean so that it does not overwrite it; under the Vita driver that blend was lost:
 *   5 (088E1640)  additive: source x source alpha + destination (GE fixed white destination)
 *   6 (088E16A8)  fade (088E1830 puts an atomic in mode 6 while its alpha < 255, the old mode
 *                 kept in block +4): pass 1 depth only (colour kept, depth write on), pass 2
 *                 constant alpha a = block +0 (source x a + destination x (1 - a), depth write
 *                 off), alpha test "alpha >= 0x80" unless the old mode was 4 (opaque: none)
 * Here the same, with the driver's API: vrw_object_blend around the draws, the depth write as
 * the render state (vrw_state_set 8), the atomic drawn by the game's 088E0A20 (its default render
 * callback *089F5448, then block +0x1C = drawn): a call into game code, listed below.
 *
 * Reads (read only): *089F5440 (the list block's offset in an atomic), block +0 (alpha), +4 (the
 * old mode, low 16 bits). Game code called: 088E0A20 (once for 5, twice for 6). Not done (the
 * GE side of the originals): the GE blend / fixed colours / alpha test words and the PSP driver's
 * dirty bits 08D8B3F8 (0x600, 0x0C000000): under the Vita driver nothing reads them for these
 * draws. */
#include "vrw/vrw_blend.h"

#define VRW_LIST_OFFSET 0x089F5440u   /* the list block's offset in an atomic (RenderWare plugin) */
#define VRW_LIST_DRAW 0x088E0A20u     /* draw one list atomic (the game's) */
enum { VRW_RS_ZWRITE = 8u, VRW_LIST_OPAQUE = 4u, VRW_LIST_CUT = 0x80u };

static void list_draw(uint32_t atomic){ const uint32_t a[1] = { atomic }; (void)call(VRW_LIST_DRAW, a, 1); }

/* 088E1640 (atomic): additive */
int vrw_game_list_add(uint32_t atomic){
    (void)vrw_object_blend(VRW_OBJ_BLEND_ADD, 255u, 0, 0u);
    list_draw(atomic);
    (void)vrw_object_blend(VRW_OBJ_BLEND_STATES, 255u, 0, 0u);
    return 0;
}

/* 088E16A8 (atomic): fade, two passes */
int vrw_game_list_fade(uint32_t atomic){
    const uint32_t off = rd32(VRW_LIST_OFFSET);
    if (!atomic || (int32_t)off <= 0) return 0;   /* 088E0A20 draws nothing for no atomic; no block: nothing to read */
    const uint32_t alpha = rd32(atomic + off), old_mode = rd32(atomic + off + 4u) & 0xFFFFu;
    (void)vrw_object_blend(VRW_OBJ_BLEND_DEPTH_ONLY, 255u, 0, 0u);
    (void)vrw_state_set(VRW_RS_ZWRITE, 1u);
    list_draw(atomic);
    (void)vrw_state_set(VRW_RS_ZWRITE, 0u);
    (void)vrw_object_blend(VRW_OBJ_BLEND_FADE, alpha > 255u ? 255u : alpha, old_mode != VRW_LIST_OPAQUE, VRW_LIST_CUT);
    list_draw(atomic);
    (void)vrw_object_blend(VRW_OBJ_BLEND_STATES, 255u, 0, 0u);
    return 0;
}
