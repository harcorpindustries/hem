#ifndef HEM_GPU_SELFTEST_H
#define HEM_GPU_SELFTEST_H

#include "gpu/gpu_context.h"

/** Runs a small compute kernel on the device and verifies the result. 0 on success. */
int hem_gpu_selftest(HemGpu *gpu, uint32_t count);

#endif
