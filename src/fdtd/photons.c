#include "fdtd/photons.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "platform/pool.h"
#include "platform/thread.h"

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

/* ------------------------------------------------------------------ threads
 *
 * Large jobs are cut into fixed blocks of events; the pool's threads take the next block
 * until none is left. Every block's result depends only on its index, never on which thread
 * ran it or when, so the output is the same for any thread count. */

#define PHOTON_BLOCK    65536L     /* events per block */
#define PHOTON_THREADED (1L << 17) /* fewer events than this run on the caller's thread */

typedef struct Blocks {
    HemMutex lock;
    long next, count;
} Blocks;

static long next_block(Blocks *b) {
    hem_mutex_lock(&b->lock);
    const long i = b->next < b->count ? b->next++ : -1;
    hem_mutex_unlock(&b->lock);
    return i;
}

/* A pool for `n` events, or NULL to run on the caller's thread. */
static HemPool *pool_for(long n) {
    return n >= PHOTON_THREADED ? hem_pool_create(hem_threads_wanted()) : NULL;
}

/* ------------------------------------------------------------------ sampling */

/* splitmix64: small, fast and the same on every platform */
#define SPLITMIX_GAMMA 0x9E3779B97F4A7C15ull
static uint64_t next_u64(uint64_t *x) {
    uint64_t z = (*x += SPLITMIX_GAMMA);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

/* uniform in [0, 1) with 53 random bits */
static double next_unit(uint64_t *x) {
    return (double)(next_u64(x) >> 11) * (1.0 / 9007199254740992.0);
}

typedef struct Sampler {
    const double *cdf;   /* running sum of the weights */
    const size_t *guide; /* guide[j]: first cell whose cdf exceeds j total / g (g + 1 entries) */
    size_t cells, g;
    double total, to_guide; /* g / total */
    int nu;
    uint64_t state0;     /* generator state before event 0 */
    const double *place; /* NULL, or origin and cell size along u and v */
    double *out;
    Blocks blocks;
    long n;
} Sampler;

/* The first cell whose cumulative weight exceeds r (the last cell when none does): the
 * answer of a binary search over all cells, found in the few cells the guide table points to.
 * The guide only narrows the range; both ends are checked against r, and when either check
 * fails (rounding, a NaN) the whole range is searched, so the answer is always the same. */
static size_t find_cell(const Sampler *s, double r) {
    const double x = r * s->to_guide;
    const size_t j = x < (double)s->g ? (size_t)x : s->g - 1; /* NaN: the last bucket */
    size_t lo = s->guide[j], hi = s->guide[j + 1];
    if ((lo > 0 && !(s->cdf[lo - 1] <= r)) || (hi + 1 < s->cells && !(s->cdf[hi] > r))) {
        lo = 0;
        hi = s->cells - 1;
    }
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (s->cdf[mid] > r) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    return lo;
}

/* Events [k0, k1): event k uses draws 3 k + 1 to 3 k + 3 of the one splitmix64 sequence,
 * whose state after m draws is state0 + m gamma, so any block can start on its own. */
static void sample_range(const Sampler *s, long k0, long k1) {
    uint64_t state = s->state0 + (uint64_t)k0 * 3u * SPLITMIX_GAMMA;
    const double total = s->total;
    const size_t nu = (size_t)s->nu;
    double *out = s->out;
    for (long k = k0; k < k1; ++k) {
        const double r = next_unit(&state) * total;
        const size_t c = find_cell(s, r);
        const int iu = (int)(c % nu), iv = (int)(c / nu);
        out[2 * k] = (double)iu + next_unit(&state);
        out[2 * k + 1] = (double)iv + next_unit(&state);
    }
    if (s->place) {
        /* to metres here, while the block is in cache (the same expression as before) */
        const double ou = s->place[0], du = s->place[1], ov = s->place[2], dv = s->place[3];
        for (long k = k0; k < k1; ++k) {
            out[2 * k] = ou + out[2 * k] * du;
            out[2 * k + 1] = ov + out[2 * k + 1] * dv;
        }
    }
}

static void sample_part(void *ctx, int part, int parts) {
    (void)part;
    (void)parts;
    Sampler *s = (Sampler *)ctx;
    for (long b; (b = next_block(&s->blocks)) >= 0;) {
        const long k0 = b * PHOTON_BLOCK;
        sample_range(s, k0, k0 + PHOTON_BLOCK < s->n ? k0 + PHOTON_BLOCK : s->n);
    }
}

int hem_photon_sample(const double *flux, int nu, int nv, long n, uint32_t seed, double *out) {
    return hem_photon_sample_at(flux, nu, nv, n, seed, NULL, out);
}

int hem_photon_sample_at(const double *flux, int nu, int nv, long n, uint32_t seed,
                         const double place[4], double *out) {
    const size_t cells = (size_t)nu * (size_t)nv;
    if (nu < 1 || nv < 1 || n < 0) {
        return -1;
    }
    const size_t g = cells; /* about one cell per guide bucket */
    double *cdf = (double *)malloc(cells * sizeof(double));
    size_t *guide = (size_t *)malloc((g + 1) * sizeof(size_t));
    if (!cdf || !guide) {
        free(cdf);
        free(guide);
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
        free(guide);
        return -1;
    }
    const double step = total / (double)g;
    size_t i = 0;
    for (size_t j = 0; j < g; ++j) {
        const double t = (double)j * step;
        while (i + 1 < cells && !(cdf[i] > t)) {
            ++i;
        }
        guide[j] = i;
    }
    guide[g] = cells - 1;
    Sampler s = {.cdf = cdf,
                 .guide = guide,
                 .cells = cells,
                 .g = g,
                 .total = total,
                 .to_guide = (double)g / total,
                 .nu = nu,
                 .state0 = 0x6A09E667F3BCC909ull ^ (((uint64_t)seed << 32) | seed),
                 .place = place,
                 .out = out,
                 .n = n};
    HemPool *pool = pool_for(n);
    if (pool) {
        hem_mutex_init(&s.blocks.lock);
        s.blocks.count = (n + PHOTON_BLOCK - 1) / PHOTON_BLOCK;
        hem_pool_run(pool, sample_part, &s);
        hem_pool_destroy(pool);
        hem_mutex_destroy(&s.blocks.lock);
    } else {
        sample_range(&s, 0, n);
    }
    free(cdf);
    free(guide);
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

typedef struct Histogram {
    const double *hits;
    long n;
    int nu, bins;
    long *count; /* bins per part */
} Histogram;

/* Part `part` counts its share of the events in its own row of counts. */
static void histogram_part(void *ctx, int part, int parts) {
    Histogram *h = (Histogram *)ctx;
    const long k0 = (long)((double)h->n * part / parts),
               k1 = (long)((double)h->n * (part + 1) / parts);
    long *count = h->count + (size_t)part * (size_t)h->bins;
    const int nu = h->nu, bins = h->bins;
    for (long k = k0; k < k1; ++k) {
        int b = (int)floor(h->hits[2 * k] / nu * bins);
        b = b < 0 ? 0 : (b >= bins ? bins - 1 : b);
        ++count[b];
    }
}

void hem_photon_histogram(const double *hits, long n, int nu, int bins, double *out) {
    /* counts are whole numbers, so adding the parts' counts in any order gives the same
     * doubles as counting one by one */
    HemPool *pool = pool_for(n);
    const int parts = hem_pool_size(pool);
    Histogram h = {.hits = hits, .n = n, .nu = nu, .bins = bins};
    h.count = bins > 0 ? (long *)calloc((size_t)parts * (size_t)bins, sizeof(long)) : NULL;
    if (h.count) {
        hem_pool_run(pool, histogram_part, &h);
    }
    hem_pool_destroy(pool);
    for (int b = 0; b < bins; ++b) {
        out[b] = 0.0;
    }
    if (!h.count) { /* out of memory: count here, one by one */
        for (long k = 0; k < n; ++k) {
            int b = (int)floor(hits[2 * k] / nu * bins);
            b = b < 0 ? 0 : (b >= bins ? bins - 1 : b);
            out[b] += 1.0;
        }
        return;
    }
    for (int p = 0; p < parts; ++p) {
        for (int b = 0; b < bins; ++b) {
            out[b] += (double)h.count[(size_t)p * (size_t)bins + (size_t)b];
        }
    }
    free(h.count);
}

/* ------------------------------------------------------------------ CSV */

/* a line, "%ld,%.9g,%.9g\n": at most 19 + 1 + 16 + 1 + 16 + 1 bytes, and the NUL */
#define CSV_LINE_MAX     64
#define CSV_BLOCK        4096L /* lines formatted per block */
#define CSV_ROUND_BLOCKS 64    /* blocks formatted, then written in order, per round */

typedef struct CsvRound {
    const double *hits;
    long first, n; /* the round's first event; events in all */
    char *buf;     /* CSV_ROUND_BLOCKS blocks of CSV_BLOCK * CSV_LINE_MAX bytes */
    size_t len[CSV_ROUND_BLOCKS];
    Blocks blocks;
} CsvRound;

/* Exact powers of ten (10^22 is the largest a double holds exactly). */
static const double k_p10[23] = {1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,
                                 1e8,  1e9,  1e10, 1e11, 1e12, 1e13, 1e14, 1e15,
                                 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};

static int put_uint(char *p, unsigned long long v) {
    char t[24];
    int n = 0;
    do {
        t[n++] = (char)('0' + (int)(v % 10u));
        v /= 10u;
    } while (v);
    for (int i = 0; i < n; ++i) {
        p[i] = t[n - 1 - i];
    }
    return n;
}

int hem_photon_format_g9(double x, char *out) {
    /* The common case is done here: a finite, non-zero x whose 9 significant digits come from
     * one multiplication or division by an exact power of ten, so the scaled value carries
     * a single rounding (relative error <= 2^-53, under 1.2e-7 absolute below 1e9). Whenever
     * that error could change the rounding to 9 digits (the scaled value within 1e-6 of a
     * half) and everywhere else (zero, infinities, NaN, tiny or huge exponents), the C
     * library's snprintf does it. Either way the text is what "%.9g" gives. */
    const double a = fabs(x);
    if (!(a >= 1e-14 && a < 1e30)) {
        return snprintf(out, 32, "%.9g", x);
    }
    int e = (int)floor(log10(a)); /* decimal exponent, corrected below */
    double sc = 0.0;
    for (int tries = 0; tries < 3; ++tries) {
        const int k = 8 - e;
        if (k < -22 || k > 22) {
            return snprintf(out, 32, "%.9g", x);
        }
        sc = k >= 0 ? a * k_p10[k] : a / k_p10[-k];
        if (sc < 1e8) {
            --e;
        } else if (sc >= 1e9) {
            ++e;
        } else {
            break;
        }
    }
    if (!(sc >= 1e8 && sc < 1e9)) {
        return snprintf(out, 32, "%.9g", x);
    }
    const double fl = floor(sc), frac = sc - fl;
    if (fabs(frac - 0.5) < 1e-6) {
        return snprintf(out, 32, "%.9g", x); /* too close to a half to round here */
    }
    unsigned long m = (unsigned long)fl + (frac > 0.5 ? 1u : 0u);
    if (m >= 1000000000ul) { /* rounded up to the next power of ten */
        m = 100000000ul;
        ++e;
    }
    char dig[9];
    for (int i = 8; i >= 0; --i) {
        dig[i] = (char)('0' + (int)(m % 10u));
        m /= 10u;
    }
    int nd = 9; /* significant digits left after dropping trailing zeros */
    while (nd > 1 && dig[nd - 1] == '0') {
        --nd;
    }
    char *p = out;
    if (x < 0.0) {
        *p++ = '-';
    }
    if (e < -4 || e >= 9) { /* d.ddde+XX */
        *p++ = dig[0];
        if (nd > 1) {
            *p++ = '.';
            for (int i = 1; i < nd; ++i) {
                *p++ = dig[i];
            }
        }
        *p++ = 'e';
        *p++ = e < 0 ? '-' : '+';
        const int ae = e < 0 ? -e : e;
        if (ae < 10) {
            *p++ = '0';
        }
        p += put_uint(p, (unsigned long long)ae);
    } else if (e >= 0) { /* e + 1 digits before the point */
        for (int i = 0; i <= e; ++i) {
            *p++ = dig[i];
        }
        if (nd > e + 1) {
            *p++ = '.';
            for (int i = e + 1; i < nd; ++i) {
                *p++ = dig[i];
            }
        }
    } else { /* 0.000ddd */
        *p++ = '0';
        *p++ = '.';
        for (int i = 0; i < -e - 1; ++i) {
            *p++ = '0';
        }
        for (int i = 0; i < nd; ++i) {
            *p++ = dig[i];
        }
    }
    *p = '\0';
    return (int)(p - out);
}

/* Lines of block b of the round, exactly as fprintf("%ld,%.9g,%.9g\n") writes them. */
static void csv_block(CsvRound *r, long b) {
    const long k0 = r->first + b * CSV_BLOCK;
    const long k1 = k0 + CSV_BLOCK < r->n ? k0 + CSV_BLOCK : r->n;
    char *p = r->buf + (size_t)b * CSV_BLOCK * CSV_LINE_MAX, *start = p;
    for (long k = k0; k < k1; ++k) {
        p += put_uint(p, (unsigned long long)k);
        *p++ = ',';
        p += hem_photon_format_g9(r->hits[2 * k], p);
        *p++ = ',';
        p += hem_photon_format_g9(r->hits[2 * k + 1], p);
        *p++ = '\n';
    }
    r->len[b] = (size_t)(p - start);
}

static void csv_part(void *ctx, int part, int parts) {
    (void)part;
    (void)parts;
    CsvRound *r = (CsvRound *)ctx;
    for (long b; (b = next_block(&r->blocks)) >= 0;) {
        csv_block(r, b);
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
    /* the lines are formatted a round of blocks at a time into memory (on several threads for
     * many events) and written in order, rather than one fprintf per line. (Writing one round
     * while the next is formatted was measured and was not faster; see docs/numerics.md.) */
    CsvRound r = {.hits = hits_m, .n = n};
    r.buf = n > 0 ? (char *)malloc((size_t)CSV_ROUND_BLOCKS * CSV_BLOCK * CSV_LINE_MAX) : NULL;
    int bad = n > 0 && !r.buf;
    HemPool *pool = bad ? NULL : pool_for(n);
    if (pool) {
        hem_mutex_init(&r.blocks.lock);
    }
    for (r.first = 0; !bad && r.first < n; r.first += CSV_ROUND_BLOCKS * CSV_BLOCK) {
        const long left = n - r.first;
        const long blocks = (left + CSV_BLOCK - 1) / CSV_BLOCK;
        const long nb = blocks < CSV_ROUND_BLOCKS ? blocks : CSV_ROUND_BLOCKS;
        if (pool) {
            r.blocks.next = 0;
            r.blocks.count = nb;
            hem_pool_run(pool, csv_part, &r);
        } else {
            for (long b = 0; b < nb; ++b) {
                csv_block(&r, b);
            }
        }
        for (long b = 0; b < nb && !bad; ++b) {
            const char *p = r.buf + (size_t)b * CSV_BLOCK * CSV_LINE_MAX;
            bad = fwrite(p, 1, r.len[b], f) != r.len[b];
        }
    }
    if (pool) {
        hem_pool_destroy(pool);
        hem_mutex_destroy(&r.blocks.lock);
    }
    free(r.buf);
    bad |= ferror(f);
    return (fclose(f) != 0 || bad) ? -1 : 0;
}
