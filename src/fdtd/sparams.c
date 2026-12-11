#include "fdtd/sparams.h"

#include "hem/hem.h"

#include "fdtd/fdtd.h"
#include "fdtd/fdtd_gpu.h"
#include "gpu/gpu_context.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SP_PI 3.14159265358979323846

static void set_err(char *err, size_t n, const char *fmt, ...) {
    if (!err || !n) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
}

void hem_sp_free(HemSParams *sp) {
    free(sp->freq);
    free(sp->s);
    memset(sp, 0, sizeof *sp);
}

/* DFT of a uniformly sampled series with sample times (n + t_off) dt, scaled by dt. */
static void dft_at(const float *x, size_t stride, size_t off, uint32_t count, double dt,
                   double t_off, double f, double *re, double *im) {
    const double w = 2.0 * SP_PI * f;
    double r = 0.0, i = 0.0;
    for (uint32_t n = 0; n < count; ++n) {
        const double t = ((double)n + t_off) * dt;
        const double v = x[(size_t)n * stride + off];
        r += v * cos(w * t);
        i -= v * sin(w * t);
    }
    *re = r * dt;
    *im = i * dt;
}

int hem_sp_alloc(const HemScene *scene, HemSParams *out, char *err, size_t err_size) {
    memset(out, 0, sizeof *out);
    const int np = scene->n_ports;
    const int nf = scene->sparams.nfreq > 0 ? scene->sparams.nfreq : 0;
    if (np < 1 || nf < 1) {
        set_err(err, err_size, "sparams: scene needs ports and an 'sparams' sweep");
        return -1;
    }
    if (np > HEM_MAX_PORTS) {
        set_err(err, err_size, "sparams: at most %d ports", HEM_MAX_PORTS);
        return -1;
    }
    out->nports = np;
    out->nfreq = nf;
    out->freq = (double *)calloc((size_t)nf, sizeof(double));
    out->s = calloc((size_t)nf, sizeof *out->s);
    if (!out->freq || !out->s) {
        hem_sp_free(out);
        set_err(err, err_size, "out of memory");
        return -1;
    }
    for (int f = 0; f < nf; ++f) {
        out->freq[f] =
            nf == 1 ? scene->sparams.f_start
                    : scene->sparams.f_start + (scene->sparams.f_stop - scene->sparams.f_start) *
                                                   (double)f / (double)(nf - 1);
    }
    for (int p = 0; p < np; ++p) {
        out->z0[p] = scene->ports[p].impedance;
        snprintf(out->name[p], HEM_NAME_MAX, "%s", scene->ports[p].name);
    }
    return 0;
}

int hem_sp_add_column(HemSParams *out, int j, const HemWaveform *src_wave, const HemFdtdSetup *g,
                      const float *port_v) {
    const int np = out->nports;
    /* source spectrum: Vs at (n + 1/2) dt */
    float *vs = (float *)malloc((size_t)g->steps * sizeof(float));
    if (!vs) {
        return -1;
    }
    for (uint32_t n = 0; n < g->steps; ++n) {
        vs[n] = (float)hem_waveform_eval(src_wave, ((double)n + 0.5) * g->dt);
    }
    for (int fi = 0; fi < out->nfreq; ++fi) {
        double sr, si;
        dft_at(vs, 1, 0, g->steps, g->dt, 0.5, out->freq[fi], &sr, &si);
        const double den = sr * sr + si * si;
        for (int i = 0; i < np; ++i) {
            double vr, vi;
            dft_at(port_v, (size_t)np, (size_t)i, g->steps, g->dt, 1.0, out->freq[fi], &vr, &vi);
            const double br = 2.0 * vr - (i == j ? sr : 0.0);
            const double bi = 2.0 * vi - (i == j ? si : 0.0);
            const double k = sqrt(out->z0[j] / out->z0[i]);
            out->s[fi][i][j][0] = den > 0.0 ? k * (br * sr + bi * si) / den : 0.0;
            out->s[fi][i][j][1] = den > 0.0 ? k * (bi * sr - br * si) / den : 0.0;
        }
    }
    free(vs);
    return 0;
}

