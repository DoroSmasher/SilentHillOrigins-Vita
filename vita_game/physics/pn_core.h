/* pn: the characters' physics as plain C (F3, 2026-11-18). No PSP memory, no guest calls: the
 * caller hands in host copies of the bodies and the level mesh and takes the results back.
 *
 * What the game's engine does for the characters, read off recorded play (full1 recordings), and what
 * this module does the same way:
 *  - every character has one capsule (shape: segment + radius) in the movement world;
 *  - each substep: gravity (0, -10, 0) added to the velocity; contacts against the level mesh
 *    (one-sided triangles, a skin of 0.01, speculative up to 0.02) and between capsules;
 *  - a projected Gauss-Seidel solve of the contact normals (no friction, no restitution):
 *    against the level the separating speed is at least 0.8 x penetration / dt, between two
 *    bodies only the closing speed is removed (characters may overlap);
 *  - masses and inertia (diagonal in the body frame) from the game's mass record;
 *  - then position += v dt, orientation by the angular velocity.
 * Units: the game's (metres, seconds). Matrices: RW rows (right, up, at), a point is a row
 * vector: world = local x R + pos. */
#ifndef PN_CORE_H
#define PN_CORE_H
#include <stdint.h>

#define PN_SKIN 0.01f        /* contact skin: depth = separation - skin */
#define PN_SPEC 0.02f        /* contacts kept while separation <= this */
#ifndef PN_ERP
#define PN_ERP 0.0f          /* no push-out: the recorded solve keeps penetration (only the closing speed is removed) */
#endif
#ifndef PN_ERP_POS
#define PN_ERP_POS 0.8f      /* penetration pushed out per step, by position only (split impulse, recorded) */
#endif
#define PN_GRAVITY (-10.0f)
#define PN_MAN_POINTS 4

typedef struct { float a[3], b[3], c[3], n[3]; float lo[3], hi[3]; } pn_tri;

typedef struct {
    pn_tri *tri; uint32_t ntri;
    float x0, z0, cell; int gx, gz;                  /* uniform grid over XZ */
    uint32_t *cell_start, *cell_list;                /* CSR: triangles touching each cell */
    uint32_t *mark; uint32_t mark_gen;               /* visited stamps (a query sees a triangle once) */
} pn_mesh;

/* one contact manifold: one normal (from body B towards A; against the level: from the capsule
 * to the mesh, the game's convention), up to 4 points with their depth (separation - skin) */
typedef struct { float n[3]; int np; float pt[PN_MAN_POINTS][3]; float depth[PN_MAN_POINTS]; int a, b; } pn_manifold;

typedef struct {
    float pos[3];            /* centre of mass, world */
    float R[9];              /* rows: right, up, at */
    float v[3], w[3];        /* linear, angular velocity */
    float inv_mass;          /* 0: does not move */
    float inv_inertia[3];    /* body frame, diagonal */
    /* the capsule, in the body frame relative to the centre of mass */
    float cap_c[3], cap_axis[3], half, radius;
    int collides_level;      /* the game's body flag 2 */
} pn_body;

/* the mesh from plain arrays (vertices x3, triangles of three vertex numbers); degenerate
 * triangles left out. 0 = out of memory */
int pn_mesh_build(pn_mesh *m, const float *vert, uint32_t nvert, const uint16_t *tri3, uint32_t ntri);
/* the same from a triangle soup: three corners (9 floats) per triangle */
int pn_mesh_build_soup(pn_mesh *m, const float *xyz9, uint32_t ntri);
void pn_mesh_free(pn_mesh *m);

/* the capsule's segment ends and radius in the world */
void pn_capsule_world(const pn_body *b, float p0[3], float p1[3], float *r);

/* contacts of one capsule with the mesh into out (max manifolds); returns the count */
int pn_contacts_mesh(pn_mesh *m, const float p0[3], const float p1[3], float r, pn_manifold *out, int max);

