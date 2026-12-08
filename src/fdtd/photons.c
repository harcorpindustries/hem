#include "fdtd/photons.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

void hem_photon_flux(const HemFdtdSetup *s, const float *dft, uint32_t mi, double *out) {
    const HemFdtdMonitor *m = &s->mon[mi];
    const size_t cells = (size_t)m->w * m->h;
    const float *b = dft + m->offset; /* frequency 0 */
    const double dt = s->dt;
    const double sgn = m->axis == 1 ? -1.0 : 1.0;
    /* slot k, part p (0 re, 1 im) at plane cell (u, v), dt applied */
#define AT(k, p, u, v) ((double)b[(size_t)(2 * (k) + (p)) * cells + (u) + (size_t)m->w * (v)] * dt)
    for (uint32_t v = 0; v + 1 < m->h; ++v) {
        for (uint32_t u = 0; u + 1 < m->w; ++u) {
            double eu[2], ev[2], hu[2], hv[2];
            for (int p = 0; p < 2; ++p) {
                /* E_u is staggered along u: average the two along v onto the centre */
                eu[p] = 0.5 * (AT(0, p, u, v) + AT(0, p, u, v + 1));
                /* E_v is staggered along v: average the two along u */
                ev[p] = 0.5 * (AT(1, p, u, v) + AT(1, p, u + 1, v));
                /* H_u is staggered along v: average along u and over the two planes */
                hu[p] = 0.25 *
                        (AT(2, p, u, v) + AT(2, p, u + 1, v) + AT(4, p, u, v) + AT(4, p, u + 1, v));
                /* H_v is staggered along u: average along v and over the two planes */
                hv[p] = 0.25 *
                        (AT(3, p, u, v) + AT(3, p, u, v + 1) + AT(5, p, u, v) + AT(5, p, u, v + 1));
            }
            /* Re(a b*) = a_re b_re + a_im b_im */
            const double flux =
                2.0 * ((eu[0] * hv[0] + eu[1] * hv[1]) - (ev[0] * hu[0] + ev[1] * hu[1]));
            out[u + (size_t)(m->w - 1) * v] = sgn * flux;
        }
    }
#undef AT
}

/* splitmix64: small, fast and the same on every platform */
static uint64_t next_u64(uint64_t *x) {
    uint64_t z = (*x += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

/* uniform in [0, 1) with 53 random bits */
static double next_unit(uint64_t *x) {
    return (double)(next_u64(x) >> 11) * (1.0 / 9007199254740992.0);
}

int hem_photon_sample(const double *flux, int nu, int nv, long n, uint32_t seed, double *out) {
    const size_t cells = (size_t)nu * (size_t)nv;
    if (nu < 1 || nv < 1 || n < 0) {
        return -1;
    }
    double *cdf = (double *)malloc(cells * sizeof(double));
    if (!cdf) {
        return -1;
    }
    double total = 0.0;
    for (size_t i = 0; i < cells; ++i) {
        const double w = fabs(flux[i]);
        total += isfinite(w) ? w : 0.0;
        cdf[i] = total;
    }
    if (!(total > 0.0)) {
        free(cdf);
        return -1;
    }
    uint64_t state = 0x6A09E667F3BCC909ull ^ (((uint64_t)seed << 32) | seed);
    for (long k = 0; k < n; ++k) {
        const double r = next_unit(&state) * total;
        /* first cell whose cumulative weight exceeds r */
        size_t lo = 0, hi = cells - 1;
        while (lo < hi) {
            const size_t mid = lo + (hi - lo) / 2;
            if (cdf[mid] > r) {
                hi = mid;
            } else {
                lo = mid + 1;
            }
        }
        const int iu = (int)(lo % (size_t)nu), iv = (int)(lo / (size_t)nu);
        out[2 * k] = (double)iu + next_unit(&state);
        out[2 * k + 1] = (double)iv + next_unit(&state);
    }
    free(cdf);
    return 0;
}

void hem_photon_expected(const double *flux, int nu, int nv, int bins, long n, double *out) {
    double total = 0.0;
    for (int b = 0; b < bins; ++b) {
        out[b] = 0.0;
    }
    for (int iu = 0; iu < nu; ++iu) {
        double col = 0.0;
        for (int iv = 0; iv < nv; ++iv) {
            const double w = fabs(flux[iu + (size_t)nu * iv]);
            col += isfinite(w) ? w : 0.0;
        }
        total += col;
        /* cell [iu, iu + 1) spread over the bins it overlaps, bin b = [b, b + 1) nu / bins */
        const double x0 = (double)iu * bins / nu, x1 = (double)(iu + 1) * bins / nu;
        for (int b = (int)floor(x0); b < bins && (double)b < x1; ++b) {
            const double lo = fmax(x0, (double)b), hi = fmin(x1, (double)b + 1.0);
            if (hi > lo) {
                out[b] += col * (hi - lo) / (x1 - x0);
            }
        }
    }
    for (int b = 0; b < bins; ++b) {
        out[b] = total > 0.0 ? out[b] / total * (double)n : 0.0;
    }
}

void hem_photon_histogram(const double *hits, long n, int nu, int bins, double *out) {
    for (int b = 0; b < bins; ++b) {
        out[b] = 0.0;
    }
    for (long k = 0; k < n; ++k) {
        int b = (int)floor(hits[2 * k] / nu * bins);
        b = b < 0 ? 0 : (b >= bins ? bins - 1 : b);
        out[b] += 1.0;
    }
}

int hem_photon_write_csv(const char *path, const char *name, int axis, double frequency,
                         double energy_per_hz, const double *hits_m, long n) {
    FILE *f = fopen(path, "w");
    if (!f) {
        return -1;
    }
    static const char *const k_axis[3] = {"x", "y", "z"};
    const int ua = axis == 0 ? 1 : 0, va = axis == 2 ? 1 : 2;
    const double photon_j = HEM_PLANCK * frequency;
    fprintf(f, "# photon detector %s, normal %s, frequency %.9g Hz\n", name, k_axis[axis % 3],
            frequency);
    fprintf(f, "# energy through the detector %.6e J/Hz, photon energy %.6e J, %.6e photons/Hz\n",
            energy_per_hz, photon_j, photon_j > 0.0 ? energy_per_hz / photon_j : 0.0);
    fprintf(f, "index,%s_m,%s_m\n", k_axis[ua], k_axis[va]);
    for (long k = 0; k < n; ++k) {
        fprintf(f, "%ld,%.9g,%.9g\n", k, hits_m[2 * k], hits_m[2 * k + 1]);
    }
    const int bad = ferror(f);
    return (fclose(f) != 0 || bad) ? -1 : 0;
}
