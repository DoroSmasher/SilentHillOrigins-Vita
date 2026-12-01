#ifndef SHO_FRAME_DIAG_H
#define SHO_FRAME_DIAG_H
#include <stdint.h>
#include <stdatomic.h>
/* A descriptor is registered once, never searched on the hot path. */
typedef struct {const char *name;_Atomic unsigned id;} frame_diag_site;
typedef struct {void *thread;uint64_t at,entered,children;unsigned id,active;} frame_diag_scope;
#if SHO_FRAME_DIAG
frame_diag_scope frame_diag_enter(frame_diag_site *site);
void frame_diag_leave(frame_diag_scope *scope);
void frame_diag_poll(uint64_t now);
void frame_diag_job(uint64_t ticket,uint64_t display);
void frame_diag_boundary(void);
void frame_diag_calibrate(void);
#define FRAME_DIAG_NAMED(label) \
 static frame_diag_site frame_diag_site_={label,0}; \
 frame_diag_scope frame_diag_scope_ __attribute__((cleanup(frame_diag_leave)))=frame_diag_enter(&frame_diag_site_)
#define FRAME_DIAG_SCOPE() FRAME_DIAG_NAMED(__func__)
/* Separate blocks permit several API scopes in the same function. */
#define FRAME_DIAG_CALL(label,call) ({FRAME_DIAG_NAMED(label);(call);})
#else
#define FRAME_DIAG_SCOPE() ((void)0)
#define FRAME_DIAG_NAMED(label) ((void)0)
#define FRAME_DIAG_CALL(label,call) (call)
#define frame_diag_job(a,b) ((void)0)
#define frame_diag_boundary() ((void)0)
#endif
#endif
