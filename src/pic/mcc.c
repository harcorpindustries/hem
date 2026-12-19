/*
 * Monte Carlo collisions with a background gas (mcc.h): cross-section tables, the null-collision
 * frequency, the collision kinematics and the LXCat text reader.
 */
#include "pic/mcc.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define E_CHARGE 1.602176634e-19 /* C (exact, SI 2019) */
#define K_B      1.380649e-23    /* J/K (exact, SI 2019) */
#define TWO_PI   6.283185307179586476925286766559

double mcc_sigma(const MccProcess *p, double e) {
    if (p->n == 0 || !(e >= p->e[0]) || e < p->threshold) {
        return 0.0;
    }
    if (e >= p->e[p->n - 1]) {
        return p->sigma[p->n - 1];
    }
    int lo = 0, hi = p->n - 1;
    while (hi - lo > 1) {
        const int mid = (lo + hi) / 2;
        if (p->e[mid] <= e) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    const double t = (e - p->e[lo]) / (p->e[hi] - p->e[lo]);
    return p->sigma[lo] + t * (p->sigma[hi] - p->sigma[lo]);
}

static double speed_of(double e_ev, double m) {
    return sqrt(2.0 * e_ev * E_CHARGE / m);
}

static double total_sigma(const MccSpecies *s, double e) {
    double t = 0.0;
    for (int k = 0; k < s->nproc; ++k) {
        t += mcc_sigma(&s->proc[k], e);
    }
    return t;
}

double mcc_prepare(MccSpecies *s, const MccGas *g) {
    /* sigma is piecewise linear, so sigma(E) v(E) is largest at a table point (or where a
     * segment's product peaks: checked on a fine subdivision of each segment) */
    double best = 0.0;
    for (int k = 0; k < s->nproc; ++k) {
        const MccProcess *p = &s->proc[k];
        for (int i = 0; i < p->n; ++i) {
            const double e0 = p->e[i], e1 = i + 1 < p->n ? p->e[i + 1] : p->e[i];
            for (int j = 0; j <= 16; ++j) {
                const double e = e0 + (e1 - e0) * j / 16.0;
                if (e > 0.0) {
                    const double nu = total_sigma(s, e) * speed_of(e, s->mass);
                    best = nu > best ? nu : best;
                }
            }
        }
    }
    s->nu_max = g->density * best;
    return s->nu_max;
}

double mcc_probability(const MccSpecies *s, double dt) {
    return 1.0 - exp(-s->nu_max * dt);
}

/* u turned by chi (cos chi = c) and phi about its own direction (unit vectors). */
static void scatter(const double u[3], double c, double phi, double out[3]) {
    const double s = sqrt(fmax(0.0, 1.0 - c * c));
    /* e1 perpendicular to u, e2 = u x e1 */
    double a[3] = {0.0, 0.0, 0.0};
    a[fabs(u[0]) < 0.6 ? 0 : (fabs(u[1]) < 0.6 ? 1 : 2)] = 1.0;
    double e1[3] = {u[1] * a[2] - u[2] * a[1], u[2] * a[0] - u[0] * a[2],
                    u[0] * a[1] - u[1] * a[0]};
    const double n1 = sqrt(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]);
    for (int k = 0; k < 3; ++k) {
        e1[k] /= n1;
    }
    const double e2[3] = {u[1] * e1[2] - u[2] * e1[1], u[2] * e1[0] - u[0] * e1[2],
                          u[0] * e1[1] - u[1] * e1[0]};
    for (int k = 0; k < 3; ++k) {
        out[k] = c * u[k] + s * (cos(phi) * e1[k] + sin(phi) * e2[k]);
    }
}

static void isotropic(double rc, double rp, double out[3]) {
    const double c = 1.0 - 2.0 * rc, s = sqrt(fmax(0.0, 1.0 - c * c)), p = TWO_PI * rp;
    out[0] = s * cos(p);
    out[1] = s * sin(p);
    out[2] = c;
}

/* A gas atom's velocity from the Maxwellian (Box-Muller on r[0..3]). */
static void gas_velocity(const MccGas *g, const float *r, double out[3]) {
    const double sd = sqrt(K_B * g->temperature / g->mass);
    const double r1 = sqrt(-2.0 * log(1.0 - (double)r[0])),
                 r2 = sqrt(-2.0 * log(1.0 - (double)r[2]));
    out[0] = sd * r1 * cos(TWO_PI * r[1]);
    out[1] = sd * r1 * sin(TWO_PI * r[1]);
    out[2] = sd * r2 * cos(TWO_PI * r[3]);
}

