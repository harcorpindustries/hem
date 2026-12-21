/*
 * Public solver API (include/hem/solver.h) on top of the FDTD setup, the CPU reference
 * solver and the GPU solver.
 */
#include "hem/solver.h"

#include "hem/hem.h"

#include "fdtd/fdtd.h"
#include "fdtd/fdtd_gpu.h"
#include "fdtd/fdtd_multi.h"
#include "fdtd/nf2ff.h"
#include "fdtd/pic.h"
#include "fdtd/pic_id.h"
#include "pic/mcc_setup.h"
#include "pic/see.h"
#include "fdtd/photons.h"
#include "fdtd/sparams.h"
#include "gpu/gpu_context.h"
#include "gpu/gpu_selftest.h"
#include "io/out_csv.h"
#include "io/out_vti.h"
#include "io/parse_num.h"
#include "io/run_state.h"
#include "platform/activity.h"
#include "api/solver_state.h"

#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define API_PI 3.14159265358979323846

struct HemSolver {
    HemFdtdSetup setup;
    HemBackend backend;
    HemGpu gpu;
    int own_gpu; /* gpu was opened by this solver */
    HemGpu *gpu_ptr;
    HemFdtdGpu g;
    HemFdtdMulti *multi; /* several GPUs (one slab each), else NULL */
    HemFdtdCpu cpu;
    float *scratch; /* GPU readback staging */
    size_t scratch_size;
    float *dft; /* GPU: DFT buffer, valid while dft_step == g.step */
    long dft_step;
    /* E^2 time sums on the host (CPU and several GPUs; one GPU sums on the device): the sums
     * and their Kahan compensations, 3n each */
    int e2;
    long e2_steps;
    double *e2_sum, *e2_comp;
    char error[256];
};