/* contacts between two capsules (one manifold or none); a / b set by the caller */
int pn_contacts_capsules(const float a0[3], const float a1[3], float ra, const float b0[3], const float b1[3], float rb, pn_manifold *out);

/* one substep for nb bodies with nm manifolds (a, b: body numbers, -1 = the level):
 * gravity, the contact solve (iters rounds), then the positions and orientations */
void pn_step(pn_body *b, int nb, const pn_manifold *m, int nm, float dt, int iters, int integrate);

/* ---- the same step as items for a job system (mc, 2026-11-20) ------------------------------
 * pn_step_mc gives the same result as pn_step(.., integrate 1) bit for bit (host test
 * tests/phys_mc_pn_test.c), but runs the work as independent items:
 *   serial  pn_mc_begin   gravity, the contact rows, the islands (bodies joined by body-body rows)
 *   items   island k      the velocity solve of island k (writes only its bodies' velocities)
 *   serial  commit        the game's budget split between the islands (see below)
 *   items   island k      the position solve (pseudo velocities), the same way
 *   serial  commit
 *   items   body i        position / orientation of body i
 * The game's solver gives each island a share of one update budget and passes what an island
 * did not use on to the next ones, so island k's budget depends on the islands before it. The
 * items therefore run with the whole budget and log their updates (row, impulse change); the
 * serial commit works out each island's real budget in the serial order and, where an island
 * used more, puts its bodies back and replays the first `budget` logged updates: the same
 * sequence of operations from the same start, so the same floats. Any item order and any
 * thread is fine: an island's rows and bodies belong to it alone. No guest memory, no
 * statics written: the context holds everything (one context per concurrent step). */
#define PN_ROWS 256
#define PN_BODIES 64
#define PN_MC_LOG 9600               /* logged updates of one phase, all islands (32 islands x 300) */
typedef struct { int a, b; float n[3], ra[3], rb[3], k, target, ptarget, acc, cfm; } pn_row;
typedef struct {
    pn_body *B; int nb; float dt; int phase;                    /* 0 velocities, 1 positions, 2 done */
    int nrow; pn_row rows[PN_ROWS]; int row_isl[PN_ROWS];
    int nisl, isl_w[PN_BODIES], isl_n[PN_BODIES], isl_first[PN_BODIES], idx[PN_ROWS];   /* rows of island k: idx[first .. first+n) */
    int body_isl[PN_BODIES];                                    /* -1: in no island */
    int log_room, isl_ran[PN_BODIES], isl_log[PN_BODIES];       /* per island: updates made, start of its log */
    short log_row[PN_MC_LOG]; float log_d[PN_MC_LOG];
    float V[PN_BODIES][3], W[PN_BODIES][3], PV[PN_BODIES][3], PW[PN_BODIES][3];
    float S[PN_BODIES][3], SW[PN_BODIES][3];                     /* the phase's start (for the replay) */
    int serial_phase;                                           /* the log cannot hold the phase: its items run serially */
} pn_mc;
typedef void (*pn_mc_item_fn)(void *ctx, unsigned i);
/* run fn(ctx, 0 .. n-1) in any order, all done on return (sho_jobs_run); NULL = a plain loop */
typedef void (*pn_mc_runner)(pn_mc_item_fn fn, void *ctx, unsigned n);
int pn_mc_begin(pn_mc *c, pn_body *B, int nb, const pn_manifold *M, int nm, float dt);   /* islands of phase 0; -1: not supported (pn_step) */
void pn_mc_island(void *ctx, unsigned k);       /* item: the current phase's solve of island k */
void pn_mc_commit(pn_mc *c);                    /* serial: budgets, replays, next phase */
void pn_mc_body(void *ctx, unsigned i);         /* item: move body i (after both commits) */
void pn_step_mc(pn_mc *c, pn_body *B, int nb, const pn_manifold *M, int nm, float dt, pn_mc_runner run);

#endif
