#include "world/transfer.h"

#include <math.h>

HemSamples hem_samples(const HemGridSpec *grid, HemFieldLocation loc, int comp) {
    HemSamples s;
    for (int a = 0; a < 3; ++a) {
        double off = 0.5;
        if (loc == HEM_LOC_NODE) {
            off = 0.0;
        } else if (loc == HEM_LOC_EDGE) {
            off = a == comp ? 0.5 : 0.0;
        } else if (loc == HEM_LOC_FACE) {
            off = a == comp ? 0.0 : 0.5;
        }
        s.origin[a] = grid->origin[a];
        s.cell[a] = grid->cell[a];
        s.off[a] = off;
        s.count[a] = (size_t)grid->n[a] + (off == 0.0 ? 1u : 0u);
    }
    return s;
}

size_t hem_samples_total(const HemSamples *s) {
    return s->count[0] * s->count[1] * s->count[2];
}

int hem_location_components(HemFieldLocation loc, int requested) {
    if (loc == HEM_LOC_EDGE || loc == HEM_LOC_FACE) {
        return 3;
    }
    return requested;
}

static double sample_pos(const HemSamples *s, int a, size_t i) {
    return s->origin[a] + ((double)i + s->off[a]) * s->cell[a];
}

/* Interpolation index and weight along one axis; 0 when outside the samples. */
static int locate(const HemSamples *s, int a, double x, size_t *i0, double *w) {
    const double f = (x - s->origin[a]) / s->cell[a] - s->off[a];
    const double last = (double)(s->count[a] - 1);
    const double eps = 1e-5; /* as the GPU kernel: samples this close to the edge count */
    if (!(f >= -eps && f <= last + eps)) {
        return 0;
    }
    double fl = floor(f);
    if (fl < 0.0) {
        fl = 0.0;
    }
    if (fl > last - 1.0) {
        fl = last >= 1.0 ? last - 1.0 : 0.0;
    }
    *i0 = (size_t)fl;
    *w = s->count[a] > 1 ? f - fl : 0.0;
    if (*w < 0.0) {
        *w = 0.0;
    } else if (*w > 1.0) {
        *w = 1.0;
    }
    return 1;
}

static double at(const HemSamples *s, const float *v, size_t i, size_t j, size_t k) {
    if (i >= s->count[0]) {
        i = s->count[0] - 1;
    }
    if (j >= s->count[1]) {
        j = s->count[1] - 1;
    }
    if (k >= s->count[2]) {
        k = s->count[2] - 1;
    }
    return v[i + s->count[0] * (j + s->count[1] * k)];
}

static void trilinear(const HemSamples *src, const float *in, const HemSamples *dst, float *out,
                      double fill) {
    size_t q = 0;
    for (size_t k = 0; k < dst->count[2]; ++k) {
        size_t k0 = 0;
        double wk = 0.0;
        const int okk = locate(src, 2, sample_pos(dst, 2, k), &k0, &wk);
        for (size_t j = 0; j < dst->count[1]; ++j) {
            size_t j0 = 0;
            double wj = 0.0;
            const int okj = locate(src, 1, sample_pos(dst, 1, j), &j0, &wj);
            for (size_t i = 0; i < dst->count[0]; ++i, ++q) {
                size_t i0 = 0;
                double wi = 0.0;
                if (!okk || !okj || !locate(src, 0, sample_pos(dst, 0, i), &i0, &wi)) {
                    out[q] = (float)fill;
                    continue;
                }
                double v = 0.0;
                for (int c = 0; c < 8; ++c) {
                    const int di = c & 1, dj = (c >> 1) & 1, dk = (c >> 2) & 1;
                    const double w =
                        (di ? wi : 1.0 - wi) * (dj ? wj : 1.0 - wj) * (dk ? wk : 1.0 - wk);
                    if (w != 0.0) {
                        v += w * at(src, in, i0 + (size_t)di, j0 + (size_t)dj, k0 + (size_t)dk);
                    }
                }
                out[q] = (float)v;
            }
        }
    }
}