static void set_err(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

#define FAIL(sv, ...) (set_err((sv)->error, sizeof(sv)->error, __VA_ARGS__), -1)

void hem_solver_options_init(HemSolverOptions *opt) {
    memset(opt, 0, sizeof *opt);
    opt->backend = HEM_BACKEND_AUTO;
}

static void gpu_options(const HemSolverOptions *opt, HemGpuOptions *g) {
    hem_gpu_options_from_env(g);
    if (opt) {
        g->force_fallback = g->force_fallback || opt->force_fallback_adapter;
        g->validation = g->validation || opt->gpu_validation;
        if (opt->gpu_api > HEM_GPU_API_ANY && opt->gpu_api <= HEM_GPU_API_GL) {
            g->backend = (HemGpuBackend)opt->gpu_api; /* same numbering */
        }
        if (opt->gpu_tiling == 1 || opt->gpu_tiling == 2) {
            g->tiling = opt->gpu_tiling == 1;
        }
    }
}

static int open_gpu(const HemSolverOptions *opt, HemGpu *gpu) {
    HemGpuOptions g;
    gpu_options(opt, &g);
    memset(gpu, 0, sizeof *gpu);
    if (hem_gpu_create_instance(gpu, &g) != 0 || hem_gpu_create_device(gpu, &g, NULL) != 0) {
        hem_gpu_destroy(gpu);
        return -1;
    }
    return 0;
}

static float *scratch(HemSolver *sv, size_t floats) {
    if (sv->scratch_size < floats) {
        float *p = (float *)realloc(sv->scratch, floats * sizeof(float));
        if (!p) {
            return NULL;
        }
        sv->scratch = p;
        sv->scratch_size = floats;
    }
    return sv->scratch;
}

/* Create a solver; `shared` (may be NULL) is an open GPU the solver borrows. */
/* The adapters to cut the grid over, from the options or HEM_GPUS: "all", N (the first N
 * hardware GPUs), "same:N" (N devices on the default adapter) or "i,j,..." (adapter indices,
 * repeats allowed). Their number; 0 or 1 for one GPU, -1 on a bad value (message in err). */
static int gpu_list(const HemSolverOptions *opt, const HemGpuOptions *go, int *list, char *err,
                    size_t err_size) {
    int want = opt ? opt->gpu_count : 0;
    const char *env = getenv("HEM_GPUS");
    int same = 0;
    if (want == 0 && env && env[0]) {
        if (strcmp(env, "all") == 0) {
            want = HEM_GPUS_ALL;
        } else if (strncmp(env, "same:", 5) == 0) {
            int devices = 0;
            if (hem_parse_int(env + 5, 1, HEM_DECOMP_MAX_PARTS, &devices) != 0) {
                set_err(err, err_size, "HEM_GPUS: expected same:N, got '%s'", env);
                return -1;
            }
            want = -devices;
        } else if (strchr(env, ',')) {
            int n = 0;
            for (const char *p = env; *p && n < HEM_DECOMP_MAX_PARTS;) {
                char *end;
                const long v = strtol(p, &end, 10);
                if (end == p || v < 0) {
                    set_err(err, err_size, "HEM_GPUS: expected adapter numbers, got '%s'", env);
                    return -1;
                }
                list[n++] = (int)v;
                p = *end == ',' ? end + 1 : end;
                if (*end && *end != ',') {
                    set_err(err, err_size, "HEM_GPUS: expected adapter numbers, got '%s'", env);
                    return -1;
                }
            }
            return n;
        } else if (hem_parse_int(env, 0, HEM_GPUS_ALL, &want) != 0) {
            set_err(err, err_size, "HEM_GPUS: expected a count, all, same:N or a list, got '%s'",
                    env);
            return -1;
        }
    }
    if (want < 0) {
        same = 1;
        want = -want;
    }
    if (want <= 1) {
        return 1;
    }
    const int all = want == HEM_GPUS_ALL;
    if (want > HEM_DECOMP_MAX_PARTS) {
        want = HEM_DECOMP_MAX_PARTS;
    }
    if (same) {
        for (int p = 0; p < want; ++p) {
            list[p] = -1; /* the default adapter, each time */
        }
        return want;
    }
    int hw[HEM_DECOMP_MAX_PARTS];
    const int n = hem_gpu_hardware_adapters(go, hw, HEM_DECOMP_MAX_PARTS);
    if (n < 0 || (!all && n < want)) {
        set_err(err, err_size, "%d GPUs asked for, %d found", want, n < 0 ? 0 : n);
        return -1;
    }
    want = all ? n : want;
    for (int p = 0; p < want; ++p) {
        list[p] = hw[p];
    }
    return want;
}

static HemSolver *solver_create(const HemScene *scene, const HemSolverOptions *opt, HemGpu *shared,
                                char *err, size_t err_size) {
    HemSolver *sv = (HemSolver *)calloc(1, sizeof *sv);
    if (!sv) {
        set_err(err, err_size, "out of memory");
        return NULL;
    }
    sv->dft_step = -1;
    if (hem_fdtd_setup_build(scene, &sv->setup, err, err_size) != 0) {
        free(sv);
        return NULL;
    }
    HemBackend want = opt ? opt->backend : HEM_BACKEND_AUTO;
    if (want != HEM_BACKEND_CPU && !shared) {
        /* several GPUs: one slab of the grid each */
        int list[HEM_DECOMP_MAX_PARTS];
        HemGpuOptions go;
        gpu_options(opt, &go);
        const int n = gpu_list(opt, &go, list, err, err_size);
        if (n < 0) {
            hem_fdtd_setup_free(&sv->setup);
            free(sv);
            return NULL;
        }
        if (n >= 2) {
            const char *he = getenv("HEM_HALO");
            int halo = opt && opt->gpu_halo > 0 ? opt->gpu_halo : 0;
            if (halo == 0 && he && he[0] && hem_parse_int(he, 1, 64, &halo) != 0) {
                HEM_WARN("HEM_HALO: expected 1 to 64, got '%s'; using the default", he);
                halo = 0;
            }
            sv->multi = (HemFdtdMulti *)calloc(1, sizeof *sv->multi);
            if (!sv->multi || hem_fdtd_multi_init(sv->multi, &sv->setup, &go, list, n,
                                                  (uint32_t)(halo > 0 ? halo : 0)) != 0) {
                set_err(err, err_size, "%d GPUs: %s", n,
                        sv->multi ? sv->multi->error : "out of memory");
                free(sv->multi);
                hem_fdtd_setup_free(&sv->setup);
                free(sv);
                return NULL;
            }
            sv->backend = HEM_BACKEND_GPU;
            return sv;
        }
    }
    if (want != HEM_BACKEND_CPU) {
        if (shared) {
            sv->gpu_ptr = shared;
        } else if (open_gpu(opt, &sv->gpu) == 0) {
            sv->gpu_ptr = &sv->gpu;
            sv->own_gpu = 1;
        }
        if (sv->gpu_ptr && hem_fdtd_gpu_init(&sv->g, sv->gpu_ptr, &sv->setup) == 0) {
            sv->backend = HEM_BACKEND_GPU;
        } else {
            if (sv->own_gpu) {
                hem_gpu_destroy(&sv->gpu);
                sv->own_gpu = 0;
            }
            sv->gpu_ptr = NULL;
            if (want == HEM_BACKEND_GPU) {
                if (sv->g.error[0]) {
                    set_err(err, err_size, "GPU solver: %s", sv->g.error);
                } else {
                    set_err(err, err_size, "no usable GPU adapter");
                }
                hem_fdtd_setup_free(&sv->setup);
                free(sv);
                return NULL;
            }
            HEM_WARN("solver: no usable GPU (%s), using the CPU reference solver",
                     sv->g.error[0] ? sv->g.error : "no adapter");
        }
    }
    if (sv->backend != HEM_BACKEND_GPU) {
        if (hem_fdtd_cpu_init(&sv->cpu, &sv->setup) != 0) {
            set_err(err, err_size, "out of memory for the CPU solver");
            hem_fdtd_setup_free(&sv->setup);
            free(sv);
            return NULL;
        }
        sv->backend = HEM_BACKEND_CPU;
    }
    return sv;
}

/* The options struct is part of the ABI: new fields come out of the reserved space. */
_Static_assert(sizeof(HemSolverOptions) == 80, "HemSolverOptions must stay 80 bytes");
/* So is the info struct (tests/api/abi-*.txt): the ints after n_detectors and the reserved
 * doubles together keep the 64 bytes they had in 1.0. */
_Static_assert(sizeof(HemSolverInfo) == 440, "HemSolverInfo must stay 440 bytes");
_Static_assert(sizeof(HemSolverInfo) - offsetof(HemSolverInfo, n_detectors) == 64,
               "HemSolverInfo: new fields must come out of the reserved space");

HemSolver *hem_solver_create(const HemScene *scene, const HemSolverOptions *opt, char *err,
                             size_t err_size) {
    if (!scene) {
        set_err(err, err_size, "no scene");
        return NULL;
    }
    return solver_create(scene, opt, NULL, err, err_size);
}

void hem_solver_destroy(HemSolver *sv) {
    if (!sv) {
        return;
    }
    if (sv->multi) {
        hem_fdtd_multi_destroy(sv->multi);
        free(sv->multi);
    } else if (sv->backend == HEM_BACKEND_GPU) {
        hem_fdtd_gpu_destroy(&sv->g);
    } else {
        hem_fdtd_cpu_free(&sv->cpu);
    }
    if (sv->own_gpu) {
        hem_gpu_destroy(&sv->gpu);
    }
    hem_fdtd_setup_free(&sv->setup);
    free(sv->scratch);
    free(sv->dft);
    free(sv->e2_sum);
    free(sv->e2_comp);
    free(sv);
}

static int user_monitors(const HemFdtdSetup *s) {
    int n = 0;
    for (uint32_t i = 0; i < s->nmon; ++i) {
        n += !s->mon[i].internal && !s->mon[i].photon;
    }
    return n;
}

static int detectors(const HemFdtdSetup *s) {
    int n = 0;
    for (uint32_t i = 0; i < s->nmon; ++i) {
        n += s->mon[i].photon;
    }
    return n;
}

void hem_solver_get_info(const HemSolver *sv, HemSolverInfo *info) {
    if (!info) {
        return;
    }
    memset(info, 0, sizeof *info);
    if (!sv) {
        return;
    }
    const HemFdtdSetup *s = &sv->setup;
    info->backend = sv->backend;
    if (sv->multi) {
        /* "<n> x <adapter>", the name cut to fit */
        snprintf(info->device, sizeof info->device, "%d x %.200s", sv->multi->n,
                 sv->multi->gpu[0].adapter_name);
        info->gpu_count = sv->multi->n;
        info->gpu_halo = (int)sv->multi->d.halo;
    } else {
        snprintf(info->device, sizeof info->device, "%s",
                 sv->backend == HEM_BACKEND_GPU ? sv->gpu_ptr->adapter_name : "CPU reference");
        info->gpu_count = sv->backend == HEM_BACKEND_GPU ? 1 : 0;
    }
    info->nodes[0] = (int)s->nx;
    info->nodes[1] = (int)s->ny;
    info->nodes[2] = (int)s->nz;
    for (int a = 0; a < 3; ++a) {
        info->origin[a] = s->origin[a];
    }
    info->cell[0] = s->dx;
    info->cell[1] = s->dy;
    info->cell[2] = s->dz;
    info->dt = s->dt;
    info->steps = (long)s->steps;
    info->courant = s->courant;
    info->gpu_bytes = hem_fdtd_setup_gpu_bytes(s);
    info->n_probes = (int)s->nprobe;
    info->n_monitors = user_monitors(s);
    info->n_detectors = detectors(s);
    info->n_ports = (int)s->nport;
    info->far_field = s->nf2ff;
    info->far_field_nfreq = s->nf2ff ? (int)s->mon[s->ff_mon[0]].nfreq : 0;
    info->subcell_faces = s->nconf;
    info->dft_decimation = (int)(s->dft_every ? s->dft_every : 1u);
    info->gpu_tiling =
        sv->multi ? sv->multi->g[0].tiling : sv->backend == HEM_BACKEND_GPU && sv->g.tiling;
    const int half =
        sv->multi ? sv->multi->g[0].half : sv->backend == HEM_BACKEND_GPU && sv->g.half;
    info->field_precision = half ? HEM_PRECISION_PREVIEW : HEM_PRECISION_FULL;
}

const char *hem_solver_error(const HemSolver *sv) {
    return sv ? sv->error : "no solver";
}

long hem_solver_steps_done(const HemSolver *sv) {
    if (!sv) {
        return -1;
    }
    if (sv->multi) {
        return (long)sv->multi->step;
    }
    return (long)(sv->backend == HEM_BACKEND_GPU ? sv->g.step : sv->cpu.step);
}

static int fields(HemSolver *sv, const float **E, const float **H);

/* Add E^2 of the current step to the host sums (Kahan). */
static int e2_add(HemSolver *sv) {
    const float *E, *H;
    if (fields(sv, &E, &H) != 0) {
        return -1;
    }
    const size_t n3 = 3u * (size_t)sv->setup.n;
    for (size_t i = 0; i < n3; ++i) {
        const double y = (double)E[i] * E[i] - sv->e2_comp[i];
        const double t = sv->e2_sum[i] + y;
        sv->e2_comp[i] = (t - sv->e2_sum[i]) - y;
        sv->e2_sum[i] = t;
    }
    ++sv->e2_steps;
    return 0;
}

/* One step at a time with the E^2 sums on the host. */
static int host_steps(HemSolver *sv, long n) {
    for (long i = 0; i < n; ++i) {
        if (sv->multi) {
            if (hem_fdtd_multi_run(sv->multi, 1u) != 0) {
                return FAIL(sv, "GPU run failed: %s", sv->multi->error);
            }
        } else {
            hem_fdtd_cpu_run(&sv->cpu, 1u);
        }
        if (e2_add(sv) != 0) {
            return -1;
        }
    }
    return 0;
}

long hem_solver_step(HemSolver *sv, long n) {
    if (!sv) {
        return -1;
    }
    if (n < 0) {
        return FAIL(sv, "negative step count");
    }
    const long left = (long)sv->setup.steps - hem_solver_steps_done(sv);
    if (n > left) {
        n = left;
    }
    if (n > 0 && sv->e2 && (sv->multi || sv->backend != HEM_BACKEND_GPU)) {
        if (host_steps(sv, n) != 0) {
            return -1;
        }
    } else if (n > 0) {
        if (sv->multi) {
            if (hem_fdtd_multi_run(sv->multi, (uint32_t)n) != 0) {
                return FAIL(sv, "GPU run failed: %s", sv->multi->error);
            }
        } else if (sv->backend == HEM_BACKEND_GPU) {
            /* with E^2 sums on, the GPU adds them after each step itself */
            if (hem_fdtd_gpu_run(&sv->g, (uint32_t)n) != 0) {
                return FAIL(sv, "GPU run failed: %s", sv->g.error);
            }
            hem_gpu_wait_idle(sv->gpu_ptr);
            if (hem_gpu_error_since(sv->gpu_ptr, sv->g.err_mark)) {
                return FAIL(sv, "GPU run failed: %s",
                            hem_gpu_error_since(sv->gpu_ptr, sv->g.err_mark));
            }
        } else {
            hem_fdtd_cpu_run(&sv->cpu, (uint32_t)n);
        }
    }
    if (sv->cpu.pic && sv->cpu.pic->ids_exhausted) {
        return FAIL(sv,
                    "particles: the run has made more than %llu particles, the most that can "
                    "have distinct ids; split it into shorter runs or make fewer "
                    "macro-particles (a larger weight)",
                    (unsigned long long)HEM_PIC_ID_LIMIT);
    }
    return hem_solver_steps_done(sv);
}

int hem_solver_run(HemSolver *sv, HemProgressFn progress, void *user) {
    if (!sv) {
        return -1;
    }
    const long total = (long)sv->setup.steps;
    long chunk = total / 50;
    if (chunk < 1) {
        chunk = 1;
    }
    int rc = 0;
    hem_activity_begin(); /* no App Nap or idle sleep while the run goes */
    while (hem_solver_steps_done(sv) < total) {
        if (hem_solver_step(sv, chunk) < 0) {
            rc = -1;
            break;
        }
        if (progress && progress(hem_solver_steps_done(sv), total, user) != 0) {
            break;
        }
    }
    hem_activity_end();
    return rc;
}

int hem_solver_accumulate_e2(HemSolver *sv, int on) {
    if (!sv) {
        return -1;
    }
    const int device = !sv->multi && sv->backend == HEM_BACKEND_GPU;
    if (!on) {
        sv->e2 = 0;
        if (device) {
            sv->g.e2 = 0;
        }
        return 0;
    }
    if (device) {
        if (hem_fdtd_gpu_e2_start(&sv->g) != 0) {
            return FAIL(sv, "E^2 sums: %s", sv->g.error);
        }
        sv->e2 = 1;
        return 0;
    }
    const size_t n3 = 3u * (size_t)sv->setup.n;
    if (!sv->e2_sum) {
        sv->e2_sum = (double *)malloc(n3 * sizeof(double));
        sv->e2_comp = (double *)malloc(n3 * sizeof(double));
        if (!sv->e2_sum || !sv->e2_comp) {
            free(sv->e2_sum);
            free(sv->e2_comp);
            sv->e2_sum = sv->e2_comp = NULL;
            return FAIL(sv, "out of memory (E^2 sums)");
        }
    }
    memset(sv->e2_sum, 0, n3 * sizeof(double));
    memset(sv->e2_comp, 0, n3 * sizeof(double));
    sv->e2_steps = 0;
    sv->e2 = 1;
    return 0;
}

long hem_solver_read_e2(HemSolver *sv, double *out, size_t count) {
    if (!sv) {
        return -1;
    }
    const size_t n3 = 3u * (size_t)sv->setup.n;
    if (!out || count < n3) {
        return FAIL(sv, "E^2 buffer too small (%zu doubles, need %zu)", count, n3);
    }
    if (!sv->multi && sv->backend == HEM_BACKEND_GPU) {
        if (hem_fdtd_gpu_e2_read(&sv->g, out) != 0) {
            return FAIL(sv, "E^2 readback failed: %s", sv->g.error);
        }
        return (long)sv->g.e2_steps;
    }
    if (!sv->e2_sum) {
        memset(out, 0, n3 * sizeof(double));
        return 0;
    }
    memcpy(out, sv->e2_sum, n3 * sizeof(double));
    return sv->e2_steps;
}

/* ------------------------------------------------------------------ probes */

const char *hem_solver_probe_name(const HemSolver *sv, int probe) {
    if (!sv || probe < 0 || (uint32_t)probe >= sv->setup.nprobe) {
        return "";
    }
    return sv->setup.probe_name[probe];
}

/* All probe rows of the run (steps * nprobe floats; rows past steps_done are zero). */
static const float *probe_rows(HemSolver *sv) {
    const HemFdtdSetup *s = &sv->setup;
    if (sv->backend == HEM_BACKEND_CPU) {
        return sv->cpu.probe_out;
    }
    float *buf = scratch(sv, (size_t)s->steps * (s->nprobe ? s->nprobe : 1u));
    if (!buf || (sv->multi ? hem_fdtd_multi_read_probes(sv->multi, buf)
                           : hem_fdtd_gpu_read_probes(&sv->g, buf)) != 0) {
        return NULL;
    }
    return buf;
}

int hem_solver_read_probes(HemSolver *sv, float *out, size_t count) {
    if (!sv) {
        return -1;
    }
    if (!out && count > 0) {
        return FAIL(sv, "no output buffer");
    }
    const size_t need = (size_t)hem_solver_steps_done(sv) * sv->setup.nprobe;
    if (count < need) {
        return FAIL(sv, "probe buffer too small (%zu floats, need %zu)", count, need);
    }
    if (need == 0) {
        return 0;
    }
    const float *rows = probe_rows(sv);
    if (!rows) {
        return FAIL(sv, "probe readback failed");
    }
    memcpy(out, rows, need * sizeof(float));
    return 0;
}

/* ------------------------------------------------------------------ fields */

/* Pointers to the full E and H arrays (3n floats each). */
static int fields(HemSolver *sv, const float **E, const float **H) {
    if (sv->backend == HEM_BACKEND_CPU) {
        *E = sv->cpu.E;
        *H = sv->cpu.H;
        return 0;
    }
    const size_t n3 = (size_t)(3 * sv->setup.n);
    float *buf = scratch(sv, 2 * n3);
    if (!buf || (sv->multi ? hem_fdtd_multi_read_fields(sv->multi, buf, buf + n3)
                           : hem_fdtd_gpu_read_fields(&sv->g, buf, buf + n3)) != 0) {
        return FAIL(sv, "field readback failed");
    }
    *E = buf;
    *H = buf + n3;
    return 0;
}

int hem_solver_read_field(HemSolver *sv, HemComponent comp, float *out, size_t count) {
    if (!sv) {
        return -1;
    }
    if (!out && count > 0) {
        return FAIL(sv, "no output buffer");
    }
    const size_t n = (size_t)sv->setup.n;
    if ((int)comp < 0 || (int)comp > 5) {
        return FAIL(sv, "invalid field component");
    }
    if (count < n) {
        return FAIL(sv, "field buffer too small (%zu floats, need %zu)", count, n);
    }
    const float *E, *H;
    if (fields(sv, &E, &H) != 0) {
        return -1;
    }
    const float *src = comp < HEM_HX ? E + (size_t)comp * n : H + (size_t)(comp - HEM_HX) * n;
    memcpy(out, src, n * sizeof(float));
    return 0;
}

int hem_solver_read_slice(HemSolver *sv, HemComponent comp, int axis, int index, float *out,
                          size_t count) {
    if (!sv) {
        return -1;
    }
    if (!out && count > 0) {
        return FAIL(sv, "no output buffer");
    }
    const HemFdtdSetup *s = &sv->setup;
    const uint32_t dims[3] = {s->nx, s->ny, s->nz};
    if ((int)comp < 0 || (int)comp > 5) {
        return FAIL(sv, "invalid field component");
    }
    if (axis < 0 || axis > 2) {
        return FAIL(sv, "invalid slice axis %d (0..2)", axis);
    }
    if (index < 0 || (uint32_t)index >= dims[axis]) {
        return FAIL(sv, "slice index %d outside 0..%u", index, dims[axis] - 1u);
    }
    const int ua = axis == 0 ? 1 : 0, va = axis == 2 ? 1 : 2;
    const size_t w = dims[ua], h = dims[va];
    if (!out || count < w * h) {
        return FAIL(sv, "slice buffer too small (%zu floats, need %zu)", count, w * h);
    }
    if (sv->backend != HEM_BACKEND_CPU) {
        if ((sv->multi
                 ? hem_fdtd_multi_read_slice(sv->multi, (int)comp, axis, (uint32_t)index, out)
                 : hem_fdtd_gpu_read_slice(&sv->g, (int)comp, axis, (uint32_t)index, out)) != 0) {
            return FAIL(sv, "slice readback failed");
        }
        return 0;
    }
    const size_t n = (size_t)s->n;
    const float *src = (comp < HEM_HX ? sv->cpu.E : sv->cpu.H) + (size_t)(comp % 3) * n;
    for (size_t v = 0; v < h; ++v) {
        for (size_t u = 0; u < w; ++u) {
            size_t p[3];
            p[axis] = (size_t)index;
            p[ua] = u;
            p[va] = v;
            out[u + w * v] = src[p[0] + s->nx * (p[1] + (size_t)s->ny * p[2])];
        }
    }
    return 0;
}

int hem_solver_read_material_slice(HemSolver *sv, HemComponent comp, int axis, int index, int *out,
                                   size_t count) {
    if (!sv) {
        return -1;
    }
    if (!out && count > 0) {
        return FAIL(sv, "no output buffer");
    }
    const HemFdtdSetup *s = &sv->setup;
    const uint32_t dims[3] = {s->nx, s->ny, s->nz};
    if ((int)comp < 0 || (int)comp > 2) {
        return FAIL(sv, "material slices are for Ex, Ey or Ez nodes");
    }
    if (axis < 0 || axis > 2) {
        return FAIL(sv, "invalid slice axis %d (0..2)", axis);
    }
    if (index < 0 || (uint32_t)index >= dims[axis]) {
        return FAIL(sv, "slice index %d outside 0..%u", index, dims[axis] - 1u);
    }
    const int ua = axis == 0 ? 1 : 0, va = axis == 2 ? 1 : 2;
    const size_t w = dims[ua], h = dims[va];
    if (count < w * h) {
        return FAIL(sv, "slice buffer too small (%zu ints, need %zu)", count, w * h);
    }
    if (!s->mat_e) {
        return FAIL(sv, "no material map");
    }
    for (size_t v = 0; v < h; ++v) {
        for (size_t u = 0; u < w; ++u) {
            size_t p[3];
            p[axis] = (size_t)index;
            p[ua] = u;
            p[va] = v;
            const uint32_t m = s->mat_e[p[0] + s->nx * (p[1] + (size_t)s->ny * p[2])];
            out[u + w * v] = (int)((m >> (8 * (int)comp)) & 0xFFu);
        }
    }
    return 0;
}

void hem_solver_node_position(const HemSolver *sv, HemComponent comp, int i, int j, int k,
                              double pos[3]) {
    if (!pos) {
        return;
    }
    /* an invalid component or a node outside the grid has no position */
    if (!sv || (int)comp < 0 || (int)comp > 5 || i < 0 || j < 0 || k < 0 ||
        (uint32_t)i >= sv->setup.nx || (uint32_t)j >= sv->setup.ny || (uint32_t)k >= sv->setup.nz) {
        pos[0] = pos[1] = pos[2] = NAN;
        return;
    }
    hem_fdtd_node_pos(&sv->setup, comp, (uint32_t)i, (uint32_t)j, (uint32_t)k, pos);
}

/* ------------------------------------------------------------------ DFT monitors */

static const float *dft_data(HemSolver *sv) {
    const HemFdtdSetup *s = &sv->setup;
    if (!s->dft_count) {
        return NULL;
    }
    if (sv->backend == HEM_BACKEND_CPU) {
        return sv->cpu.dft;
    }
    if (sv->dft && sv->dft_step == hem_solver_steps_done(sv)) {
        return sv->dft;
    }
    if (!sv->dft) {
        sv->dft = (float *)malloc((size_t)s->dft_count * sizeof(float));
        if (!sv->dft) {
            return NULL;
        }
    }
    if ((sv->multi ? hem_fdtd_multi_read_dft(sv->multi, sv->dft)
                   : hem_fdtd_gpu_read_dft(&sv->g, sv->dft)) != 0) {
        return NULL;
    }
    sv->dft_step = hem_solver_steps_done(sv);
    return sv->dft;
}

/* Internal monitor index of user monitor `m`, or -1. */
static int monitor_index(const HemFdtdSetup *s, int m) {
    if (m < 0) {
        return -1;
    }
    int k = 0;
    for (uint32_t i = 0; i < s->nmon; ++i) {
        if (!s->mon[i].internal && !s->mon[i].photon && k++ == m) {
            return (int)i;
        }
    }
    return -1;
}

/* Internal monitor index of photon detector `d`, or -1. */
static int detector_index(const HemFdtdSetup *s, int d) {
    if (d < 0) {
        return -1;
    }
    int k = 0;
    for (uint32_t i = 0; i < s->nmon; ++i) {
        if (s->mon[i].photon && k++ == d) {
            return (int)i;
        }
    }
    return -1;
}

/* Flux map of internal monitor `mi` (malloc'd, (w - 1) (h - 1) doubles), or NULL. */
static double *detector_flux(HemSolver *sv, int mi) {
    const HemFdtdMonitor *m = &sv->setup.mon[mi];
    const float *dft = dft_data(sv);
    if (!dft) {
        (void)FAIL(sv, "DFT readback failed");
        return NULL;
    }
    double *flux = (double *)malloc((size_t)(m->w - 1) * (m->h - 1) * sizeof(double));
    if (!flux) {
        (void)FAIL(sv, "out of memory");
        return NULL;
    }
    hem_photon_flux(&sv->setup, dft, (uint32_t)mi, flux);
    return flux;
}

int hem_solver_detector_info(HemSolver *sv, int detector, HemDetectorInfo *info) {
    if (!sv || !info) {
        return -1;
    }
    const HemFdtdSetup *s = &sv->setup;
    const int mi = detector_index(s, detector);
    if (mi < 0) {
        return FAIL(sv, "no photon detector %d", detector);
    }
    const HemFdtdMonitor *m = &s->mon[mi];
    const double d[3] = {s->dx, s->dy, s->dz};
    const uint32_t ua = m->axis == 0 ? 1u : 0u, va = m->axis == 2 ? 1u : 2u;
    memset(info, 0, sizeof *info);
    snprintf(info->name, sizeof info->name, "%s", m->name);
    info->axis = (int)m->axis;
    info->position = s->origin[m->axis] + (double)m->index * d[m->axis];
    info->width = (int)m->w - 1;
    info->height = (int)m->h - 1;
    for (int a = 0; a < 3; ++a) {
        info->origin[a] = s->origin[a];
    }
    info->origin[m->axis] = info->position;
    info->origin[ua] += (double)m->u0 * d[ua];
    info->origin[va] += (double)m->v0 * d[va];
    info->cell[0] = d[ua];
    info->cell[1] = d[va];
    info->frequency = m->freq[0];
    info->photons = (long)m->photons;
    info->seed = m->seed;
    double *flux = detector_flux(sv, mi);
    if (!flux) {
        return -1;
    }
    double e = 0.0;
    const size_t cells = (size_t)info->width * (size_t)info->height;
    for (size_t i = 0; i < cells; ++i) {
        e += fabs(flux[i]);
    }
    free(flux);
    info->energy_per_hz = e * d[ua] * d[va];
    info->photons_per_hz = info->energy_per_hz / (HEM_PLANCK * info->frequency);
    return 0;
}

int hem_solver_read_detector_flux(HemSolver *sv, int detector, double *out, size_t count) {
    if (!sv) {
        return -1;
    }
    const int mi = detector_index(&sv->setup, detector);
    if (mi < 0) {
        return FAIL(sv, "no photon detector %d", detector);
    }
    const HemFdtdMonitor *m = &sv->setup.mon[mi];
    const size_t cells = (size_t)(m->w - 1) * (m->h - 1);
    if (!out || count < cells) {
        return FAIL(sv, "detector buffer too small (%zu doubles, need %zu)", count, cells);
    }
    double *flux = detector_flux(sv, mi);
    if (!flux) {
        return -1;
    }
    memcpy(out, flux, cells * sizeof(double));
    free(flux);
    return 0;
}

int hem_solver_write_photons_csv(HemSolver *sv, int detector, const char *path) {
    HemDetectorInfo di;
    if (!sv || !path || hem_solver_detector_info(sv, detector, &di) != 0) {
        return -1;
    }
    double *hits = (double *)malloc(2 * (size_t)di.photons * sizeof(double));
    if (!hits) {
        return FAIL(sv, "out of memory");
    }
    if (hem_solver_detector_hits(sv, detector, di.photons, di.seed, hits, 2 * (size_t)di.photons) !=
        0) {
        free(hits);
        return -1;
    }
    const int rc = hem_photon_write_csv(path, di.name, di.axis, di.frequency, di.energy_per_hz,
                                        hits, di.photons);
    free(hits);
    return rc == 0 ? 0 : FAIL(sv, "cannot write %s", path);
}

int hem_solver_detector_hits(HemSolver *sv, int detector, long n, unsigned int seed, double *out,
                             size_t count) {
    if (!sv) {
        return -1;
    }
    const HemFdtdSetup *s = &sv->setup;
    const int mi = detector_index(s, detector);
    if (mi < 0) {
        return FAIL(sv, "no photon detector %d", detector);
    }
    if (n < 0 || n > HEM_MAX_PHOTONS) {
        return FAIL(sv, "photons must be 0 to %d", HEM_MAX_PHOTONS);
    }
    if (!out || count < 2 * (size_t)n) {
        return FAIL(sv, "hit buffer too small (%zu doubles, need %zu)", count, 2 * (size_t)n);
    }
    const HemFdtdMonitor *m = &s->mon[mi];
    double *flux = detector_flux(sv, mi);
    if (!flux) {
        return -1;
    }
    /* events in metres: origin and cell size along u and v */
    const double d[3] = {s->dx, s->dy, s->dz};
    const uint32_t ua = m->axis == 0 ? 1u : 0u, va = m->axis == 2 ? 1u : 2u;
    const double place[4] = {s->origin[ua] + (double)m->u0 * d[ua], d[ua],
                             s->origin[va] + (double)m->v0 * d[va], d[va]};
    const int rc = hem_photon_sample_at(flux, (int)m->w - 1, (int)m->h - 1, n, seed, place, out);
    free(flux);
    if (rc != 0) {
        return FAIL(sv, "detector '%s': no light has reached it yet", m->name);
    }
    return 0;
}

int hem_solver_monitor_info(const HemSolver *sv, int monitor, HemMonitorInfo *info) {
    if (!sv) {
        return -1;
    }
    if (!info) {
        return -1;
    }
    const HemFdtdSetup *s = &sv->setup;
    const int mi = monitor_index(s, monitor);
    if (mi < 0) {
        /* the error text is the solver's scratch, not its state */
        set_err(((HemSolver *)sv)->error, sizeof sv->error, "no monitor %d", monitor);
        return -1;
    }
    const HemFdtdMonitor *m = &s->mon[mi];
    const double d[3] = {s->dx, s->dy, s->dz};
    memset(info, 0, sizeof *info);
    snprintf(info->name, sizeof info->name, "%s", m->name);
    info->axis = (int)m->axis;
    info->position = s->origin[m->axis] + (double)m->index * d[m->axis];
    info->width = (int)m->w;
    info->height = (int)m->h;
    const uint32_t ua = m->axis == 0 ? 1u : 0u, va = m->axis == 2 ? 1u : 2u;
    for (int a = 0; a < 3; ++a) {
        info->origin[a] = s->origin[a];
    }
    info->origin[m->axis] = info->position;
    info->origin[ua] += (double)m->u0 * d[ua];
    info->origin[va] += (double)m->v0 * d[va];
    info->nfreq = (int)m->nfreq;
    for (uint32_t f = 0; f < m->nfreq; ++f) {
        info->freq[f] = m->freq[f];
    }
    return 0;
}

int hem_solver_read_monitor(HemSolver *sv, int monitor, int freq_index, float *out, size_t count) {
    if (!sv) {
        return -1;
    }
    if (!out && count > 0) {
        return FAIL(sv, "no output buffer");
    }
    const HemFdtdSetup *s = &sv->setup;
    const int mi = monitor_index(s, monitor);
    if (mi < 0) {
        return FAIL(sv, "no monitor %d", monitor);
    }
    const HemFdtdMonitor *m = &s->mon[mi];
    if (freq_index < 0 || (uint32_t)freq_index >= m->nfreq) {
        return FAIL(sv, "monitor '%s' has no frequency %d", m->name, freq_index);
    }
    const size_t cells = (size_t)m->w * m->h;
    if (count < 6 * cells) {
        return FAIL(sv, "monitor buffer too small (%zu floats, need %zu)", count, 6 * cells);
    }
    const float *dft = dft_data(sv);
    if (!dft) {
        return FAIL(sv, "DFT readback failed");
    }
    const float *base = dft + m->offset + (size_t)freq_index * m->ncomp * 2u * cells;
    const float dt = (float)s->dt;
    for (size_t i = 0; i < 6 * cells; ++i) {
        out[i] = base[i] * dt;
    }
    return 0;
}

/* ------------------------------------------------------------------ far field */

double hem_solver_far_field_freq(const HemSolver *sv, int freq_index) {
    if (!sv) {
        return 0.0;
    }
    const HemFdtdSetup *s = &sv->setup;
    if (!s->nf2ff || freq_index < 0 || (uint32_t)freq_index >= s->mon[s->ff_mon[0]].nfreq) {
        return 0.0;
    }
    return s->mon[s->ff_mon[0]].freq[freq_index];
}

/* The checks hem_solver_rcs and hem_solver_rcs_many share; the DFT data, or NULL (failed). */
static const float *rcs_begin(HemSolver *sv, int freq_index, const void *out) {
    if (!out) {
        (void)FAIL(sv, "no output buffer");
        return NULL;
    }
    const HemFdtdSetup *s = &sv->setup;
    if (!s->nf2ff) {
        (void)FAIL(sv, "the scene has no far-field box");
        return NULL;
    }
    if (freq_index < 0 || (uint32_t)freq_index >= s->mon[s->ff_mon[0]].nfreq) {
        (void)FAIL(sv, "no far-field frequency %d", freq_index);
        return NULL;
    }
    const float *dft = dft_data(sv);
    if (!dft) {
        (void)FAIL(sv, "DFT readback failed");
    }
    return dft;
}

static int rcs_end(HemSolver *sv, int freq_index, int rc) {
    const HemFdtdSetup *s = &sv->setup;
    if (rc == -2) {
        return FAIL(sv,
                    "the plane wave has almost no energy at %.6g Hz (outside its spectrum): "
                    "the RCS is undefined there",
                    s->mon[s->ff_mon[0]].freq[freq_index]);
    }
    if (rc != 0) {
        return FAIL(sv, "far-field transform failed (it needs a plane-wave excitation)");
    }
    return 0;
}

int hem_solver_rcs_many(HemSolver *sv, int freq_index, size_t count, const double *theta,
                        const double *phi, double *out) {
    if (!sv) {
        return -1;
    }
    if (count > 0 && (!theta || !phi)) {
        return FAIL(sv, "no directions");
    }
    const float *dft = rcs_begin(sv, freq_index, out);
    if (!dft) {
        return -1;
    }
    return rcs_end(sv, freq_index,
                   hem_nf2ff_rcs_many(&sv->setup, dft, (uint32_t)freq_index, count, theta, phi,
                                      (double(*)[3])out));
}

int hem_solver_rcs(HemSolver *sv, int freq_index, double theta, double phi, double out[3]) {
    if (!sv) {
        return -1;
    }
    const float *dft = rcs_begin(sv, freq_index, out);
    if (!dft) {
        return -1;
    }
    return rcs_end(sv, freq_index,
                   hem_nf2ff_rcs(&sv->setup, dft, (uint32_t)freq_index, theta, phi, out));
}

/* ------------------------------------------------------------------ ports */

int hem_solver_read_port_voltages(HemSolver *sv, float *out, size_t count) {
    if (!sv) {
        return -1;
    }
    if (!out && count > 0) {
        return FAIL(sv, "no output buffer");
    }
    const HemFdtdSetup *s = &sv->setup;
    const size_t need = (size_t)hem_solver_steps_done(sv) * s->nport;
    if (count < need) {
        return FAIL(sv, "port buffer too small (%zu floats, need %zu)", count, need);
    }
    if (need == 0) {
        return 0;
    }
    if (sv->backend == HEM_BACKEND_CPU) {
        memcpy(out, sv->cpu.port_v, need * sizeof(float));
        return 0;
    }
    float *buf = scratch(sv, (size_t)s->steps * s->nport);
    if (!buf || (sv->multi ? hem_fdtd_multi_read_ports(sv->multi, buf)
                           : hem_fdtd_gpu_read_ports(&sv->g, buf)) != 0) {
        return FAIL(sv, "port readback failed");
    }
    memcpy(out, buf, need * sizeof(float));
    return 0;
}

/* ------------------------------------------------------------------ files */

int hem_solver_write_probes_csv(HemSolver *sv, const char *path) {
    if (!sv) {
        return -1;
    }
    if (!path) {
        return FAIL(sv, "no file path");
    }
    const float *rows = sv->setup.nprobe ? probe_rows(sv) : NULL;
    if (sv->setup.nprobe && !rows) {
        return FAIL(sv, "probe readback failed");
    }
    if (hem_write_probes_csv(path, &sv->setup, rows, (uint32_t)hem_solver_steps_done(sv)) != 0) {
        return FAIL(sv, "cannot write %s", path);
    }
    return 0;
}

int hem_solver_write_far_field_csv(HemSolver *sv, const char *path) {
    if (!sv) {
        return -1;
    }
    if (!path) {
        return FAIL(sv, "no file path");
    }
    const HemFdtdSetup *s = &sv->setup;
    if (!s->nf2ff) {
        return FAIL(sv, "the scene has no far-field box");
    }
    const float *dft = dft_data(sv);
    if (!dft) {
        return FAIL(sv, "DFT readback failed");
    }
    FILE *f = fopen(path, "w");
    if (!f) {
        return FAIL(sv, "cannot write %s", path);
    }
    fprintf(f, "freq_hz,phi_deg,theta_deg,rcs_m2,rcs_dbsm,rcs_theta_m2,rcs_phi_m2\n");
    const HemFdtdMonitor *m = &s->mon[s->ff_mon[0]];
    int rc = 0;
    /* both cuts of a frequency in one batch: theta 0..180 deg at phi 0, then at phi 90 */
    double th[362], ph[362], out[362][3];
    for (int q = 0; q < 362; ++q) {
        th[q] = (q % 181) * API_PI / 180.0;
        ph[q] = (q / 181) * API_PI / 2.0;
    }
    for (uint32_t fi = 0; fi < m->nfreq && rc == 0; ++fi) {
        const int r = hem_nf2ff_rcs_many(s, dft, fi, 362, th, ph, out);
        if (r == -2) { /* no incident energy there: leave the frequency out */
            HEM_WARN("far field: skipping %.6g Hz, outside the plane wave's spectrum", m->freq[fi]);
            continue;
        }
        if (r != 0) {
            rc = FAIL(sv, "far-field transform failed");
            break;
        }
        for (int q = 0; q < 362; ++q) {
            fprintf(f, "%.6e,%d,%d,%.6e,%.3f,%.6e,%.6e\n", m->freq[fi], (q / 181) * 90, q % 181,
                    out[q][0], 10.0 * log10(out[q][0] + 1e-300), out[q][1], out[q][2]);
        }
    }
    if (fclose(f) != 0 && rc == 0) {
        rc = FAIL(sv, "cannot write %s", path);
    }
    return rc;
}

int hem_solver_write_monitor_vti(HemSolver *sv, int monitor, const char *path) {
    if (!sv) {
        return -1;
    }
    if (!path) {
        return FAIL(sv, "no file path");
    }
    const int mi = monitor_index(&sv->setup, monitor);
    if (mi < 0) {
        return FAIL(sv, "no monitor %d", monitor);
    }
    const float *dft = dft_data(sv);
    if (!dft) {
        return FAIL(sv, "DFT readback failed");
    }
    if (hem_write_vti_monitor(path, &sv->setup, (uint32_t)mi, dft) != 0) {
        return FAIL(sv, "cannot write %s", path);
    }
    return 0;
}

int hem_solver_write_fields_vti(HemSolver *sv, const char *path) {
    if (!sv) {
        return -1;
    }
    if (!path) {
        return FAIL(sv, "no file path");
    }
    const float *E, *H;
    if (fields(sv, &E, &H) != 0) {
        return -1;
    }
    if (hem_write_vti_fields(path, &sv->setup, E, H) != 0) {
        return FAIL(sv, "cannot write %s", path);
    }
    return 0;
}

/* ------------------------------------------------------------------ charged particles */

static HemPic *solver_pic(const HemSolver *sv) {
    return sv && sv->backend == HEM_BACKEND_CPU ? sv->cpu.pic : NULL;
}

static int has_particles(const HemSolver *sv) {
    return sv && sv->setup.pic && (solver_pic(sv) || (sv->backend == HEM_BACKEND_GPU && sv->g.pic));
}

/* Electric and magnetic energy on the grid: eps and mu of each edge and face follow from
 * the update coefficients (Cb = dt / eps, Db = dt / mu, lossless). */
static double field_energy(const HemFdtdSetup *s, const float *Ef, const float *Hf) {
    const double dv = s->dx * s->dy * s->dz;
    double we = 0.0, wh = 0.0;
    for (int a = 0; a < 3; ++a) {
        const float *E = Ef + (size_t)a * s->n, *H = Hf + (size_t)a * s->n;
        for (uint64_t c = 0; c < s->n; ++c) {
            const float *ce = &s->coef[((s->mat_e[c] >> (8 * a)) & 0xFFu) * 4];
            const float *ch = &s->coef[((s->mat_h[c] >> (8 * a)) & 0xFFu) * 4];
            if (ce[1] > 0.0f) {
                we += (double)E[c] * E[c] * (s->dt / ce[1]);
            }
            if (ch[3] > 0.0f) {
                wh += (double)H[c] * H[c] * (s->dt / ch[3]);
            }
        }
    }
    return 0.5 * (we + wh) * dv;
}

/* The collision totals of either solver (zero without collisions). */
static void collision_totals(HemSolver *sv, HemPicCollisions *c) {
    memset(c, 0, sizeof *c);
    const HemPic *p = solver_pic(sv);
    if (p) {
        *c = p->coll;
    } else {
        (void)hem_fdtd_gpu_pic_collisions(&sv->g, c);
    }
}

static void add_collision_stats(HemSolver *sv, HemParticleStats *out) {
    const MccSetup *m = sv->setup.pic ? sv->setup.pic->mcc : NULL;
    if (!m) {
        return;
    }
    HemPicCollisions c;
    collision_totals(sv, &c);
    for (int s = 0; s < m->nspecies && s < HEM_MAX_SPECIES; ++s) {
        const MccSpecies *sp = m->sp[s];
        for (int k = 0; sp && k < sp->nproc; ++k) {
            out->collisions += c.count[s][k];
            if (sp->proc[k].kind == MCC_IONISATION) {
                out->ionisations += c.count[s][k];
            }
        }
        out->gas_heat += c.heat[s];
        out->inelastic_energy += c.inelastic[s];
    }
}

/* The emission tallies of either solver, or NULL without emission. */
static const HemPicSeeTally *see_tally(HemSolver *sv) {
    if (!sv->setup.pic || !sv->setup.pic->see) {
        return NULL;
    }
    const HemPic *p = solver_pic(sv);
    return p ? &p->see : hem_fdtd_gpu_pic_see(&sv->g);
}

static void add_emission_stats(HemSolver *sv, HemParticleStats *out) {
    const HemPicSeeTally *t = see_tally(sv);
    if (!t) {
        return;
    }
    const SeeSetup *m = sv->setup.pic->see;
    for (int k = 0; k < m->nsurf * m->nspecies; ++k) {
        out->secondary_electrons += t->emi[k];
    }
}

int hem_solver_emission(HemSolver *sv, int surface, int species, double *impacts, double *emitted) {
    if (!sv || !has_particles(sv)) {
        return sv ? FAIL(sv, "the scene has no particles") : -1;
    }
    const HemPicSeeTally *t = see_tally(sv);
    if (!t) {
        return FAIL(sv, "the scene has no secondary emission");
    }
    const HemPicSetup *ps = sv->setup.pic;
    const SeeSetup *m = ps->see;
    if (species < 0 || species >= m->nspecies) {
        return FAIL(sv, "no species %d", species);
    }
    int f = -1;
    if (surface >= ps->nshapes && surface < ps->nshapes + SEE_WALLS) {
        f = m->npec + (surface - ps->nshapes);
    }
    for (int k = 0; k < m->npec && f < 0; ++k) {
        f = ps->pec_index[k] == surface ? k : -1;
    }
    if (f < 0) {
        return FAIL(sv, "surface %d is neither a metal object nor a face of the domain", surface);
    }
    const size_t at = (size_t)f * (size_t)m->nspecies + (size_t)species;
    if (impacts) {
        *impacts = t->imp[at] * ps->w[species];
    }
    if (emitted) {
        *emitted = t->emi[at] * ps->w[species];
    }
    return 0;
}

int hem_solver_collision_counts(HemSolver *sv, int species, double *counts, int *kinds, int max) {
    if (!sv || !has_particles(sv)) {
        return sv ? FAIL(sv, "the scene has no particles") : -1;
    }
    const HemPicSetup *ps = sv->setup.pic;
    if (!ps || species < 0 || species >= ps->nspecies) {
        return FAIL(sv, "no species %d", species);
    }
    const MccSpecies *sp = ps->mcc ? ps->mcc->sp[species] : NULL;
    if (!sp) {
        return 0;
    }
    HemPicCollisions c;
    collision_totals(sv, &c);
    int n = 0;
    for (int k = 0; k < sp->nproc && k < max; ++k, ++n) {
        if (counts) {
            counts[k] = c.count[species][k];
        }
        if (kinds) {
            kinds[k] = (int)sp->proc[k].kind;
        }
    }
    return n;
}

int hem_solver_particle_stats(HemSolver *sv, HemParticleStats *out) {
    if (!out) {
        return sv ? FAIL(sv, "no output") : -1;
    }
    memset(out, 0, sizeof *out);
    if (!has_particles(sv)) {
        return sv ? FAIL(sv, "the scene has no particles") : -1;
    }
    const HemPic *p = solver_pic(sv);
    if (p) {
        out->count = p->n;
        out->injected = p->injected;
        out->removed = p->removed;
        out->dropped = p->dropped;
        out->kinetic_energy = hem_pic_kinetic_energy(p);
        out->field_energy = field_energy(&sv->setup, sv->cpu.E, sv->cpu.H);
        out->escaped_charge = p->escaped;
        add_collision_stats(sv, out);
        add_emission_stats(sv, out);
        return 0;
    }
    HemPicGpuStats st;
    if (hem_fdtd_gpu_pic_stats(&sv->g, &st) != 0) {
        return FAIL(sv, "GPU: %s", sv->g.error);
    }
    out->count = st.count;
    out->injected = st.injected;
    out->removed = st.removed;
    out->dropped = st.dropped;
    out->kinetic_energy = st.kinetic_energy;
    out->escaped_charge = st.escaped_charge;
    add_collision_stats(sv, out);
    add_emission_stats(sv, out);
    /* summed on the GPU, as the kinetic energy: no field readback */
    if (hem_fdtd_gpu_field_energy(&sv->g, &out->field_energy) != 0) {
        return FAIL(sv, "GPU: %s", sv->g.error[0] ? sv->g.error : "field energy failed");
    }
    return 0;
}

int hem_solver_read_wall_heat(HemSolver *sv, double *out, size_t count, int reset) {
    if (!sv) {
        return -1;
    }
    if (!has_particles(sv)) {
        return FAIL(sv, "the scene has no particles%s",
                    sv->multi ? " (or they are not supported on several GPUs)" : "");
    }
    const size_t n = (size_t)sv->setup.n;
    if (out && count < n) {
        return FAIL(sv, "wall heat buffer too small (%zu doubles, need %zu)", count, n);
    }
    HemPic *p = solver_pic(sv);
    if (p) {
        if (out) {
            memcpy(out, p->wall_heat, n * sizeof(double));
        }
        if (reset) {
            memset(p->wall_heat, 0, n * sizeof(double));
        }
        return 0;
    }
    if (hem_fdtd_gpu_pic_wall_heat(&sv->g, out, reset) != 0) {
        return FAIL(sv, "wall heat readback failed: %s", sv->g.error);
    }
    return 0;
}

int hem_solver_collected_charge(const HemSolver *sv, int object, double *charge) {
    const HemPic *p = solver_pic(sv);
    if (p) {
        if (!charge || object < 0 || object >= p->ps->nshapes) {
            return -1;
        }
        *charge = p->collected[object];
        return 0;
    }
    if (!has_particles(sv)) {
        return -1;
    }
    return hem_fdtd_gpu_pic_collected(&sv->g, object, charge);
}

long hem_solver_read_particles(HemSolver *sv, float *pos, float *mom, int *species, long max) {
    if (!has_particles(sv)) {
        return sv ? FAIL(sv, "the scene has no particles") : -1;
    }
    if (max < 0) {
        return FAIL(sv, "negative count");
    }
    const HemPic *p = solver_pic(sv);
    if (!p) {
        const long n = hem_fdtd_gpu_pic_read(&sv->g, pos, mom, species, max);
        return n < 0 ? FAIL(sv, "GPU: %s", sv->g.error) : n;
    }
    const HemPicSetup *ps = p->ps;
    const long n = p->n < max ? p->n : max;
    for (long i = 0; i < n; ++i) {
        for (int a = 0; a < 3; ++a) {
            if (pos) {
                pos[3 * i + a] = (float)(ps->origin[a] + p->x[3 * i + a] * ps->d[a]);
            }
            if (mom) {
                mom[3 * i + a] = (float)p->u[3 * i + a];
            }
        }
        if (species) {
            species[i] = p->sp[i];
        }
    }
    return n;
}

long hem_solver_read_particle_ids(HemSolver *sv, uint32_t *ids, long max) {
    if (!has_particles(sv)) {
        return sv ? FAIL(sv, "the scene has no particles") : -1;
    }
    if (max < 0 || !ids) {
        return FAIL(sv, "no output");
    }
    const HemPic *p = solver_pic(sv);
    if (!p) {
        const long n = hem_fdtd_gpu_pic_read_ids(&sv->g, ids, max);
        return n < 0 ? FAIL(sv, "GPU: %s", sv->g.error) : n;
    }
    const long n = p->n < max ? p->n : max;
    memcpy(ids, p->id, (size_t)n * sizeof *ids);
    return n;
}

long hem_solver_add_particles(HemSolver *sv, int species, const double *pos, const double *mom,
                              long count) {
    if (!has_particles(sv)) {
        return sv ? FAIL(sv, "the scene has no particles") : -1;
    }
    if (count < 0 || (count > 0 && (!pos || !mom))) {
        return FAIL(sv, "bad particle arrays");
    }
    if (species < 0 || species >= sv->setup.pic->nspecies) {
        return FAIL(sv, "no species %d", species);
    }
    HemPic *p = solver_pic(sv);
    long added = 0;
    for (long i = 0; i < count; ++i) {
        const double *x = &pos[3 * i], *u = &mom[3 * i];
        if (!isfinite(x[0]) || !isfinite(x[1]) || !isfinite(x[2]) || !isfinite(u[0]) ||
            !isfinite(u[1]) || !isfinite(u[2])) {
            continue; /* not finite: skipped, like a particle outside the domain */
        }
        added += (p ? hem_pic_add(p, species, &pos[3 * i], &mom[3 * i])
                    : hem_fdtd_gpu_pic_add(&sv->g, species, &pos[3 * i], &mom[3 * i])) == 0;
    }
    return added;
}

/* ------------------------------------------------------------------ S-parameters */

struct HemSParamResult {
    HemSParams sp;
};

HemSParamResult *hem_sparams_run(const HemScene *scene, const HemSolverOptions *opt,
                                 HemProgressFn progress, void *user, char *err, size_t err_size) {
    if (!scene) {
        set_err(err, err_size, "no scene");
        return NULL;
    }
    if (hem_scene_validate(scene, err, err_size) != 0) {
        return NULL;
    }
    HemSParamResult *r = (HemSParamResult *)calloc(1, sizeof *r);
    if (!r) {
        set_err(err, err_size, "out of memory");
        return NULL;
    }
    if (hem_sp_alloc(scene, &r->sp, err, err_size) != 0) {
        free(r);
        return NULL;
    }
    const int np = r->sp.nports;
    /* one GPU for all the per-port runs */
    HemGpu gpu;
    int have_gpu = 0;
    const HemBackend want = opt ? opt->backend : HEM_BACKEND_AUTO;
    if (want != HEM_BACKEND_CPU) {
        have_gpu = open_gpu(opt, &gpu) == 0;
        if (!have_gpu && want == HEM_BACKEND_GPU) {
            set_err(err, err_size, "no usable GPU");
            hem_sparams_destroy(r);
            return NULL;
        }
    }
    HemSolverOptions o;
    hem_solver_options_init(&o);
    if (opt) {
        o = *opt;
    }
    o.backend = have_gpu ? HEM_BACKEND_GPU : HEM_BACKEND_CPU;

    HemScene sc = *scene; /* shallow copy with a private port array */
    HemPort *ports = (HemPort *)malloc((size_t)np * sizeof(HemPort));
    float *v = NULL;
    int rc = ports ? 0 : -1;
    if (!ports) {
        set_err(err, err_size, "out of memory");
    } else {
        memcpy(ports, scene->ports, (size_t)np * sizeof(HemPort));
        sc.ports = ports;
    }
    for (int j = 0; j < np && rc == 0; ++j) {
        for (int p = 0; p < np; ++p) {
            ports[p].excite = p == j;
        }
        HemSolver *sv = solver_create(&sc, &o, have_gpu ? &gpu : NULL, err, err_size);
        if (!sv) {
            rc = -1;
            break;
        }
        const size_t n = (size_t)sv->setup.steps * (size_t)np;
        float *nv = (float *)realloc(v, n * sizeof(float));
        if (!nv) {
            set_err(err, err_size, "out of memory");
            rc = -1;
        } else {
            v = nv;
        }
        if (rc == 0 &&
            (hem_solver_run(sv, NULL, NULL) != 0 || hem_solver_read_port_voltages(sv, v, n) != 0)) {
            set_err(err, err_size, "port %d: %s", j + 1, sv->error);
            rc = -1;
        }
        if (rc == 0 && hem_sp_add_column(&r->sp, j, &ports[j].wave, &sv->setup, v) != 0) {
            set_err(err, err_size, "out of memory");
            rc = -1;
        }
        if (rc == 0) {
            HEM_INFO("sparams: port %d/%d done (%u steps)", j + 1, np, sv->setup.steps);
        }
        hem_solver_destroy(sv);
        if (rc == 0 && progress && progress(j + 1, np, user) != 0) {
            set_err(err, err_size, "cancelled");
            rc = -1;
        }
    }
    free(v);
    free(ports);
    if (have_gpu) {
        hem_gpu_destroy(&gpu);
    }
    if (rc != 0) {
        hem_sparams_destroy(r);
        return NULL;
    }
    return r;
}

void hem_sparams_destroy(HemSParamResult *r) {
    if (r) {
        hem_sp_free(&r->sp);
        free(r);
    }
}

int hem_sparams_port_count(const HemSParamResult *r) {
    return r->sp.nports;
}

int hem_sparams_freq_count(const HemSParamResult *r) {
    return r->sp.nfreq;
}

double hem_sparams_freq(const HemSParamResult *r, int freq_index) {
    return freq_index >= 0 && freq_index < r->sp.nfreq ? r->sp.freq[freq_index] : 0.0;
}

int hem_sparams_get(const HemSParamResult *r, int freq_index, int i, int j, double out[2]) {
    if (freq_index < 0 || freq_index >= r->sp.nfreq || i < 0 || j < 0 || i >= r->sp.nports ||
        j >= r->sp.nports) {
        return -1;
    }
    out[0] = r->sp.s[freq_index][i][j][0];
    out[1] = r->sp.s[freq_index][i][j][1];
    return 0;
}

double hem_sparams_port_impedance(const HemSParamResult *r, int port) {
    return port >= 0 && port < r->sp.nports ? r->sp.z0[port] : 0.0;
}

int hem_sparams_write_touchstone(const HemSParamResult *r, const char *path) {
    return hem_sp_write_touchstone(path, &r->sp);
}

int hem_sparams_write_csv(const HemSParamResult *r, const char *path) {
    return hem_sp_write_csv(path, &r->sp);
}

/* ------------------------------------------------------------------ GPU device */

int hem_device_query(const HemSolverOptions *opt, HemDeviceInfo *info, char *err, size_t err_size) {
    memset(info, 0, sizeof *info);
    HemGpu gpu;
    if (open_gpu(opt, &gpu) != 0) {
        set_err(err, err_size, "no usable GPU");
        return -1;
    }
    snprintf(info->name, sizeof info->name, "%s", gpu.adapter_name);
    snprintf(info->vendor, sizeof info->vendor, "%s", gpu.adapter_vendor);
    snprintf(info->driver, sizeof info->driver, "%s", gpu.adapter_driver);
    snprintf(info->backend, sizeof info->backend, "%s", hem_gpu_backend_name(gpu.backend_type));
    snprintf(info->adapter_type, sizeof info->adapter_type, "%s",
             hem_gpu_adapter_type_name(gpu.adapter_type));
    info->max_buffer_bytes = gpu.limits.maxBufferSize;
    info->max_storage_binding_bytes = gpu.limits.maxStorageBufferBindingSize;
    hem_gpu_destroy(&gpu);
    return 0;
}

int hem_device_selftest(const HemSolverOptions *opt, char *err, size_t err_size) {
    HemGpu gpu;
    if (open_gpu(opt, &gpu) != 0) {
        set_err(err, err_size, "no usable GPU");
        return -1;
    }
    const int rc = hem_gpu_selftest(&gpu, 1u << 20) == 0 ? 0 : -1;
    if (rc != 0) {
        set_err(err, err_size, "GPU self-test produced wrong results");
    }
    hem_gpu_destroy(&gpu);
    return rc;
}

/* ------------------------------------------------------------------ run state (solver_state.h) */

const char *hem_solver_state_backend(const HemSolver *sv) {
    return sv->multi ? "multi_gpu" : sv->backend == HEM_BACKEND_GPU ? "gpu" : "cpu";
}

int hem_solver_state_get(HemSolver *sv, HemState *st, char *err, size_t n) {
    if (!sv) {
        snprintf(err, n, "no solver");
        return -1;
    }
    if (sv->e2) {
        snprintf(err, n, "the run is averaging E^2; save it once that is done");
        return -1;
    }
    int rc;
    if (sv->multi) {
        rc = hem_fdtd_multi_state_get(sv->multi, st, "");
        if (rc != 0) {
            snprintf(err, n, "%s", sv->multi->error);
        }
    } else if (sv->backend == HEM_BACKEND_GPU) {
        rc = hem_fdtd_gpu_state_get(&sv->g, st, "");
        if (rc != 0) {
            snprintf(err, n, "%s", sv->g.error[0] ? sv->g.error : "GPU readback failed");
        }
    } else {
        rc = hem_fdtd_cpu_state_get(&sv->cpu, st, "");
        if (rc != 0) {
            snprintf(err, n, "out of memory saving the run's state");
        }
    }
    return rc;
}

int hem_solver_state_set(HemSolver *sv, const HemState *st, char *err, size_t n) {
    if (!sv) {
        snprintf(err, n, "no solver");
        return -1;
    }
    int rc;
    if (sv->multi) {
        rc = hem_fdtd_multi_state_set(sv->multi, st, "", err, n);
    } else if (sv->backend == HEM_BACKEND_GPU) {
        rc = hem_fdtd_gpu_state_set(&sv->g, st, "", err, n);
        if (rc == 0) {
            hem_gpu_wait_idle(sv->gpu_ptr);
        }
    } else {
        rc = hem_fdtd_cpu_state_set(&sv->cpu, st, "", err, n);
    }
    sv->dft_step = -1; /* cached reads belong to the old state */
    return rc;
}
