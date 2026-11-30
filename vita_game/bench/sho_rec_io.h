/* Bench stand recorders: memory and file writing (sho_rec_io.c).
 *
 * Memory: ONE sceKernelAllocMemBlock (USER_RW) outside the newlib heap, made
 * at the first recording of the run and kept for the run; everything the
 * recorders need (F1 tables, the renderer's two N2 output slots, the write
 * ring, the writer's staging buffers, the F2-F4 tables) is cut from it by a
 * bump allocator. No malloc per file. No block: rio_init returns 0 and the
 * caller shows "REC: NO MEMORY" (manual) or stops the scenario (bench run).
 *
 * Files: the game thread never calls sceIo*. It copies chunks into one
 * single-producer ring; the writer thread "sho_rec_io" (CPU2, below the
 * render worker's priority) drains it with sceIoOpen/Write/Close through a
 * staging buffer per file. A full ring makes the producer wait (recording
 * may slow the game, accepted for data sessions) up to RIO_WAIT_US, then the
 * record is dropped and counted (REC STAT drops=).
 *
 * Host builds (tests) have no thread: the producer drains the ring itself
 * when it is full and rio_flush_wait() drains it to the end. */
#ifndef SHO_REC_IO_H
#define SHO_REC_IO_H
#include <stdint.h>
#include <stddef.h>
#include <stdatomic.h>

enum { RIO_F1 = 0, RIO_SIM = 1, RIO_FILES = 2 };

/* sizes inside the block */
#define RIO_RING_BYTES   (6u << 20)
#define RIO_STAGE_BYTES  (256u << 10)
#define RIO_WAIT_US      3000000u

/* 1 = the block exists (made now or before), 0 = no memory. `need` = bytes the
 * callers will rio_alloc besides the ring and staging (the first call fixes it). */
int rio_init(uint32_t need);
void *rio_alloc(uint32_t bytes);           /* 16-byte aligned, zeroed; NULL when the block is full */
uint32_t rio_block_bytes(void);            /* 0 = no block */
int rio_ready(void);

/* Files (game thread). path: the full path. */
void rio_open(int file, const char *path);
void rio_close(int file);
/* Bytes into the open file; 0 = dropped (ring full for RIO_WAIT_US, no file). */
int rio_write(int file, const void *a, uint32_t na, const void *b, uint32_t nb);
/* A chunk {kind, bytes, tag} + a + b padded to 4. Returns the bytes queued, 0 = dropped. */
uint32_t rio_chunk(int file, uint32_t kind, uint32_t tag, const void *a, uint32_t na, const void *b, uint32_t nb);
/* Reserve room for a chunk of up to `max_payload` bytes: returns the payload
 * pointer (inside the ring) or NULL; then rio_chunk_commit with the real size. */
void *rio_chunk_begin(int file, uint32_t kind, uint32_t tag, uint32_t max_payload);
uint32_t rio_chunk_commit(uint32_t payload);
/* Write `n` bytes from `p` (outside the ring) to the file after what is queued,
 * then store `release_value` to *release (the renderer's slot state). */
int rio_write_external(int file, const void *p, uint32_t n, _Atomic uint32_t *release, uint32_t release_value);
/* Wait (bounded) until the writer has written everything queued. 1 = done. */
int rio_flush_wait(uint32_t max_us);
int rio_failed(int file);                  /* a write of the current file failed */

typedef struct {
    uint64_t queued[RIO_FILES], written[RIO_FILES];
    uint32_t files_opened[RIO_FILES], drops, waits, wait_ms, write_errors;
    uint32_t ring_bytes, ring_high, block_bytes, used_bytes;
} rio_stats;
void rio_stats_read(rio_stats *s);
/* Host tests: run the writer on this thread until the ring is empty. */
void rio_pump(void);
#endif
