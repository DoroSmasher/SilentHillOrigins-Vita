/* services_mc (round 2, 2026-11-20): the game services that the enemy update
 * (chars_mc / monster_native.inc) and the effect manager (fx_mc) used to reach
 * as guest calls, as plain Vita C. Semantic ports from REA (addresses in the
 * comments); arguments are guest addresses of the game's objects, which stay
 * in guest memory and are read/written through the runtime's memory accessors
 * (psp_read* / psp_write* / psp_mem_ptr, write stamps included). No psp_cpu,
 * no psp_func_* / psp_dispatch / psp_call_guest in any function here, except
 * svc_msg_send's boundary (listeners of other subsystems, see below).
 *
 * Threading: every function writes shared game state (frames' dirty list, the
 * physics world, lights, the message bus) and is meant for ONE thread at a
 * time - the game thread in chars_mc's apply phase or fx_mc's tail, as today.
 * Functions marked [own] write only objects of the one character passed and
 * may run inside a parallel item when the caller can prove that ownership.
 *
 * Statistics: sho_svc_stats (calls per service, unmapped objects skipped,
 * boundary sends). */
#ifndef SHO_SERVICES_MC_H
#define SHO_SERVICES_MC_H
#include <stdint.h>

/* ---- RenderWare frames / matrices ---------------------------------------- */
/* 08976C2C RwFrameUpdateObjects: the frame's root joins the world's dirty
 * frame list (*08CF8634 + 0xBC) unless already dirty; root flags |= 3,
 * frame flags |= 0xC. */
void svc_frame_dirty(uint32_t frame);
/* the list part alone (fx_mc: flags already set in its parallel phase) */
void svc_frame_link(uint32_t root);

/* ---- physics bodies (the character's collision body) ------------------- */
/* 0899C0C0: shape+0x54 = v, recursively through compound children. [own] */
void svc_shape_tree_scalar(uint32_t shape, float v);
/* 0899D0D4: body mass and 1/sqrt(mass) in the world's mass records. [own] */
void svc_body_mass(uint32_t ref, float mass);
/* 0899E5BC: bit u16(obj+0x20) of the world's set *(world+0x5C) set/cleared. */
void svc_world_membership(uint32_t world, uint32_t obj, int on);
/* 0899F340 + 0899DB40: an active instance's part pose -> its body matrix
 * (translated by the part offset) and quaternion (08972B04). */
void svc_instance_pose(uint32_t inst, uint32_t part);
/* 088087F8: a character's collision capsules from its bones; the moved ones
 * get a new matrix, half length, broadphase box (0899EFA4, physics C) and
 * body pose. */
void svc_capsules_step(uint32_t owner);

/* ---- character services (the s4 boundary, sho_monster_io.h names) ----- */
void svc_char_body_enable(uint32_t chr);              /* 0899E5BC(world, body object, 1) */
void svc_char_body_glow(uint32_t chr, int bright);    /* 0899C0C0(shape, 0), 0899D0D4(ref, 1 / 0.1) [own] */
void svc_char_capsules_step(uint32_t chr);            /* 088087F8(chr+0xC00) */
void svc_char_frame_dirty(uint32_t chr);              /* 08976C2C(chr+0x38) */
/* post step: force fields 08843980 (chr+0xEB8, at the frame position), then
 * the attached shadow 088235FC unless chr+0xE00 says it already followed;
 * chr+0xE00 = 0. */
void svc_char_post_step(uint32_t chr, float dt);
/* 08843980: sum of the active force fields around `pos` (guest address of 3
 * floats) into the fields object's light colour and push direction. */
void svc_force_fields(uint32_t fields, uint32_t pos);
/* 088235FC: the attached shadow object (chr+0xDFC) placed under bone
 * chr+0x1D0 (0886D074 below); chr+0xE00 = 1. */
void svc_char_attached_follow(uint32_t chr, float dt);
/* 0886D074: shadow object `att` to the floor below matrix m (16 floats, an
 * RwMatrix): floor plane from the level mesh, quad matrix, projector matrix,
 * score += moved distance + dt. */
void svc_shadow_follow(uint32_t att, const float m[16], float dt);

/* ---- messages ----------------------------------------------------------- */
/* MsgPingAwareness (*08D8B118) at `at` with `radius`: delivered to the AI
 * director natively (its handler 088A9B74, this message's branch: every
 * registered enemy not already alerted (E+0x2764 2/3) within radius goes to
 * state 2 toward the player through sho_aidir_set_state). Any other listener
 * on the message: the whole send is one boundary call 0890D978. */
void svc_msg_alert(float x, float y, float z, float radius);
/* A plain message post {msg, arg} (stun end E+0x2C14, death word C+0xB88,
 * grab 08D8B078): listeners are script / level / player code, so it is ONE
 * boundary call 0890D978 (no local listener exists in REA). */
void svc_msg_post(uint32_t msg, uint32_t arg);

typedef struct {
    uint64_t dirty, dirty_linked, glow, enable, caps, caps_moved, pose, post, fields, fields_lit, follow, follow_hits;
    uint64_t alert_native, alert_boundary, alert_states, post_boundary;
    uint64_t unmapped;   /* objects that did not map: the service skipped (never the guest path) */
} sho_svc_stats_t;
extern sho_svc_stats_t sho_svc_stats;
#endif
