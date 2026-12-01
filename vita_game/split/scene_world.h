/* Core split P3 (2026-11-20): the world sectors of a scene pass, snapshot on CPU0, drawn on CPU1.
 * Packet: scene_packet.h (sp_sector). Implementation: scene_world.c.
 *
 * CPU0 (inside world_scene_native.c's walks, in place of the guest call 089621B8 per sector):
 *   sw_frame_open(f)                    once per packet, right after sp_open (frees copies retired two packets ago)
 *   sw_snapshot_pass(f, p, world, site, plain)   at a pass's start (08CF8298 already set): 1 = this file takes the
 *                                       pass's sectors, 0 = the guest path for the whole pass (reason counted)
 *   sw_snapshot_sector(f, p, sector)    per visible sector with polygons: 1 drawn (in the packet, or nothing to draw),
 *                                       0 hidden by the PVS (no objects either), -1 = call 089621B8 for this sector
 *                                       (reinstance, overflow, ...; reason counted)
 *   sw_snapshot_pass_end(f, p)          after the walk
 *   sw_zone_drop(world)                 the world is destroyed (08962BB8): its copies retire
 * CPU1 (between vrw_split_begin / vrw_split_end of the pass's mark):
 *   sw_draw_pass(f, p)                  the pass's sectors through vrw_lights_set / vrw_mesh_draw; reads only the
 *                                       packet and the resident copies */
#ifndef SCENE_WORLD_H
#define SCENE_WORLD_H
#include <stdint.h>
#include "scene_packet.h"

void     sw_frame_open(sp_frame *f);
int      sw_zone_load(uint32_t world);
void     sw_zone_drop(uint32_t world);
void     sw_room(int on);   /* round 2: the room function 0887FC84 runs (next to vrw_game_room, stage_diag.c:178) */
int      sw_snapshot_pass(sp_frame *f, sp_pass *p, uint32_t world, uint32_t site, int plain);
int      sw_snapshot_sector(sp_frame *f, sp_pass *p, uint32_t sector);
void     sw_snapshot_pass_end(sp_frame *f, sp_pass *p);
unsigned sw_draw_pass(const sp_frame *f, const sp_pass *p);
#endif
