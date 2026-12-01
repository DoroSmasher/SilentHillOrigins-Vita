/* Claude 208: deferred vertex producers (DEFERRED_VERTICES_208.md).
 *
 * A native that writes GE vertex bytes the game CPU never reads back (RAW205)
 * may hand the computation to a worker instead of doing it on CPU0. The
 * native fills a record (inputs copied, so nothing reads live guest memory
 * off CPU0), commits it, and continues the guest call. The record:
 *  - touches the guest range (new write generation, no bytes), so no cache
 *    keyed on address+generation can reuse the old bytes;
 *  - is found by the GE front's capture, which takes a reference instead of
 *    copying (the render worker waits on `done`, normally already set);
 *  - is written to guest RAM later on CPU0 (materialize), only while its
 *    generation is still the newest, so RAM is right for any other reader:
 *    every direct (non-captured) draw materializes everything first.
 * A record without a free slot is computed and written at once by the
 * caller (the immediate path), exactly as before. */
#ifndef SHO_DEFER208_H
#define SHO_DEFER208_H
#include <stdint.h>

#define SHO_DEFER208_RECORDS 128u
#define SHO_DEFER208_ITEMS 128u
#define SHO_DEFER208_IN 16u                  /* input bytes per item */
#define SHO_DEFER208_OUT 40u                 /* output bytes per item */
#define SHO_DEFER208_PARAMS 256u             /* producer parameters */

/* Producer: item k of a record -> out (SHO_DEFER208_OUT bytes). Pure: may
   read only params and in; runs on the worker thread. */
typedef void (*sho_defer208_fn)(const void *params, const uint8_t *in, uint8_t *out);

typedef struct sho_defer208_record sho_defer208_record;

extern uint32_t sho_defer208_on;            /* runtime switch (gate) */
extern volatile uint32_t sho_defer208_pending; /* records not yet written to RAM */

/* CPU0 (guest token held). NULL: no free record -- use the immediate path. */
sho_defer208_record *sho_defer208_begin(uint32_t address, sho_defer208_fn fn, const void *params, unsigned param_bytes);
void sho_defer208_add(sho_defer208_record *r, const uint8_t in[SHO_DEFER208_IN]);
unsigned sho_defer208_count(const sho_defer208_record *r);
const uint8_t *sho_defer208_input(const sho_defer208_record *r, unsigned k);
/* A batch this small has no write granule wholly inside its range, so later
   writes beside it cannot be told from writes into it: the producer computes
   it at once instead (sho_defer208_cancel). */
#define SHO_DEFER208_MIN_ITEMS 13u
/* Touch the range, register for capture, hand to the worker. */
void sho_defer208_commit(sho_defer208_record *r);
/* Drop an uncommitted record (nothing was added). */
void sho_defer208_cancel(sho_defer208_record *r);

/* GE front capture (CPU0): 1 when [address, address+bytes) is exactly one
   committed record not yet written: *out is its output (valid while pinned),
   *ready becomes nonzero when it is computed, *pin must be released with
   sho_defer208_unpin. A record that only overlaps the range is materialized
   first and 0 returned (capture then reads RAM). 0 otherwise. */
int sho_defer208_lookup(uint32_t address, uint32_t bytes, const uint8_t **out, volatile const uint32_t **ready,
                        void **pin, uint64_t *generation);
void sho_defer208_unpin(void *pin);
void sho_defer208_wait(volatile const uint32_t *ready);

/* CPU0: bracket one producer call (its records are trusted exactly). */
void sho_defer208_call_begin(void);
void sho_defer208_call_end(void);
/* CPU0: write committed records to guest RAM (waiting for their worker). */
void sho_defer208_materialize_all(void);
/* CPU0, at a producer's next call: records of earlier calls. */
void sho_defer208_materialize_older(void);

void sho_defer208_report(unsigned long long frame);
/* Test only: run the producer inside commit, on the caller. */
extern uint32_t sho_defer208_synchronous;
#endif