int hem_sp_compute(const HemScene *scene, int use_gpu, HemSParams *out, char *err,
                   size_t err_size) {
    if (hem_sp_alloc(scene, out, err, err_size) != 0) {
        return -1;
    }
    const int np = out->nports;
    HemGpu gpu;
    memset(&gpu, 0, sizeof gpu);
    if (use_gpu) {
        HemGpuOptions opt;
        hem_gpu_options_from_env(&opt);
        if (hem_gpu_create_instance(&gpu, &opt) != 0 ||
            hem_gpu_create_device(&gpu, &opt, NULL) != 0) {
            hem_gpu_destroy(&gpu);
            hem_sp_free(out);
            set_err(err, err_size, "sparams: no GPU");
            return -1;
        }
    }

    /* shallow copy of the scene with a private port array (excite flags change per run) */
    HemScene sc = *scene;
    HemPort *ports = (HemPort *)malloc((size_t)np * sizeof(HemPort));
    if (!ports) {
        if (use_gpu) {
            hem_gpu_destroy(&gpu);
        }
        hem_sp_free(out);
        set_err(err, err_size, "out of memory");
        return -1;
    }
    memcpy(ports, scene->ports, (size_t)np * sizeof(HemPort));
    sc.ports = ports;

    int rc = 0;
    for (int j = 0; j < np && rc == 0; ++j) {
        for (int p = 0; p < np; ++p) {
            ports[p].excite = p == j;
        }
        HemFdtdSetup g;
        if (hem_fdtd_setup_build(&sc, &g, err, err_size) != 0) {
            rc = -1;
            break;
        }
        float *v = (float *)calloc((size_t)g.steps * (size_t)np, sizeof(float));
        if (!v) {
            hem_fdtd_setup_free(&g);
            set_err(err, err_size, "out of memory");
            rc = -1;
            break;
        }
        if (use_gpu) {
            HemFdtdGpu sv;
            if (hem_fdtd_gpu_init(&sv, &gpu, &g) != 0) {
                rc = -1;
            } else {
                hem_fdtd_gpu_run(&sv, g.steps);
                rc = hem_fdtd_gpu_read_ports(&sv, v) == 0 ? 0 : -1;
                hem_fdtd_gpu_destroy(&sv);
            }
        } else {
            HemFdtdCpu cpu;
            if (hem_fdtd_cpu_init(&cpu, &g) != 0) {
                rc = -1;
            } else {
                hem_fdtd_cpu_run(&cpu, g.steps);
                memcpy(v, cpu.port_v, (size_t)g.steps * (size_t)np * sizeof(float));
                hem_fdtd_cpu_free(&cpu);
            }
        }
        if (rc != 0) {
            set_err(err, err_size, "sparams: solver run failed for port %d", j + 1);
        } else {
            HEM_INFO("sparams: port %d/%d done (%u steps)", j + 1, np, g.steps);
            if (hem_sp_add_column(out, j, &ports[j].wave, &g, v) != 0) {
                set_err(err, err_size, "out of memory");
                rc = -1;
            }
        }
        free(v);
        hem_fdtd_setup_free(&g);
    }
    free(ports);
    if (use_gpu) {
        hem_gpu_destroy(&gpu);
    }
    if (rc != 0) {
        hem_sp_free(out);
    }
    return rc;
}

/* Port names go into comment lines: control characters (a line break) become spaces. */
static void comment_text(FILE *f, const char *s) {
    for (; *s; ++s) {
        const unsigned char ch = (unsigned char)*s;
        fputc(ch < 0x20 || ch == 0x7f ? ' ' : (int)ch, f);
    }
}

/* Index of the k-th written frequency: ascending order (a descending sweep is walked
 * backwards). */
static int ts_index(const HemSParams *sp, int down, int k) {
    return down ? sp->nfreq - 1 - k : k;
}