/* Source cells overlapping [lo, hi) along axis a, and the overlap length with each. */
static void overlap_range(const HemSamples *s, int a, double lo, double hi, size_t *first,
                          size_t *last_excl) {
    const double f0 = (lo - s->origin[a]) / s->cell[a];
    const double f1 = (hi - s->origin[a]) / s->cell[a];
    double a0 = floor(f0), a1 = ceil(f1);
    if (a0 < 0.0) {
        a0 = 0.0;
    }
    if (a1 > (double)s->count[a]) {
        a1 = (double)s->count[a];
    }
    if (a1 < a0) {
        a1 = a0;
    }
    *first = (size_t)a0;
    *last_excl = (size_t)a1;
}

static double overlap_len(const HemSamples *s, int a, size_t i, double lo, double hi) {
    const double c0 = s->origin[a] + (double)i * s->cell[a];
    const double c1 = c0 + s->cell[a];
    const double l = fmin(hi, c1) - fmax(lo, c0);
    return l > 0.0 ? l : 0.0;
}

static void conservative(const HemSamples *src, const float *in, const HemSamples *dst, float *out,
                         double fill) {
    size_t q = 0;
    const double vd = dst->cell[0] * dst->cell[1] * dst->cell[2];
    for (size_t k = 0; k < dst->count[2]; ++k) {
        const double z0 = dst->origin[2] + (double)k * dst->cell[2], z1 = z0 + dst->cell[2];
        size_t ka, kb;
        overlap_range(src, 2, z0, z1, &ka, &kb);
        for (size_t j = 0; j < dst->count[1]; ++j) {
            const double y0 = dst->origin[1] + (double)j * dst->cell[1], y1 = y0 + dst->cell[1];
            size_t ja, jb;
            overlap_range(src, 1, y0, y1, &ja, &jb);
            for (size_t i = 0; i < dst->count[0]; ++i, ++q) {
                const double x0 = dst->origin[0] + (double)i * dst->cell[0];
                const double x1 = x0 + dst->cell[0];
                size_t ia, ib;
                overlap_range(src, 0, x0, x1, &ia, &ib);
                double sum = 0.0, covered = 0.0;
                for (size_t kk = ka; kk < kb; ++kk) {
                    const double lz = overlap_len(src, 2, kk, z0, z1);
                    for (size_t jj = ja; jj < jb; ++jj) {
                        const double lzy = lz * overlap_len(src, 1, jj, y0, y1);
                        for (size_t ii = ia; ii < ib; ++ii) {
                            const double vol = lzy * overlap_len(src, 0, ii, x0, x1);
                            sum += vol * in[ii + src->count[0] * (jj + src->count[1] * kk)];
                            covered += vol;
                        }
                    }
                }
                const double uncovered = vd - covered > 0.0 ? vd - covered : 0.0;
                out[q] = (float)((sum + uncovered * fill) / vd);
            }
        }
    }
}

int hem_transfer(const HemSamples *src, const float *in, const HemSamples *dst, float *out,
                 HemTransferMode mode, double fill) {
    if (mode == HEM_TRANSFER_CONSERVATIVE) {
        for (int a = 0; a < 3; ++a) {
            if (src->off[a] != 0.5 || dst->off[a] != 0.5) {
                return -1; /* densities live in cells */
            }
        }
        conservative(src, in, dst, out, fill);
        return 0;
    }
    trilinear(src, in, dst, out, fill);
    return 0;
}

void hem_transfer_map(const HemSamples *src, const HemSamples *dst, HemTransferMode mode,
                      double first[3], double step[3]) {
    for (int a = 0; a < 3; ++a) {
        step[a] = dst->cell[a] / src->cell[a];
        if (mode == HEM_TRANSFER_CONSERVATIVE) {
            first[a] = (dst->origin[a] - src->origin[a]) / src->cell[a];
        } else {
            first[a] =
                (dst->origin[a] + dst->off[a] * dst->cell[a] - src->origin[a]) / src->cell[a] -
                src->off[a];
        }
    }
}

double hem_cell_integral(const HemSamples *s, const float *v) {
    const double vol = s->cell[0] * s->cell[1] * s->cell[2];
    double sum = 0.0;
    const size_t n = hem_samples_total(s);
    for (size_t q = 0; q < n; ++q) {
        sum += v[q];
    }
    return sum * vol;
}