static double ke(double m, const double v[3]) {
    return 0.5 * m * (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

void mcc_collide(const MccSpecies *s, const MccGas *g, double dt, const double v[3],
                 const float r[12], MccResult *o) {
    memset(o, 0, sizeof *o);
    memcpy(o->v, v, sizeof o->v);
    o->process = -1;
    if (s->nproc == 0 || s->nu_max <= 0.0 || !((double)r[0] < mcc_probability(s, dt))) {
        return;
    }
    const int ion = s->proc[0].kind == MCC_ISOTROPIC || s->proc[0].kind == MCC_CHARGE_EXCHANGE;
    double vg[3] = {0.0, 0.0, 0.0};
    if (ion) {
        gas_velocity(g, r + 7, vg);
    }
    const double rel[3] = {v[0] - vg[0], v[1] - vg[1], v[2] - vg[2]};
    const double gs = sqrt(rel[0] * rel[0] + rel[1] * rel[1] + rel[2] * rel[2]);
    if (gs <= 0.0) {
        return;
    }
    const double e = 0.5 * s->mass * gs * gs / E_CHARGE;
    /* which process: cumulative shares of nu_max */
    const double pick = (double)r[1] * s->nu_max;
    double acc = 0.0;
    int k = -1;
    for (int i = 0; i < s->nproc; ++i) {
        acc += g->density * mcc_sigma(&s->proc[i], e) * gs;
        if (pick < acc) {
            k = i;
            break;
        }
    }
    if (k < 0) {
        return; /* a null collision */
    }
    const MccProcess *p = &s->proc[k];
    const double before = ke(s->mass, v);
    const double u[3] = {rel[0] / gs, rel[1] / gs, rel[2] / gs};
    const double c = 1.0 - 2.0 * (double)r[2], phi = TWO_PI * (double)r[3];
    double d[3];
    o->process = k;
    switch (p->kind) {
    case MCC_ELASTIC: {
        const double e2 = e * (1.0 - 2.0 * s->mass / g->mass * (1.0 - c));
        scatter(u, c, phi, d);
        const double sp = speed_of(e2, s->mass);
        for (int a = 0; a < 3; ++a) {
            o->v[a] = sp * d[a];
        }
        break;
    }
    case MCC_EXCITATION:
    case MCC_IONISATION: {
        double rest = e - p->threshold;
        rest = rest > 0.0 ? rest : 0.0;
        double e1 = rest;
        if (p->kind == MCC_IONISATION) {
            e1 = (double)r[4] * rest;
            const double e2 = rest - e1;
            double dn[3];
            isotropic(r[5], r[6], dn);
            const double sp2 = speed_of(e2, s->mass);
            for (int a = 0; a < 3; ++a) {
                o->v_new[a] = sp2 * dn[a];
            }
            gas_velocity(g, r + 7, o->v_ion);
            o->made_pair = 1;
        }
        scatter(u, c, phi, d);
        const double sp = speed_of(e1, s->mass);
        for (int a = 0; a < 3; ++a) {
            o->v[a] = sp * d[a];
        }
        break;
    }
    case MCC_ISOTROPIC: {
        const double mt = s->mass + g->mass;
        double dn[3];
        isotropic(r[2], r[3], dn);
        for (int a = 0; a < 3; ++a) {
            const double vcm = (s->mass * v[a] + g->mass * vg[a]) / mt;
            o->v[a] = vcm + g->mass / mt * gs * dn[a];
        }
        break;
    }
    case MCC_CHARGE_EXCHANGE:
        memcpy(o->v, vg, sizeof o->v);
        break;
    }
    o->lost = before - ke(s->mass, o->v) - (o->made_pair ? ke(s->mass, o->v_new) : 0.0);
}

/* ------------------------------------------------------------------ LXCat reader */

static int perr(char *err, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err, n, fmt, ap);
    va_end(ap);
    return -1;
}

/* The next line of text into buf (without the end of line); NULL at the end. */
static const char *next_line(const char *p, char *buf, size_t n) {
    if (!p || !*p) {
        return NULL;
    }
    size_t i = 0;
    while (*p && *p != '\n') {
        if (i + 1 < n && *p != '\r') {
            buf[i++] = *p;
        }
        ++p;
    }
    buf[i] = '\0';
    return *p ? p + 1 : p;
}

static void trim(char *s) {
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) {
        s[--n] = '\0';
    }
    size_t i = 0;
    while (s[i] && isspace((unsigned char)s[i])) {
        ++i;
    }
    memmove(s, s + i, n - i + 1);
}

