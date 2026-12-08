#include "gpu/readback.h"

#include "hem/hem.h"

#include <stdlib.h>
#include <string.h>

void hem_readback_init(HemReadback *rb) {
    memset(rb, 0, sizeof *rb);
}

/* The map callback's user data: destroy() clears `rb` while a map is pending, and the
 * callback then only frees the ticket instead of writing into a released readback. */
typedef struct ReadbackTicket {
    HemReadback *rb;
} ReadbackTicket;

void hem_readback_destroy(HemReadback *rb) {
    if (rb->ticket) {
        ((ReadbackTicket *)rb->ticket)->rb = NULL;
        rb->ticket = NULL;
    }
    if (rb->staging) {
        if (rb->state == HEM_READBACK_READY) {
            wgpuBufferUnmap(rb->staging);
        }
        wgpuBufferRelease(rb->staging);
    }
    memset(rb, 0, sizeof *rb);
}

static void on_mapped(WGPUMapAsyncStatus status, WGPUStringView message, void *userdata1,
                      void *userdata2) {
    (void)message;
    (void)userdata2;
    ReadbackTicket *t = (ReadbackTicket *)userdata1;
    HemReadback *rb = t->rb;
    free(t);
    if (!rb) {
        return;
    }
    rb->ticket = NULL;
    rb->state = status == WGPUMapAsyncStatus_Success ? HEM_READBACK_READY : HEM_READBACK_FAILED;
}

int hem_readback_request(HemReadback *rb, HemGpu *gpu, WGPUBuffer src, uint64_t offset,
                         uint64_t length, uint64_t tag) {
    if (rb->state == HEM_READBACK_PENDING || rb->state == HEM_READBACK_READY) {
        return 1;
    }
    if (length == 0 || (offset & 3u) || (length & 3u)) {
        return -1;
    }
    if (!rb->staging || rb->capacity < length) {
        if (rb->staging) {
            wgpuBufferRelease(rb->staging);
        }
        uint64_t cap = rb->capacity ? rb->capacity : 4096;
        while (cap < length) {
            cap *= 2;
        }
        WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
        bd.label = hem_sv("readback-staging");
        bd.size = cap;
        bd.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
        rb->staging = wgpuDeviceCreateBuffer(gpu->device, &bd);
        if (!rb->staging) {
            rb->capacity = 0;
            return -1;
        }
        rb->capacity = cap;
    }
    ReadbackTicket *t = (ReadbackTicket *)malloc(sizeof *t);
    if (!t) {
        return -1;
    }
    t->rb = rb;
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu->device, NULL);
    wgpuCommandEncoderCopyBufferToBuffer(enc, src, offset, rb->staging, 0, length);
    WGPUCommandBuffer cmd = wgpuCommandEncoderFinish(enc, NULL);
    wgpuQueueSubmit(gpu->queue, 1, &cmd);
    wgpuCommandBufferRelease(cmd);
    wgpuCommandEncoderRelease(enc);

    rb->length = length;
    rb->tag = tag;
    rb->state = HEM_READBACK_PENDING;
    rb->ticket = t;
    WGPUBufferMapCallbackInfo cb = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    cb.mode = WGPUCallbackMode_AllowProcessEvents;
    cb.callback = on_mapped;
    cb.userdata1 = t;
    wgpuBufferMapAsync(rb->staging, WGPUMapMode_Read, 0, (size_t)length, cb);
    return 0;
}

uint64_t hem_readback_poll(HemReadback *rb, void *dst) {
    if (rb->state == HEM_READBACK_FAILED) {
        rb->state = HEM_READBACK_IDLE;
        return 0;
    }
    if (rb->state != HEM_READBACK_READY) {
        return 0;
    }
    const void *p = wgpuBufferGetConstMappedRange(rb->staging, 0, (size_t)rb->length);
    uint64_t n = 0;
    if (p) {
        memcpy(dst, p, (size_t)rb->length);
        n = rb->length;
    }
    wgpuBufferUnmap(rb->staging);
    rb->state = HEM_READBACK_IDLE;
    return n;
}

void hem_gpu_pump(HemGpu *gpu) {
    wgpuDevicePoll(gpu->device, 0u, NULL);
    wgpuInstanceProcessEvents(gpu->instance);
}
