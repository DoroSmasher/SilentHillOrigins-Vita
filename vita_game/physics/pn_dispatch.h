/* pn_dispatch.c: the contact handlers of the physics step and the physics object's update methods
 * as plain C (mc round 2). Arguments are guest addresses of the game's objects. */
#ifndef PN_DISPATCH_H
#define PN_DISPATCH_H
#include <stdint.h>

/* the handler slot of contact-group handler h (bodies 0: array A world contacts, 1: array B body
 * contacts) for object x with the record list arr (0: none); 1 = done natively (every class the
 * game has), 0 = an unknown class went to its guest function (logged "PN unknown") */
int pn_contact_handler(uint32_t h, int bodies, uint32_t x, uint32_t arr, float dt, uint32_t ret);
void pn_ch_world_contacts(uint32_t C, uint32_t rec, float dt);       /* 08824F28 */
void pn_ch_body_contacts(uint32_t C, uint32_t rec);                  /* 08821AA4 */
void pn_travis_world_contacts(uint32_t C, uint32_t rec, float dt);   /* 0882EAAC */
/* the physics object's update methods after its body moved (vtable 08CF8FD8 +32, +28) */
void pn_object_moved(uint32_t o);
void pn_part_matrix_from_body(uint32_t o);        /* 08997954 */
void pn_part_bounds_to_broadphase(uint32_t o);    /* 0899790C */
/* RenderWare pieces */
void pn_frame_dirty(uint32_t frame);                                 /* 08976C2C */
void pn_matrix_multiply(uint32_t dst, uint32_t a, uint32_t b);       /* 08991D30 */
#endif