int hem_sp_write_touchstone(const char *path, const HemSParams *sp) {
    const int n = sp->nports;
    if (n < 1 || n > HEM_MAX_PORTS || sp->nfreq < 1) {
        return -1;
    }
    /* Touchstone 2 needs strictly increasing frequencies: a descending sweep is written
     * backwards and only the first of repeated points is kept (a sweep with start == stop). */
    const int down = sp->nfreq > 1 && sp->freq[sp->nfreq - 1] < sp->freq[0];
    int count = 0;
    double last = 0.0;
    for (int k = 0; k < sp->nfreq; ++k) {
        const double fr = sp->freq[ts_index(sp, down, k)];
        if (count == 0 || fr > last) {
            ++count;
            last = fr;
        }
    }
    int same_z0 = 1;
    for (int p = 1; p < n; ++p) {
        if (fabs(sp->z0[p] - sp->z0[0]) > 1e-9 * fabs(sp->z0[0])) {
            same_z0 = 0;
        }
    }
    FILE *f = fopen(path, "w");
    if (!f) {
        return -1;
    }
    fprintf(f, "! HEM %s S-parameters (%d ports)\n", hem_version_string(), n);
    for (int p = 0; p < n; ++p) {
        fprintf(f, "! port %d: ", p + 1);
        comment_text(f, sp->name[p]);
        fputc('\n', f);
    }
    /* Touchstone version 2 keywords (IBIS Open Forum, Touchstone 2.0 syntax, also read by
     * Touchstone 2.1 tools); [Reference] carries per-port impedances when they differ */
    fprintf(f, "[Version] 2.0\n");
    fprintf(f, "# Hz S RI R %.9g\n", sp->z0[0]);
    fprintf(f, "[Number of Ports] %d\n", n);
    if (n == 2) {
        fprintf(f, "[Two-Port Data Order] 21_12\n"); /* S11 S21 S12 S22, as in version 1 */
    }
    fprintf(f, "[Number of Frequencies] %d\n", count);
    if (!same_z0) {
        fprintf(f, "[Reference]");
        for (int p = 0; p < n; ++p) {
            fprintf(f, " %.9g", sp->z0[p]);
        }
        fputc('\n', f);
    }
    fprintf(f, "[Network Data]\n");
    int written = 0;
    for (int k = 0; k < sp->nfreq; ++k) {
        const int fi = ts_index(sp, down, k);
        if (written > 0 && !(sp->freq[fi] > last)) {
            continue;
        }
        ++written;
        last = sp->freq[fi];
        fprintf(f, "%.9e", sp->freq[fi]);
        if (n == 2) {
            const int order[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
            for (int m = 0; m < 4; ++m) {
                fprintf(f, " %.9e %.9e", sp->s[fi][order[m][0]][order[m][1]][0],
                        sp->s[fi][order[m][0]][order[m][1]][1]);
            }
            fputc('\n', f);
        } else {
            /* one matrix row per line group, at most 4 pairs per line: the version 1 layout,
             * which version 2 readers also take */
            for (int i = 0; i < n; ++i) {
                for (int j = 0; j < n; ++j) {
                    if (j % 4 == 0 && (i > 0 || j > 0)) {
                        fprintf(f, "\n               ");
                    }
                    fprintf(f, " %.9e %.9e", sp->s[fi][i][j][0], sp->s[fi][i][j][1]);
                }
            }
            fputc('\n', f);
        }
    }
    fprintf(f, "[End]\n");
    int rc = ferror(f) ? -1 : 0;
    if (fclose(f) != 0) {
        rc = -1;
    }
    return rc;
}

int hem_sp_write_csv(const char *path, const HemSParams *sp) {
    FILE *f = fopen(path, "w");
    if (!f) {
        return -1;
    }
    fprintf(f, "freq_hz");
    for (int i = 0; i < sp->nports; ++i) {
        for (int j = 0; j < sp->nports; ++j) {
            fprintf(f, ",S%d%d_mag,S%d%d_db,S%d%d_deg", i + 1, j + 1, i + 1, j + 1, i + 1, j + 1);
        }
    }
    fprintf(f, "\n");
    for (int fi = 0; fi < sp->nfreq; ++fi) {
        fprintf(f, "%.9e", sp->freq[fi]);
        for (int i = 0; i < sp->nports; ++i) {
            for (int j = 0; j < sp->nports; ++j) {
                const double re = sp->s[fi][i][j][0], im = sp->s[fi][i][j][1];
                const double mag = sqrt(re * re + im * im);
                fprintf(f, ",%.6e,%.3f,%.3f", mag, 20.0 * log10(mag + 1e-300),
                        atan2(im, re) * 180.0 / SP_PI);
            }
        }
        fprintf(f, "\n");
    }
    return fclose(f) == 0 ? 0 : -1;
}
