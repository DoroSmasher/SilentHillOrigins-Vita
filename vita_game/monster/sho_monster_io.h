/* s4: the monster subsystem's boundary to the rest of the game.
 *
 * The native monster update (monster_native.inc) owns the per-monster brain:
 * life cycle, turning, leash, speed, wound-zone flags, stun recovery and the
 * alert broadcast. Everything it needs from other subsystems goes through the
 * calls below, and nothing else. Today each call is a thin adapter onto the
 * game's existing path (monster_io.inc); when the animation (s2) and particle
 * (s1) subsystems are native, these are repointed and the monster code does
 * not change.
 *
 * Handles: `chr` is the character object the game ticks (guest address of the
 * CCharacterBehaviour part of a monster); `mon` is the whole monster object
 * (chr - 0x30). They are opaque ids here: the monster code never walks the
 * game's structures behind them except through these calls. */
#ifndef SHO_MONSTER_IO_H
#define SHO_MONSTER_IO_H
#include <stdint.h>

typedef struct { float x, y, z; } sho_v3;

/* ---- animation (s2): the animation graph and its inputs ---------------- */
/* Animation-graph input `param` (the game's named parameter record) set to a
 * bool / float. The record caches its slot; the first write resolves it. */
void sho_anim_param_bool(uint32_t chr, uint32_t param, int value);
void sho_anim_param_float(uint32_t chr, uint32_t param, float value);
/* Event `id` into the character's animation/sound event graph, at `at`. */
void sho_anim_event(uint32_t chr, uint32_t id, sho_v3 at);
/* Stop the current clip (the character holds its pose, root motion off). */
void sho_anim_stop(uint32_t chr);
/* Play state: 1 = clip running. */
void sho_anim_set_playing(uint32_t chr, int playing);
/* Spawned already dead: force graph state `state_name` and settle the pose. */
void sho_anim_settle_dead(uint32_t chr, uint32_t state_name);
/* World matrix of bone `bone_id` (guest address, valid while the skeleton
 * lives) or 0. */
uint32_t sho_anim_bone_matrix(uint32_t chr, int32_t bone_id);
/* The character frame moved: mark its hierarchy for the next matrix pass. */
void sho_anim_frame_dirty(uint32_t chr);
/* s4c (character controller): integer graph input. */
void sho_anim_param_int(uint32_t chr, uint32_t param, int32_t value);
/* s4c: one state of the character's animation graph (index -1 = current). */
typedef struct {
    uint32_t def; int32_t index;  /* identity: graph definition and state index */
    uint32_t flags;               /* state flags (0x1 / 0x1000 select the gravity mode) */
    sho_v3 loco;                  /* locomotion per second: x side, y up, z forward */
    uint32_t name;                /* guest address of the state's name (C string) */
    uint32_t event;               /* the state's timed event record (guest) or 0 */
    float event_time;
} sho_anim_state;
void sho_anim_state_get(uint32_t chr, int32_t index, sho_anim_state *s);
/* s4c: clip clock: current clip time and length, blend clip time (0 without
 * one), whether a blend is running. */
typedef struct { float time, time_blend, length; int blending, blend_active; } sho_anim_clock;
void sho_anim_clock_get(uint32_t chr, sho_anim_clock *c);
/* s4c: `time` inside one of the current state's active windows (the graph
 * records which); 1 = inside. */
int sho_anim_window(uint32_t chr, float time);

/* ---- s4c: the character's world frame (RW scene graph owner) ------------ */
typedef struct { sho_v3 right, up, at, pos; uint32_t flags; } sho_frame;
void sho_char_frame_get(uint32_t chr, sho_frame *f);
/* Axes and matrix flags back (position untouched). */
void sho_char_frame_put(uint32_t chr, const sho_frame *f);
/* Place the character at frame `f` (position included); the physics body and
 * the facing follow. */
void sho_char_place_frame(uint32_t chr, const sho_frame *f);

/* ---- s4c: physics body and level collision ------------------------------ */
/* The character body's physics instance (0 without one) and its velocity. */
uint32_t sho_char_body_instance(uint32_t chr);
void sho_body_set_velocity(uint32_t inst, sho_v3 v);
/* The level's collision world (0 when none is loaded). */
uint32_t sho_world_collision(void);
/* Segment a -> b against the level mesh: 1 and the nearest crossing (point,
 * plane normal) or 0. */
int sho_world_segment(uint32_t world, sho_v3 a, sho_v3 b, sho_v3 *hit, sho_v3 *normal);
/* Host entry of the native world collision (world_collision.inc): -1 when it
 * cannot answer (not built, switched off, no level). */
int sho_wcol_segment_host(uint32_t world, const float p0[3], const float p1[3], float hit[3], float n[3]) __attribute__((weak));

/* ---- s4c: navmesh (AI director's map) ----------------------------------- */
/* Move the monster's navmesh agent toward `pos` along the mesh; `pos` comes
 * back constrained. */
void sho_nav_move(uint32_t mon, sho_v3 *pos);
/* s5: the native director's walk on its host navmesh; 0 = not available (no
 * mesh, director off): the game's walk. */
int sho_aidir_nav_move(uint32_t mon, sho_v3 *pos);

