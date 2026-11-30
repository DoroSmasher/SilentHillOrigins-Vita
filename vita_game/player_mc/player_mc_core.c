/* player_mc core: the decisions of the player's per-frame senses (see player_mc.h).
 * Plain C over host structs: no guest memory, no guest calls; safe on any core.
 * Behaviour from the REA pseudocode of 08833A64, 08835504, 0888ED54, 08833528. */
#include <math.h>
#include "player_mc.h"

static inline pmc_v3 v_sub(pmc_v3 a, pmc_v3 b){ pmc_v3 r = { a.x - b.x, a.y - b.y, a.z - b.z }; return r; }
static inline float v_len(pmc_v3 a){ return sqrtf(a.x * a.x + a.y * a.y + a.z * a.z); }
static inline float clamp01(float v){ return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

/* Distance, sight point and (when it can matter) line of sight for one monster. The game asks the
 * collision only for monsters that could become the target (alive, targetable, within range, of a
 * class that needs sight); asking it for all of them here is harmless: the query has no side effects. */
void pmc_sight_item(const pmc_in *in, pmc_enemy *e,
                    int (*segment_clear)(uint32_t world, pmc_v3 from, pmc_v3 to, void *u), void *u){
    e->clear = -1;
    e->dist = v_len(v_sub(e->pos, in->pos));
    /* sight point: the body point plus its offset, slid along the body's side axis toward the player */
    pmc_v3 p = { e->body.x + e->off.x, e->body.y + e->off.y, e->body.z + e->off.z };
    if (e->slide > 0.0f) {
        const pmc_v3 to = v_sub(in->pos, p);
        float t = to.x * e->axis.x + to.y * e->axis.y + to.z * e->axis.z;
        if (t > e->slide) t = e->slide; else if (t < -e->slide) t = -e->slide;
        p.x += e->axis.x * t; p.y += e->axis.y * t; p.z += e->axis.z * t;
    }
    p.y += 0.1f;
    e->sight = p;
    if (!(e->alive && e->targetable) || !e->needs_sight || !(e->dist <= in->range)) return;
    e->clear = (int8_t)(in->world ? (segment_clear(in->world, in->eye, p, u) ? 1 : 0) : 1);
}

/* 08835504: nearest monster, the soft target, the switch left/right. */
void pmc_target_choose(const pmc_in *in, pmc_out *out){
    uint32_t target = in->forget_target ? 0u : in->target;
    out->forget_done = in->forget_target;
    out->nearest_dist = PMC_FLT_MAX; out->nearest = 0;
    out->target_dist = PMC_FLT_MAX;
    int searching = 1;            /* cleared when the current target is still a valid one */
    uint32_t best = 0;
    for (unsigned i = 0; i < in->n; i++) {
        const pmc_enemy *e = &in->en[i];
        if (!(e->alive && e->targetable)) continue;
        if (e->dist < out->nearest_dist) { out->nearest_dist = e->dist; out->nearest = e->e; }
        if (!searching || !(e->dist <= in->range)) continue;
        if (e->needs_sight && e->clear == 0) continue;
        if (e->e == target) { out->target_dist = e->dist; searching = 0; }
        else if (e->dist < out->target_dist) { out->target_dist = e->dist; best = e->e; }
    }
    if (searching) { out->target = (in->flags & 0x2000u) ? 0u : best; return; }
    out->target = target;
    if (!in->switch_left && !in->switch_right) return;
    if (!(in->flags & 4u) || (in->flags & 0x2000u)) return;
    /* switch: among monsters ahead of the player, the one closest to the current target's line on the
     * asked side (side = up x direction to the target, flat) */
    pmc_v3 d = v_sub(in->target_pos, in->pos);
    float h = sqrtf(d.x * d.x + d.z * d.z); if (h > 0.0f) h = 1.0f / h;
    const float sx = d.z * h, sz = -d.x * h;
    float lat_best = PMC_FLT_MAX, dist_best = 0.0f; uint32_t pick = 0;
    for (unsigned i = 0; i < in->n; i++) {
        const pmc_enemy *e = &in->en[i];
        if (!(e->hp > 0.0f) || !e->targetable || e->e == target) continue;
        const pmc_v3 v = v_sub(e->pos, in->pos);
        if (!(e->dist < in->range)) continue;
        float k = sqrtf(v.x * v.x + v.z * v.z); if (k > 0.0f) k = 1.0f / k;
        const float ux = v.x * k, uz = v.z * k;
        if (!(ux * in->facing.x + uz * in->facing.z > 0.0f)) continue;
        float lat = ux * sx + uz * sz;
        if (in->switch_right) lat = -lat;
        if (lat > 0.0f && lat < lat_best) { lat_best = lat; pick = e->e; dist_best = e->dist; }
    }
    if (pick) { out->target = pick; out->target_dist = dist_best; }
}

/* 08833A64: heartbeat below full health. */
void pmc_heartbeat(const pmc_in *in, pmc_out *out){
    out->hb_timer = in->hb_timer; out->hb_dub_at = in->hb_dub_at; out->hb_lub = in->hb_lub; out->hb_dub = in->hb_dub;
    out->msgs = 0; out->rumble = 0;
    const float health = in->hp / in->hp_max;
    if (!(health < 1.0f)) { out->hb_timer = 0.0f; return; }
    /* beats per minute: from the full-health rate toward the no-health rate, held inside them */
    const float want = in->hb_rate_lo + (in->hb_rate_hi - in->hb_rate_lo) * (1.0f - health);
    float rate = in->hb_rate_lo;
    if (in->hb_rate_lo < want) rate = want < in->hb_rate_hi ? want : in->hb_rate_hi;
    if (rate > 0.0f) {
        out->hb_timer -= in->dt;
        if (out->hb_timer <= 0.0f) {
            const float beat = 60.0f / rate;
            out->hb_timer = beat;
            out->hb_lub = 1.0f;
            out->hb_dub_at = (1.0f - in->hb_gap) * beat;
            out->msgs |= PMC_MSG_LUB;
        } else if (out->hb_timer < out->hb_dub_at) {
            out->msgs |= PMC_MSG_DUB;
            out->hb_dub_at = 0.0f;
            out->hb_dub = 1.0f;
        }
    }
    const float fade = in->dt * in->hb_decay * rate;
    float pulse = 0.0f;
    if (out->hb_lub > 0.0f) {
        out->hb_lub -= fade; if (out->hb_lub < 0.0f) out->hb_lub = 0.0f;
        const float c = cosf((out->hb_lub - 0.5f) * 3.1415925f * 2.0f) + 1.0f;
        pulse = c <= 0.0f ? 0.0f : c;
    }
    float both = pulse;
    if (out->hb_dub > 0.0f) {
        out->hb_dub -= fade; if (out->hb_dub < 0.0f) out->hb_dub = 0.0f;
        const float c = cosf((out->hb_dub - 0.5f) * 3.1415925f * 2.0f) + 1.0f;
        both = c <= pulse ? pulse : c;
    }
    /* felt only below half health, growing toward the low-health mark */
    both = health < 0.5f ? both * clamp01((in->hb_low - health) / in->hb_low) : 0.0f;
    int32_t r = (int32_t)(both * in->hb_rumble * rate * 0.5f);
    out->rumble = r > 0xFF ? 0xFF : r;
}

/* 08833528: loudness targets of the two radio channels from the nearest monster's distance. */
void pmc_radio(const pmc_in *in, float nearest_dist, pmc_out *out){
    for (int k = 0; k < 2; k++) {
        float v = 0.0f;
        if (in->radio_on && nearest_dist != PMC_FLT_MAX && nearest_dist < in->radio_reach[k]) {
            const float near = clamp01((in->radio_reach[k] - nearest_dist) / in->radio_reach[k]);
            v = in->radio_min[k] + (1.0f - in->radio_min[k]) * near;
            if (v < 0.0f) v = 0.0f;
        }
        out->radio[k] = v;
    }
}

void pmc_decide(const pmc_in *in, pmc_out *out){
    pmc_heartbeat(in, out);
    pmc_target_choose(in, out);
    pmc_radio(in, out->nearest_dist, out);
}
