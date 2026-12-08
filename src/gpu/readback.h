/*
 * Non-blocking GPU -> CPU readback through a reusable staging buffer.
 * request() encodes a copy and starts an async map; poll() returns the data
 * once the map callback has fired (pumped by hem_gpu_pump()).
 */
#ifndef HEM_GPU_READBACK_H
#define HEM_GPU_READBACK_H

#include "gpu/gpu_context.h"

typedef enum HemReadbackState {
    HEM_READBACK_IDLE = 0,
    HEM_READBACK_PENDING,
    HEM_READBACK_READY,
    HEM_READBACK_FAILED
} HemReadbackState;

typedef struct HemReadback {
    WGPUBuffer staging;
    uint64_t capacity;
    uint64_t length; /* bytes in flight / ready */
    uint64_t tag;    /* caller data, e.g. first element index */
    volatile int state;
    void *ticket; /* what the pending map callback points at (outlives a destroy) */
} HemReadback;

void hem_readback_init(HemReadback *rb);
void hem_readback_destroy(HemReadback *rb);
/** Start a copy of [offset, offset+length) from `src`. Returns 0 if started, 1 if busy, -1 on
 *  error. `offset` and `length` must be multiples of 4. */
int hem_readback_request(HemReadback *rb, HemGpu *gpu, WGPUBuffer src, uint64_t offset,
                         uint64_t length, uint64_t tag);
/** If ready, copy into dst (capacity >= length), unmap, return length; otherwise 0. */
uint64_t hem_readback_poll(HemReadback *rb, void *dst);

/** Non-blocking: process completed GPU work and fire callbacks. */
void hem_gpu_pump(HemGpu *gpu);

#endif
