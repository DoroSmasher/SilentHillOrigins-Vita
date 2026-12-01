/* Core split, stage 1, P4 (2026-11-20): the objects (atomics) of a scene pass and the transparent list, split in two
 * halves (packet: scene_packet.h objects section).
 *
 * CPU0 (the game thread), at the places the game drew:
 *   world_scene_native.c sho_ws_08965B9C (the group walk): so_walk_begin once, so_snapshot_atomic per atomic in place
 *     of its render callback (+0x48), so_walk_end; hot_c_native.c sho_gfx_088E1034 (the list flush):
 *     so_snapshot_transparent in place of the whole flush; stage_diag.c psp_func_0887FC84: so_room around the room
 *     function (vrw_game_room's room_on, which vrw_game.c keeps static).
 *   They do the game's own writes (the "drawn" flag, the list push, material animation, DMorph weights, instancing /
 *   LRU, the skin palette) and copy what the draw needs into the packet. 0 = not taken: the caller runs the game's
 *   path as before (counted by reason, "SPLIT OBJECTS" every 600 frames).
 * CPU1 (sp_scene, scene_cpu1.c), between vrw_split_begin / vrw_split_end: so_draw_pass draws a pass's objects (and
 *   its transparent list when the pass is a list flush) from the packet and the resident mesh copies only. */
#ifndef SCENE_OBJECTS_H
#define SCENE_OBJECTS_H
#include <stdint.h>
#include "scene_packet.h"

/* sp_object.path: which render callback the pipeline's T[8] reaches under VRW (prepare_vrw.py TABLE) */
enum { SO_PATH_STATIC = 1,     /* 0896B728 -> vrw_game_mesh_render */
       SO_PATH_SKIN,           /* 089534A8 (08952790 with the GE skin bit) -> vrw_game_skin_render */
       SO_PATH_MATFX,          /* 0894DF94 (08951FFC without it) -> vrw_game_matfx_render */
       SO_PATH_MATFX_SKIN };   /* 08952074 (08951FFC with it) -> vrw_game_matfx_skin_render */
/* sp_atomic.renderer: the transparent list's renderers by what they do (the function read from 089F5424[k] at run
 * time, so the table's order is not assumed; REA 0x88e1448.c .. 0x88e16a8.c) */
enum { SO_R_ALPHA,             /* 088E1448, 088E14A4: src 5, dst 6 */
       SO_R_ADD_STATES,        /* 088E1500: src 5, dst 2 */
       SO_R_REVSUB,            /* 088E155C: src 5, dst 2, blend equation reverse subtract around the draw (0897F17C(4,2)/(4,0)) */
       SO_R_BACK_SRC2,         /* 088E15D0: cull 2, src 2, dst 1 */
       SO_R_ADD_OBJ,           /* 088E1640 = vrw_game_list_add: the driver's additive object blend */
       SO_R_FADE,              /* 088E16A8 = vrw_game_list_fade: depth pass, then constant alpha */
       SO_R_PTX,               /* round 2: a kind-1 list entry (088F3124, ptx_native.c): its particle sets (vrw_game_ptx_draw) */
       SO_R_KINDS, SO_R_NONE = 0xFF };
/* sp_pass.objects. Round 2: the list flush is cut into runs: the entries CPU1 draws (kind 0, kind 1 when captured) are
 * the runs' items, each run a pass (a mark at its place); an entry CPU1 cannot draw (kinds 3 and 4, a kind 0 of an
 * unknown pipeline) is drawn by the game's 088E0D2C on CPU0 between two runs, so the list's order is the game's. */
enum { SO_PASS_WALK = 1, SO_PASS_LIST = 2, SO_PASS_SORTED = 4 };

/* ---- CPU0 ---- */
void so_room(int on);
/* the group walk 08965B9C(mask, mode, callback): call after it stored 08CF8298 = mode | 0x40000000. 0 = run this
 * walk the old way (a pass callback: the lamp passes; no prepare export; the light table full) */
int  so_walk_begin(sp_frame *f, sp_pass *p, uint32_t mask, uint32_t mode, uint32_t callback);
/* one atomic of the walk in place of its +0x48 callback: 1 = done (written, copied), 0 = call +0x48 as before */
int  so_snapshot_atomic(sp_frame *f, sp_pass *p, uint32_t atomic);
void so_walk_end(sp_frame *f, sp_pass *p);
/* the whole flush 088E1034(sort) in place of the game's: 1 = done (list head cleared as 088E1034 does), 0 = run it */
int  so_snapshot_transparent(sp_frame *f, sp_pass *p, uint32_t sort);

/* ---- CPU1 ---- */
void so_draw_pass(const sp_frame *f, const sp_pass *p);
void so_draw_transparent(const sp_frame *f, const sp_pass *p);   /* so_draw_pass calls it for a list pass */
#endif
