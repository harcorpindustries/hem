#include "fdtd/fdtd_multi.h"

#include "hem/hem.h"
#include "io/run_state.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static double now_s(void) {
    struct timespec ts = {0};
    if (timespec_get(&ts, TIME_UTC) == 0) {
        return 0.0; /* no clock: timings read as zero rather than garbage */
    }
    return (double)ts.tv_sec + 1e-9 * (double)ts.tv_nsec;
}

static int fail(HemFdtdMulti *m, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(m->error, sizeof m->error, fmt, ap);
    va_end(ap);
    HEM_FAIL("multi-gpu: %s", m->error);
    return -1;
}

static float *scratch(HemFdtdMulti *m, size_t floats) {
    if (floats > m->tmp_size) {
        float *t = (float *)realloc(m->tmp, floats * sizeof(float));
        if (!t) {
            return NULL;
        }
        m->tmp = t;
        m->tmp_size = floats;
    }
    return m->tmp;
}

uint32_t hem_fdtd_multi_halo_for(double latency_s, double node_s, double plane) {
    /* per step: 2 h plane node_s of ghost updates + latency / h of exchange */
    if (!(latency_s > 0.0) || !(node_s > 0.0) || !(plane > 0.0)) {
        return 4u;
    }
    const double h = sqrt(latency_s / (2.0 * plane * node_s));
    if (!(h >= 1.0)) {
        return 1u;
    }
    return h >= 16.0 ? 16u : (uint32_t)lround(h);
}

/* Rough seconds per node update by kind of device (only steers the default ghost depth). */
static double node_seconds(const HemGpu *gpu) {
    switch (gpu->adapter_type) {
    case WGPUAdapterType_DiscreteGPU:
        return 1e-10;
    case WGPUAdapterType_IntegratedGPU:
        return 3e-10;
    default:
        return 1e-8; /* software adapters */
    }
}