/* Numbers at the start of s, separated by spaces or tabs: how many were read (at most n). */
static int numbers(const char *s, double *out, int n) {
    int k = 0;
    const char *p = s;
    while (k < n) {
        char *end = NULL;
        const double v = strtod(p, &end);
        if (end == p) {
            break;
        }
        out[k++] = v;
        p = end;
    }
    return k;
}

static int is_dashes(const char *s) {
    return strncmp(s, "-----", 5) == 0;
}

int mcc_parse_lxcat(const char *text, const char *target, MccSpecies *s, char *err, size_t n) {
    static const struct {
        const char *word;
        MccKind kind;
    } k_words[] = {{"ELASTIC", MCC_ELASTIC},
                   {"EFFECTIVE", MCC_ELASTIC},
                   {"EXCITATION", MCC_EXCITATION},
                   {"IONIZATION", MCC_IONISATION}};
    char line[512];
    const char *p = text;
    int lineno = 0, found = 0;
    while ((p = next_line(p, line, sizeof line)) != NULL) {
        ++lineno;
        trim(line);
        int w = -1;
        for (int i = 0; i < 4; ++i) {
            if (strcmp(line, k_words[i].word) == 0) {
                w = i;
            }
        }
        if (strcmp(line, "ATTACHMENT") == 0) {
            return perr(err, n, "line %d: ATTACHMENT cross-sections are not supported yet", lineno);
        }
        if (w < 0) {
            continue;
        }
        char tgt[256], par[256];
        p = next_line(p, tgt, sizeof tgt);
        p = p ? next_line(p, par, sizeof par) : NULL;
        lineno += 2;
        if (!p) {
            return perr(err, n, "line %d: a %s block ends early", lineno, k_words[w].word);
        }
        trim(tgt);
        /* the target is the first word ("Ar", "Ar -> Ar*(11.5eV)") */
        char first[64];
        if (sscanf(tgt, "%63s", first) != 1) {
            first[0] = '\0';
        }
        const int want = !target || strcmp(first, target) == 0;
        double param = 0.0;
        if (numbers(par, &param, 1) != 1) {
            return perr(err, n, "line %d: no number on the parameter line of a %s block", lineno,
                        k_words[w].word);
        }
        /* comments up to the first dashes, then the table up to the second */
        while ((p = next_line(p, line, sizeof line)) != NULL && (++lineno, !is_dashes(line))) {
        }
        if (!p) {
            return perr(err, n, "a %s block has no table", k_words[w].word);
        }
        MccProcess pr;
        memset(&pr, 0, sizeof pr);
        pr.kind = k_words[w].kind;
        pr.threshold = pr.kind == MCC_ELASTIC ? 0.0 : param;
        while ((p = next_line(p, line, sizeof line)) != NULL) {
            ++lineno;
            trim(line);
            if (is_dashes(line)) {
                break;
            }
            double row[2] = {0.0, 0.0};
            const int got = numbers(line, row, 2);
            const double e = row[0], sg = row[1];
            if (got != 2 || !isfinite(e) || !isfinite(sg) || sg < 0.0 || e < 0.0 ||
                (pr.n > 0 && !(e > pr.e[pr.n - 1]))) {
                return perr(err, n,
                            "line %d: a table row is not 'energy cross-section' with "
                            "increasing energies and non-negative values",
                            lineno);
            }
            if (pr.n == MCC_MAX_POINTS) {
                return perr(err, n, "line %d: more than %d points in a table", lineno,
                            MCC_MAX_POINTS);
            }
            pr.e[pr.n] = e;
            pr.sigma[pr.n] = sg;
            ++pr.n;
        }
        if (!p && !is_dashes(line)) {
            return perr(err, n, "a %s table is not closed by dashes", k_words[w].word);
        }
        if (!want) {
            continue;
        }
        if (pr.n < 2) {
            return perr(err, n, "line %d: a table needs two points or more", lineno);
        }
        if (s->nproc == MCC_MAX_PROCESSES) {
            return perr(err, n, "more than %d processes", MCC_MAX_PROCESSES);
        }
        s->proc[s->nproc++] = pr;
        ++found;
    }
    if (found == 0) {
        return perr(err, n, "no cross-sections%s%s", target ? " for " : "", target ? target : "");
    }
    return 0;
}
