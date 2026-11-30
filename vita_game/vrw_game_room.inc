/* The boundary's part of the room function (REA 0887FC84): included at the end of vrw_game.c.
 *
 * Spot step: the room has no light map any more (vrw_game_spot.inc). Its picture is drawn lit and its
 * lamps are the driver's spot lights; the room function's light map calls are skipped
 * (flash293.c sho_flash293_skip). What stays here: stage_diag.c's 0887FC84 says when the room
 * function runs (vrw_game_room): room_on (the room's picture is lit, vrw_mode_unlit), the mirror's
 * stencil test ends with it; the draw buffer hook (vrw_game_draw_buffer) ticks the coverage journal.
 * Nothing read, nothing written, no game code run. */

static int room_on;
const char *game_debug_location(char *out, size_t n);   /* vrw_game_cov.inc */
#include "vrw_game_cov.inc"   /* vrw60: the coverage run's journal */
/* stage_diag.c: 0887FC84 starts (1) / has ended (0) */
static void mirror_room_end(void);   /* vrw_game_mirror.inc: the reflection's stencil test off */
void vrw_game_room(int on){
    if (on) { room_on = 1; return; }
    mirror_room_end();
    room_on = 0;
}
/* vrw_game_draw_buffer: the buffer the game draws into now (after vrw_draw_buffer) */
static void room_buffer(uint32_t fbp, int on_screen){
    fog_buffer(fbp, on_screen);   /* vrw90: the scene's depth in the fog mask (vrw_game_fog.inc) */
    cov_tick();   /* vrw60 */
}