/* ---- s4c: services the character controller triggers -------------------- */
/* Graph state "GrabStart": look for a grab partner; 1 = grab started. */
int sho_char_grab_start(uint32_t chr);
/* Grab running: keep the partner aligned. */
void sho_char_grab_align(uint32_t chr);
/* A delayed hit lands: apply `amount` (health, stun, rewards). */
void sho_char_damage_apply(uint32_t chr, float amount);
/* Held body capsules (C+0xC00): follow the bones; enable groups in `mask`. */
void sho_char_capsules_step(uint32_t chr);
void sho_char_capsules_mask(uint32_t chr, uint32_t mask);
/* Scripted (cutscene-driven) character: the game's own step. */
void sho_char_scripted_step(uint32_t chr, float dt);
/* After a teleport: restart the character's running attachment sounds. */
void sho_char_attachments_restart(uint32_t chr);
/* Timed graph event `rec` reached: fire the attachment it names. */
void sho_char_attachment_event(uint32_t chr, uint32_t rec);
/* Material (texture) animation of the character. */
void sho_char_material_anim_step(uint32_t chr, float dt);

/* ---- character controller (guest today, shared with the player) -------- */
/* One step of the character controller: anim graph drive, root motion,
 * collision, grab/attachment bookkeeping. */
void sho_charctl_step(uint32_t chr, float dt);
/* Character body transform (frame): position, forward (z), right (x). */
sho_v3 sho_char_pos(uint32_t chr);
sho_v3 sho_char_fwd(uint32_t chr);
sho_v3 sho_char_right(uint32_t chr);
/* Place the character at the 4x4 transform record `xform` (guest address). */
void sho_char_place(uint32_t chr, uint32_t xform);
/* Collision radius of the character's body, 0 without one. */
float sho_char_radius(uint32_t chr);
/* Combat collision on/off (subscribes the hit volume to the post tick). */
void sho_char_combat(uint32_t chr, int on);
/* Drop the prop the character holds (weapon, carried object). */
void sho_char_drop_prop(uint32_t chr);
/* Drop everything held: the prop (when asked), grab partner, attachments. */
void sho_char_release(uint32_t chr, int release_held_prop);
/* Show / hide the character's geometry. */
void sho_char_visible(uint32_t chr, uint32_t clump, int on);
/* Per-frame wind/force field pull and the attached-effect follow step the
 * game runs after every character update. */
void sho_char_post_step(uint32_t chr, float dt);

/* ---- the character's body clump (render owner) -------------------------- */
/* Spawn: mark the body clump's geometry as present in the world. */
void sho_char_body_enable(uint32_t chr);
/* Per frame: reset the body's lighting override and set its glow to bright
 * (target locked) or dim. */
void sho_char_body_glow(uint32_t chr, int bright);

/* ---- effects (s1) ------------------------------------------------------- */
/* Death effect (stain / smoke burst) at `at`, facing `dir`. */
void sho_fx_death(sho_v3 at, sho_v3 dir);

/* ---- c1: CCalibanBehaviour services -------------------------------------- */
/* The class's own death effect from its definition (mon+0x2C5C[which]):
 * 0 = the burst when it dies, 1 = the corpse loop of one placed dead. The
 * effect manager keeps the handle (mon+0x2C6C) and calls the class back. */
void sho_fx_class_death(uint32_t mon, int which);
/* The body's collision object into (1) / out of (0) the physics world. */
void sho_char_body_active(uint32_t chr, int on);
/* The character's attached light (glow) on / off; no-op without one. */
void sho_char_light(uint32_t chr, int on);

/* ---- AI director (s5: native for plain enemies, ai_director.inc) -------- */
void sho_ai_register(uint32_t mon);
void sho_ai_unregister(uint32_t mon);
void sho_ai_awareness_reset(uint32_t mon);
/* s5: the director's state switch (0 calm, 1 search, 2 hunt, 3 attack),
 * optionally with the position to go to. 1 = the native director took it. */
int sho_aidir_set_state(uint32_t mon, int32_t state, const sho_v3 *at);

/* ---- game services ------------------------------------------------------ */
/* The player character or 0, and whether the player is mid-grab/finisher. */
uint32_t sho_player(void);
int sho_player_busy(uint32_t player);
/* Post game message `msg_slot` (address of the message's global) with an
 * argument word; no-op when the message has no listeners. */
void sho_msg_post(uint32_t msg_slot_value, uint32_t arg);
/* Alert broadcast: wake other monsters within `radius` of `at`. */
void sho_msg_alert(sho_v3 at, float radius);
/* Current awareness level index of the AI director (0 dark .. 2). */
int32_t sho_ai_awareness_level(void);

/* ---- s5: inputs of the AI director --------------------------------------- */
/* The character is in an attack clip (its attack flag). */
int sho_char_attacking(uint32_t chr);
/* Player facts the director's perception uses: health, distance moved in the
 * last frame, torch switched on (and lit), torch light level (> 0 = shining). */
typedef struct { float health, step, torch; int torch_on; } sho_player_info;
sho_player_info sho_player_read(uint32_t player);
/* The player is held in a grab: nobody starts an attack. */
int sho_player_grab_lock(void);
/* The current area is lit (else dark: the torch decides awareness). */
int sho_area_lit(void);
/* The monster's navmesh agent (kept by the movement code): its position and
 * the navmesh triangle it stands in, -1 when off the mesh. */
int32_t sho_nav_agent(uint32_t mon, sho_v3 *pos);
/* Line of sight: 1 when the segment from -> to hits no world collision
 * (native world_collision.inc mesh). */
int sho_world_segment_clear(sho_v3 from, sho_v3 to);

#endif