/* Seconds for a small upload and readback: the fixed cost of every exchange. */
static double round_trip(HemGpu *gpu) {
    WGPUBufferDescriptor bd = WGPU_BUFFER_DESCRIPTOR_INIT;
    bd.label = hem_sv("multi-latency");
    bd.size = 16;
    bd.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst;
    WGPUBuffer b = wgpuDeviceCreateBuffer(gpu->device, &bd);
    if (!b) {
        return 0.0;
    }
    float v[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    double best = 1e9;
    for (int i = 0; i < 3; ++i) {
        const double t0 = now_s();
        wgpuQueueWriteBuffer(gpu->queue, b, 0, v, sizeof v);
        if (hem_gpu_map_read(gpu, b, 0, sizeof v, v) != 0) {
            best = 0.0;
            break;
        }
        best = fmin(best, now_s() - t0);
    }
    wgpuBufferRelease(b);
    return best;
}

int hem_fdtd_multi_init(HemFdtdMulti *m, const HemFdtdSetup *s, const HemGpuOptions *opt,
                        const int *adapter, int n, uint32_t halo) {
    memset(m, 0, sizeof *m);
    m->s = s;
    if (n < 2 || n > HEM_DECOMP_MAX_PARTS) {
        return fail(m, "between 2 and %d GPUs", HEM_DECOMP_MAX_PARTS);
    }
    if (s->pic) {
        return fail(m, "charged particles need a single GPU in this version");
    }
    m->n = n;
    for (int p = 0; p < n; ++p) {
        if (hem_gpu_create_instance(&m->gpu[p], opt) != 0 ||
            hem_gpu_create_device_at(&m->gpu[p], opt, adapter[p]) != 0) {
            fail(m, "GPU %d (adapter %d) did not open", p, adapter[p]);
            hem_fdtd_multi_destroy(m);
            return -1;
        }
    }
    double lat = 0.0, node = 0.0;
    for (int p = 0; p < n; ++p) {
        lat = fmax(lat, round_trip(&m->gpu[p]));
        node = fmax(node, node_seconds(&m->gpu[p]));
    }
    if (halo == 0) {
        /* ghost layers: balance their extra updates against the exchanges' latency */
        const uint32_t dims[3] = {s->nx, s->ny, s->nz};
        int ax = -1;
        for (int a = 0; a < 3; ++a) {
            if (!s->periodic[a] && (ax < 0 || dims[a] > dims[ax])) {
                ax = a;
            }
        }
        const double plane = ax < 0 ? 1.0 : (double)s->n / dims[ax];
        halo = hem_fdtd_multi_halo_for(lat, node, plane);
    }
    char err[256];
    if (hem_decomp_build(s, n, halo, &m->d, err, sizeof err) != 0) {
        fail(m, "%s", err);
        hem_fdtd_multi_destroy(m);
        return -1;
    }
    for (int p = 0; p < n; ++p) {
        HemDecompPart *pt = &m->d.part[p];
        if (hem_fdtd_gpu_init(&m->g[p], &m->gpu[p], &pt->setup) != 0) {
            fail(m, "GPU %d: %s", p, m->g[p].error);
            hem_fdtd_multi_destroy(m);
            return -1;
        }
        if (hem_fdtd_gpu_halo_init(&m->g[p], pt->send.kind, pt->send.index, pt->send.count,
                                   pt->recv.kind, pt->recv.index, pt->recv.count) != 0) {
            fail(m, "GPU %d: %s", p, m->g[p].error);
            hem_fdtd_multi_destroy(m);
            return -1;
        }
        m->send[p] = (float *)malloc(((size_t)pt->send.count + 1u) * sizeof(float));
        m->recv[p] = (float *)malloc(((size_t)pt->recv.count + 1u) * sizeof(float));
        if (!m->send[p] || !m->recv[p]) {
            fail(m, "out of memory");
            hem_fdtd_multi_destroy(m);
            return -1;
        }
    }
    const char an = (char)('x' + m->d.axis);
    HEM_INFO("multi-gpu: %d parts along %c, %u ghost layers, %u words per exchange, round "
             "trip %.2f ms",
             n, an, m->d.halo, m->d.part[0].send.count, lat * 1e3);
    for (int p = 0; p < n; ++p) {
        HEM_INFO("multi-gpu: part %d: %s, nodes [%u, %u) of %u", p, m->gpu[p].adapter_name,
                 m->d.part[p].own_lo, m->d.part[p].own_hi, m->d.part[n - 1].own_hi);
    }
    return 0;
}

static int exchange(HemFdtdMulti *m) {
    const double t0 = now_s();
    for (int p = 0; p < m->n; ++p) {
        if (hem_fdtd_gpu_halo_pack(&m->g[p]) != 0) {
            return fail(m, "GPU %d: halo gather failed: %s", p, m->g[p].error);
        }
    }
    for (int p = 0; p < m->n; ++p) {
        if (hem_fdtd_gpu_halo_read(&m->g[p], m->send[p]) != 0) {
            return fail(m, "GPU %d: halo readback failed: %s", p, m->g[p].error);
        }
    }
    hem_decomp_route(&m->d, m->send, m->recv);
    for (int p = 0; p < m->n; ++p) {
        if (hem_fdtd_gpu_halo_unpack(&m->g[p], m->recv[p]) != 0) {
            return fail(m, "GPU %d: halo upload failed: %s", p, m->g[p].error);
        }
    }
    m->exchange_s += now_s() - t0;
    ++m->exchanges;
    return 0;
}

int hem_fdtd_multi_run(HemFdtdMulti *m, uint32_t nsteps) {
    const uint32_t total = m->s->steps;
    if (m->step + nsteps > total) {
        nsteps = total - m->step;
    }
    while (nsteps > 0) {
        uint32_t chunk = m->d.halo - m->since;
        chunk = chunk < nsteps ? chunk : nsteps;
        for (int p = 0; p < m->n; ++p) {
            if (hem_fdtd_gpu_run(&m->g[p], chunk) != 0) {
                return fail(m, "GPU %d: %s", p, m->g[p].error);
            }
        }
        m->step += chunk;
        m->since += chunk;
        nsteps -= chunk;
        if (m->since == m->d.halo) {
            if (exchange(m) != 0) {
                return -1;
            }
            m->since = 0;
        }
    }
    for (int p = 0; p < m->n; ++p) {
        hem_gpu_wait_idle(&m->gpu[p]);
        if (hem_gpu_error_since(&m->gpu[p], m->g[p].err_mark)) {
            return fail(m, "GPU %d: %s", p, hem_gpu_error_since(&m->gpu[p], m->g[p].err_mark));
        }
    }
    return 0;
}

/* Read every part's `rows` floats with `read`, then merge with `merge`. */
typedef int (*PartRead)(HemFdtdGpu *g, float *out);

static int gather(HemFdtdMulti *m, PartRead read, size_t (*size)(const HemFdtdSetup *),
                  float **parts) {
    size_t total = 0;
    for (int p = 0; p < m->n; ++p) {
        total += size(&m->d.part[p].setup) + 1u;
    }
    float *buf = scratch(m, total);
    if (!buf) {
        return fail(m, "out of memory");
    }
    for (int p = 0; p < m->n; ++p) {
        parts[p] = buf;
        if (size(&m->d.part[p].setup) && read(&m->g[p], buf) != 0) {
            return fail(m, "GPU %d: readback failed: %s", p, m->g[p].error);
        }
        buf += size(&m->d.part[p].setup) + 1u;
    }
    return 0;
}

static size_t probe_size(const HemFdtdSetup *s) {
    return (size_t)s->steps * s->nprobe;
}
static size_t port_size(const HemFdtdSetup *s) {
    return (size_t)s->steps * s->nport;
}
static size_t dft_size(const HemFdtdSetup *s) {
    return (size_t)s->dft_count;
}

int hem_fdtd_multi_read_probes(HemFdtdMulti *m, float *out) {
    float *parts[HEM_DECOMP_MAX_PARTS];
    if (gather(m, hem_fdtd_gpu_read_probes, probe_size, parts) != 0) {
        return -1;
    }
    memset(out, 0, probe_size(m->s) * sizeof(float));
    hem_decomp_merge_probes(&m->d, m->s, m->s->steps, (const float *const *)parts, out);
    return 0;
}

int hem_fdtd_multi_read_ports(HemFdtdMulti *m, float *out) {
    float *parts[HEM_DECOMP_MAX_PARTS];
    if (gather(m, hem_fdtd_gpu_read_ports, port_size, parts) != 0) {
        return -1;
    }
    memset(out, 0, port_size(m->s) * sizeof(float));
    hem_decomp_merge_ports(&m->d, m->s, m->s->steps, (const float *const *)parts, out);
    return 0;
}

int hem_fdtd_multi_read_dft(HemFdtdMulti *m, float *out) {
    float *parts[HEM_DECOMP_MAX_PARTS];
    if (gather(m, hem_fdtd_gpu_read_dft, dft_size, parts) != 0) {
        return -1;
    }
    hem_decomp_merge_dft(&m->d, m->s, (const float *const *)parts, out);
    return 0;
}

int hem_fdtd_multi_read_fields(HemFdtdMulti *m, float *E, float *H) {
    for (int p = 0; p < m->n; ++p) {
        const HemFdtdSetup *L = &m->d.part[p].setup;
        const size_t n3 = 3u * (size_t)L->n;
        float *buf = scratch(m, 2u * n3);
        if (!buf) {
            return fail(m, "out of memory");
        }
        if (hem_fdtd_gpu_read_fields(&m->g[p], buf, buf + n3) != 0) {
            return fail(m, "GPU %d: field readback failed: %s", p, m->g[p].error);
        }
        /* merge just this part: the others' slots of the list are not read */
        HemDecomp one = m->d;
        const float *pe[HEM_DECOMP_MAX_PARTS] = {0}, *ph[HEM_DECOMP_MAX_PARTS] = {0};
        one.parts = 1;
        one.part[0] = m->d.part[p];
        pe[0] = buf;
        ph[0] = buf + n3;
        hem_decomp_merge_field(&one, m->s, pe, E);
        hem_decomp_merge_field(&one, m->s, ph, H);
    }
    return 0;
}

int hem_fdtd_multi_read_slice(HemFdtdMulti *m, int comp, int axis, uint32_t index, float *out) {
    const HemFdtdSetup *s = m->s;
    const int ax = m->d.axis;
    if (axis == ax) {
        const int p = hem_decomp_owner(&m->d, index);
        if (p < 0 ||
            hem_fdtd_gpu_read_slice(&m->g[p], comp, axis, index - m->d.part[p].a, out) != 0) {
            return fail(m, "slice readback failed");
        }
        return 0;
    }
    const uint32_t dims[3] = {s->nx, s->ny, s->nz};
    const int ua = axis == 0 ? 1 : 0, va = axis == 2 ? 1 : 2;
    const size_t w = dims[ua];
    for (int p = 0; p < m->n; ++p) {
        const HemDecompPart *pt = &m->d.part[p];
        const uint32_t ld[3] = {pt->setup.nx, pt->setup.ny, pt->setup.nz};
        const size_t lw = ld[ua], lh = ld[va];
        float *buf = scratch(m, lw * lh);
        if (!buf || hem_fdtd_gpu_read_slice(&m->g[p], comp, axis, index, buf) != 0) {
            return fail(m, "slice readback failed");
        }
        for (size_t v = 0; v < lh; ++v) {
            for (size_t u = 0; u < lw; ++u) {
                size_t gu = u, gv = v;
                const uint32_t along = (uint32_t)(ua == ax ? u : v) + pt->a;
                if (along < pt->own_lo || along >= pt->own_hi) {
                    continue;
                }
                if (ua == ax) {
                    gu = along;
                } else {
                    gv = along;
                }
                out[gu + w * gv] = buf[u + lw * v];
            }
        }
    }
    return 0;
}

int hem_fdtd_multi_state_get(HemFdtdMulti *m, HemState *st, const char *prefix) {
    const uint64_t head[3] = {m->step, m->since, (uint64_t)m->n};
    hem_state_put_u64(st, prefix, "multi", head, 3);
    for (int i = 0; i < m->n; ++i) {
        char pre[64];
        snprintf(pre, sizeof pre, "%spart%d/", prefix, i);
        if (hem_fdtd_gpu_state_get(&m->g[i], st, pre) != 0) {
            snprintf(m->error, sizeof m->error, "%s", m->g[i].error);
            return -1;
        }
    }
    return st->oom ? -1 : 0;
}

int hem_fdtd_multi_state_set(HemFdtdMulti *m, const HemState *st, const char *prefix, char *err,
                             size_t en) {
    uint64_t head[3];
    if (hem_state_get_u64(st, prefix, "multi", head, 3, err, en) != 0) {
        return -1;
    }
    if (head[2] != (uint64_t)m->n || head[0] > m->s->steps || head[1] > m->s->steps) {
        snprintf(err, en, "the saved run was cut over %llu GPUs; this run uses %d",
                 (unsigned long long)head[2], m->n);
        return -1;
    }
    for (int i = 0; i < m->n; ++i) {
        char pre[64];
        snprintf(pre, sizeof pre, "%spart%d/", prefix, i);
        if (hem_fdtd_gpu_state_set(&m->g[i], st, pre, err, en) != 0) {
            return -1; /* parts before it are restored: the caller starts the run again */
        }
    }
    m->step = (uint32_t)head[0];
    m->since = (uint32_t)head[1];
    return 0;
}

void hem_fdtd_multi_destroy(HemFdtdMulti *m) {
    for (int p = 0; p < HEM_DECOMP_MAX_PARTS; ++p) {
        if (m->g[p].s) {
            hem_fdtd_gpu_destroy(&m->g[p]);
        }
        if (m->gpu[p].instance) {
            hem_gpu_destroy(&m->gpu[p]);
        }
        free(m->send[p]);
        free(m->recv[p]);
    }
    hem_decomp_free(&m->d);
    free(m->tmp);
    char error[sizeof m->error];
    memcpy(error, m->error, sizeof error);
    memset(m, 0, sizeof *m);
    memcpy(m->error, error, sizeof error);
}
