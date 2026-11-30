/* The boundary's part for the inventory's item pictures: included at the end of vrw_game.c (inside
 * its SHO_VRW block: rd32 is that file's).
 *
 * What the game did (REA 088F5434, 088F4E5C, 088F50E0; 088F54B8 calls 088F50E0 when an object's
 * item changed):
 *  - an item picture is an object of 0x90 bytes with its own world, camera and light, and a
 *    texture raster of 128 x 128 (8888) without pixels of its own: 088F4E5C points the raster's
 *    pixels at a cell of a 512 x 256 picture in the PSP's video memory 0x04170000 (four cells a
 *    row, two rows: the object's number +0x88), its place in the object (+0x64 x, +0x68 y; the
 *    size +0x5C / +0x60, the raster +0x0C);
 *  - 088F50E0(object): the camera (+0x74) begins, the item drawn into the screen's corner at twice
 *    the size (viewport 2w x 2h, cleared to 0, the item's pixels mark the stencil = the alpha),
 *    then a GE sprite shrinks the corner into the cell; the camera ends;
 *  - the inventory draws the raster as a texture every frame, its alpha the item's outline.
 *
 * Here: stage_diag.c's 088F50E0 says when it runs (vrw_game_preview); while it does, the game's
 * switch to the screen (089837A8) opens a pass into the object's cell of an effect target with
 * depth of 1024 x 512 (the PSP's picture at the Vita's twice the size: the cell is drawn 1:1 to
 * the screen), cleared to 0 (alpha 0 where no item), the switch to 0x170000 (the shrink) closes
 * it. The raster then shows its cell (vrw_texture_show_target). The GE viewport, clear and sprite
 * of 088F50E0 stay in the GE sink (not read, not repeated).
 *
 * Read from the game: the object's raster, size and place. Nothing written, no game code run. */

#define PV_W 1024u                    /* the PSP's 512 x 256 picture at twice the size */
#define PV_H 512u

static unsigned pv_target = VRW_FX_TARGET_COUNT;
static int pv_tried, pv_on, pv_open, pv_done;   /* pv_done: this call's cell drawn (vrw49: 088F50E0 switches to the screen again at its end, 0898B390(0): not a second cell) */
static uint32_t pv_object;
static struct { uint64_t calls, opened, refused, bad_object, bound, bind_failed, not_opened; } PV;

static void preview_report(const char *what){
    fprintf(stderr, "VRW PREVIEW %s calls=%llu opened=%llu refused=%llu bad_object=%llu bound=%llu bind_failed=%llu not_opened=%llu target=%u\n", what,
            (unsigned long long)PV.calls, (unsigned long long)PV.opened, (unsigned long long)PV.refused, (unsigned long long)PV.bad_object,
            (unsigned long long)PV.bound, (unsigned long long)PV.bind_failed, (unsigned long long)PV.not_opened, pv_target);
}
static void preview_close(void){
    if (pv_open) { (void)vrw_fx_resume_picture(); pv_done = 1; }
    pv_open = 0;
}
/* stage_diag.c: 088F50E0(object) starts (1) / has ended (0) */
void vrw_game_preview(uint32_t object, int on){
    if (on) { pv_on = 1; pv_open = 0; pv_done = 0; pv_object = object; PV.calls++; return; }
    preview_close();
    const int was = pv_done;
    if (pv_on && !was) PV.not_opened++;
    pv_on = 0;
    preview_report(was ? "drawn" : "skipped");
}
/* vrw_game_draw_buffer: the game's first switch to the screen inside 088F50E0 opens the cell, the
 * next switch (to 0x170000: the shrink) closes it */
static void preview_buffer(int on_screen){
    if (!pv_on) return;
    if (!on_screen) { preview_close(); return; }
    if (pv_open || pv_done) return;   /* one cell a call: the switch back to the screen after the shrink opens none */
    const uint32_t o = pv_object;
    const uint32_t raster = rd32(o + 0x0Cu), w = rd32(o + 0x5Cu), h = rd32(o + 0x60u), x = rd32(o + 0x64u), y = rd32(o + 0x68u);
    if (!raster || !w || !h || w > 256u || h > 256u || x + w > PV_W / 2u || y + h > PV_H / 2u) { PV.bad_object++; return; }
    if (!pv_tried) { pv_tried = 1; pv_target = vrw_fx_target_new_depth(PV_W, PV_H); }
    static const uint8_t none[4] = { 0, 0, 0, 0 };
    if (pv_target >= VRW_FX_TARGET_COUNT || vrw_fx_pass_room() < 2u
        || !vrw_fx_begin_region(VRW_FX_TARGET0 + pv_target, 2u * x, 2u * y, 2u * w, 2u * h, 1, none)) { PV.refused++; return; }
    pv_open = 1; PV.opened++;
    if (vrw_texture_show_target(raster, VRW_FX_TARGET0 + pv_target, 2u * x, 2u * y, 2u * w, 2u * h)) PV.bound++; else PV.bind_failed++;
}
