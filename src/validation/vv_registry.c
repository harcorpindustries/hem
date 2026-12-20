/*
 * The V&V report's registry: the standards it follows (with the edition and why), the cases
 * (defined under tests/validation/cases/) and the recording helpers the cases use.
 */
#include "validation/vv.h"

#include "hem/hem.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ standards */

/* Editions checked against the publishers' catalogues in December 2026 (docs/validation.md
 * records the search). Each entry says why that edition. */
static const VvStandard k_standards[] = {
    {"IEEE 1597.1", "IEEE Std 1597.1-2022",
     "Standard for Validation of Computational Electromagnetics Computer Modeling and "
     "Simulations",
     "IEEE (EMC Society)",
     "Active edition (approved 2022, published 2023); supersedes 1597.1-2008. No revision "
     "project open. Defines Feature Selective Validation (FSV)."},
    {"IEEE 1597.2", "IEEE Std 1597.2-2010",
     "Recommended Practice for Validation of Computational Electromagnetics Computer Modeling "
     "and Simulations",
     "IEEE (EMC Society)",
     "Inactive-reserved since 2021 with no successor; still the published source of canonical "
     "EM problems (antennas, RCS, signal integrity, EMC), used here as a catalogue."},
    {"IEC/IEEE 62704-1", "IEC/IEEE 62704-1:2026 (Ed. 2.0)",
     "Determining the peak spatial-average SAR in the human body from wireless communication "
     "devices, 30 MHz to 6 GHz / 100 kHz to 10 GHz - Part 1: General requirements for using the "
     "FDTD method",
     "IEC / IEEE (ICES TC34)",
     "Edition 2.0 published October 2026, replacing the 2017 edition; its code-verification "
     "tests (propagation in lossless and lossy media, absorbing boundaries, dispersion, a dipole) "
     "are applied where they fit."},
    {"ASME V&V 20", "ASME V&V 20-2009 (R2021)",
     "Standard for Verification and Validation in Computational Fluid Dynamics and Heat "
     "Transfer",
     "ASME",
     "Current, reaffirmed 2021; with ASME VVUQ 20.1-2024 (multivariate metric) as supplement. "
     "Code verification by order of accuracy, solution verification by the GCI, validation "
     "by E and u_val."},
    {"Celik 2008", "Celik, Ghia, Roache, Freitas, J. Fluids Eng. 130(7) 078001 (2008)",
     "Procedure for Estimation and Reporting of Uncertainty Due to Discretization in CFD "
     "Applications",
     "ASME Journal of Fluids Engineering",
     "The journal's required discretisation-uncertainty procedure (three grids, observed "
     "order, extrapolated value, GCI with Roache's factor of safety 1.25)."},
    {"JCGM 100", "JCGM 100:2008 (GUM)",
     "Evaluation of measurement data - Guide to the expression of uncertainty in measurement",
     "JCGM (BIPM)",
     "The current GUM (BIPM, checked December 2026). Standard uncertainty, Type A and Type B "
     "evaluation, combined standard uncertainty and expanded uncertainty U = k u_c, used for "
     "every u in E and u_val."},
    {"NIST TN 1297", "NIST Technical Note 1297, 1994 Edition",
     "Guidelines for Evaluating and Expressing the Uncertainty of NIST Measurement Results", "NIST",
     "NIST's statement of the GUM, current (supersedes the 1993 edition). Its reporting "
     "convention is followed: the expanded uncertainty with coverage factor k = 2, the "
     "components and how each was evaluated."},
    {"IAPWS-IF97", "IAPWS R7-97(2012)",
     "Revised Release on the IAPWS Industrial Formulation 1997 for the Thermodynamic "
     "Properties of Water and Steam",
     "IAPWS",
     "Latest revision of the release (2012, editorial); its verification tables are the "
     "reference. Supplementary releases SR2-01(2014), SR3-03(2014), SR4-04(2014), SR5-05(2016) "
     "cover backward equations HEM does not use yet."},
    {"IAPWS sublimation", "IAPWS R14-08(2011)",
     "Revised Release on the Pressure along the Melting and Sublimation Curves of Ordinary "
     "Water Substance",
     "IAPWS", "Latest revision; its check value is the reference for ice saturation."},
    {"ASHRAE Fundamentals", "ASHRAE Handbook - Fundamentals (2025), Ch. 1", "Psychrometrics",
     "ASHRAE",
     "Latest edition; its moist-air formulation rests on Hyland and Wexler (1983), which HEM "
     "implements from the primary papers."},
    {"Peng-Robinson 1976", "Peng and Robinson, Ind. Eng. Chem. Fundam. 15(1) 59-64 (1976)",
     "A New Two-Constant Equation of State", "ACS",
     "No standard governs the equation; the original paper fixes it (critical compressibility "
     "0.3074) and thermodynamic identities check consistency."},
    {"ISO 3382-1", "ISO 3382-1:2009",
     "Acoustics - Measurement of room acoustic parameters - Part 1: Performance spaces", "ISO",
     "Current edition; a revision is at DIS stage (enquiry from November 2026), to be followed "
     "when published."},
    {"ISO 3382-2", "ISO 3382-2:2008 (confirmed 2022)",
     "Acoustics - Measurement of room acoustic parameters - Part 2: Reverberation time in "
     "ordinary rooms",
     "ISO", "Current edition, confirmed 2022."},
    {"IEC 61260-1", "IEC 61260-1:2014",
     "Electroacoustics - Octave-band and fractional-octave-band filters - Part 1: "
     "Specifications",
     "IEC",
     "Current edition (identical to ANSI/ASA S1.11-2014 Part 1); base-ten band "
     "frequencies, class 1 acceptance limits."},
    {"ISO 354", "ISO 354:2003",
     "Acoustics - Measurement of sound absorption in a reverberation "
     "room",
     "ISO", "Current edition; Sabine's formula as used there."},
    {"IEEE 1012", "IEEE Std 1012-2024",
     "Standard for System, Software, and Hardware Verification and Validation", "IEEE",
     "Active edition (approved 2024, published 2025), superseding 1012-2016; used for the "
     "process traceability table."},
};

int vv_standard_count(void) {
    return (int)(sizeof k_standards / sizeof k_standards[0]);
}

const VvStandard *vv_standard_at(int i) {
    return i >= 0 && i < vv_standard_count() ? &k_standards[i] : NULL;
}

const VvStandard *vv_standard_find(const char *key) {
    for (int i = 0; key && i < vv_standard_count(); ++i) {
        if (strcmp(k_standards[i].key, key) == 0) {
            return &k_standards[i];
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ cases */

extern const VvCase vv_cases_em[];
extern const int vv_cases_em_count;
extern const VvCase vv_cases_thermo[];
extern const int vv_cases_thermo_count;
extern const VvCase vv_cases_acoustics[];
extern const int vv_cases_acoustics_count;
extern const VvCase vv_cases_heat[];
extern const int vv_cases_heat_count;
extern const VvCase vv_cases_fluid[];
extern const int vv_cases_fluid_count;

typedef struct CaseGroup {
    const VvCase *cases;
    const int *count;
} CaseGroup;

static const CaseGroup k_groups[] = {
    {vv_cases_em, &vv_cases_em_count},
    {vv_cases_thermo, &vv_cases_thermo_count},
    {vv_cases_heat, &vv_cases_heat_count},
    {vv_cases_fluid, &vv_cases_fluid_count},
    {vv_cases_acoustics, &vv_cases_acoustics_count},
};

int vv_case_count(void) {
    int n = 0;
    for (size_t g = 0; g < sizeof k_groups / sizeof k_groups[0]; ++g) {
        n += *k_groups[g].count;
    }
    return n;
}

const VvCase *vv_case_at(int i) {
    if (i < 0) {
        return NULL;
    }
    for (size_t g = 0; g < sizeof k_groups / sizeof k_groups[0]; ++g) {
        if (i < *k_groups[g].count) {
            return &k_groups[g].cases[i];
        }
        i -= *k_groups[g].count;
    }
    return NULL;
}

const VvCase *vv_case_find(const char *id) {
    for (int i = 0; id && i < vv_case_count(); ++i) {
        if (strcmp(vv_case_at(i)->id, id) == 0) {
            return vv_case_at(i);
        }
    }
    return NULL;
}

int vv_case_match(const VvCase *c, const char *pattern) {
    if (!pattern || !pattern[0] || strcmp(pattern, "all") == 0) {
        return 1;
    }
    const size_t n = strlen(pattern);
    if (pattern[n - 1] == '*') {
        return strncmp(c->id, pattern, n - 1) == 0;
    }
    if (pattern[n - 1] == '.') {
        return strncmp(c->id, pattern, n) == 0;
    }
    return strcmp(c->id, pattern) == 0;
}

/* ------------------------------------------------------------------ recording */

static void copy_text(char *dst, size_t size, const char *src) {
    snprintf(dst, size, "%s", src ? src : "");
}

VvCheck *vv_check(VvResult *r, const char *quantity, const char *unit, double computed,
                  double reference, VvErrKind kind, double tol, const char *tol_source) {
    if (r->n_checks >= VV_MAX_CHECKS) {
        return NULL;
    }
    VvCheck *c = &r->checks[r->n_checks++];
    memset(c, 0, sizeof *c);
    copy_text(c->quantity, sizeof c->quantity, quantity);
    copy_text(c->unit, sizeof c->unit, unit);
    copy_text(c->tol_source, sizeof c->tol_source, tol_source);
    c->computed = computed;
    c->reference = reference;
    c->kind = kind;
    c->tol = tol;
    c->tol_lo = NAN;
    switch (kind) {
    case VV_ERR_REL:
        c->error = reference != 0.0 ? fabs(computed - reference) / fabs(reference)
                                    : fabs(computed - reference);
        c->pass = c->error <= tol;
        break;
    case VV_ERR_ABS:
        c->error = fabs(computed - reference);
        c->pass = c->error <= tol;
        break;
    case VV_ERR_DB:
        c->error =
            computed > 0.0 && reference > 0.0 ? fabs(20.0 * log10(computed / reference)) : INFINITY;
        c->pass = c->error <= tol;
        break;
    case VV_ERR_UPPER:
        c->error = computed;
        c->pass = computed <= tol;
        break;
    case VV_ERR_LOWER:
        c->error = computed;
        c->pass = computed >= tol;
        break;
    case VV_ERR_RANGE:
        c->error = computed;
        c->pass = 0;
        break;
    }
    c->pass = c->pass && isfinite(c->error);
    return c;
}

VvCheck *vv_check_range(VvResult *r, const char *quantity, const char *unit, double computed,
                        double nominal, double lo, double hi, const char *tol_source) {
    VvCheck *c = vv_check(r, quantity, unit, computed, nominal, VV_ERR_RANGE, hi, tol_source);
    if (c) {
        c->tol_lo = lo;
        c->pass = isfinite(computed) && computed >= lo && computed <= hi;
    }
    return c;
}

static double *dup_array(const double *v, int n) {
    double *d = (double *)malloc((size_t)n * sizeof(double));
    if (d && v) {
        memcpy(d, v, (size_t)n * sizeof(double));
    } else if (d) {
        for (int i = 0; i < n; ++i) {
            d[i] = i;
        }
    }
    return d;
}

VvSeries *vv_series(VvResult *r, const char *name, const char *x_label, const char *y_label,
                    const double *x, const double *computed, const double *reference, int n,
                    int fsv) {
    if (r->n_series >= VV_MAX_SERIES || n <= 0 || !computed) {
        return NULL;
    }
    VvSeries *s = &r->series[r->n_series];
    memset(s, 0, sizeof *s);
    s->x = dup_array(x, n);
    s->computed = dup_array(computed, n);
    s->reference = reference ? dup_array(reference, n) : NULL;
    if (!s->x || !s->computed || (reference && !s->reference)) {
        free(s->x);
        free(s->computed);
        free(s->reference);
        memset(s, 0, sizeof *s);
        return NULL;
    }
    ++r->n_series;
    copy_text(s->name, sizeof s->name, name);
    copy_text(s->x_label, sizeof s->x_label, x_label);
    copy_text(s->y_label, sizeof s->y_label, y_label);
    s->n = n;
    s->fsv = fsv && reference;
    if (s->fsv) {
        vv_fsv(s->computed, s->reference, n, &s->fsv_result);
    }
    return s;
}

VvStudy *vv_study(VvResult *r, const char *quantity, const char *unit, const double *h,
                  const double *phi, int n, double exact, double formal_order, double min_order,
                  const char *order_source) {
    if (r->n_studies >= VV_MAX_STUDIES || n < 2 || n > VV_MAX_GRIDS) {
        return NULL;
    }
    VvStudy *s = &r->studies[r->n_studies++];
    memset(s, 0, sizeof *s);
    copy_text(s->quantity, sizeof s->quantity, quantity);
    copy_text(s->unit, sizeof s->unit, unit);
    copy_text(s->order_source, sizeof s->order_source, order_source);
    copy_text(s->h_label, sizeof s->h_label, "cell (m)");
    s->h_scale = 1.0;
    s->n = n;
    for (int i = 0; i < n; ++i) {
        s->h[i] = h[i];
        s->phi[i] = phi[i];
    }
    s->exact = exact;
    s->formal_order = formal_order;
    s->min_order = min_order;
    vv_gci(s->h, s->phi, n, exact, &s->gci);
    s->pass = 1;
    if (min_order > 0.0) {
        /* code verification: the order from the errors against the exact value when there is
         * one, else the observed order of the solutions */
        const double p = isfinite(exact) ? s->gci.p_exact : s->gci.p;
        s->pass = isfinite(p) && p >= min_order;
    }
    return s;
}

VvValidation *vv_validation(VvResult *r, const char *quantity, const char *unit, double S, double D,
                            double u_num, double u_input, double u_D, const char *u_num_source) {
    if (r->n_vals >= VV_MAX_VALS) {
        return NULL;
    }
    VvValidation *v = &r->vals[r->n_vals++];
    memset(v, 0, sizeof *v);
    copy_text(v->quantity, sizeof v->quantity, quantity);
    copy_text(v->unit, sizeof v->unit, unit);
    copy_text(v->u_num_source, sizeof v->u_num_source, u_num_source);
    v->S = S;
    v->D = D;
    v->E = S - D;
    v->u_num = u_num;
    v->u_input = u_input;
    v->u_D = u_D;
    v->u_val = sqrt(u_num * u_num + u_input * u_input + u_D * u_D);
    v->k = VV_COVERAGE_K;
    v->U_val = v->k * v->u_val;
    return v;
}

void vv_note(VvResult *r, const char *fmt, ...) {
    const size_t used = strlen(r->notes);
    if (used + 2 >= sizeof r->notes) {
        return;
    }
    if (used) {
        r->notes[used] = ' ';
        r->notes[used + 1] = '\0';
    }
    const size_t at = strlen(r->notes);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->notes + at, sizeof r->notes - at, fmt, ap);
    va_end(ap);
}

int vv_error(VvResult *r, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->message, sizeof r->message, fmt, ap);
    va_end(ap);
    r->status = VV_ERROR;
    return -1;
}

void vv_progress(const VvContext *ctx, const char *fmt, ...) {
    if (!ctx || !ctx->progress) {
        return;
    }
    char text[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    ctx->progress(ctx->user, text);
}

/* ------------------------------------------------------------------ running */

void vv_result_free(VvResult *r) {
    for (int i = 0; i < r->n_series; ++i) {
        free(r->series[i].x);
        free(r->series[i].computed);
        free(r->series[i].reference);
    }
    r->n_series = 0;
}

int vv_run_case(const VvCase *c, const VvContext *ctx, VvResult *r) {
    memset(r, 0, sizeof *r);
    snprintf(r->device, sizeof r->device, "%s", ctx->use_gpu && c->gpu ? "gpu" : "cpu");
    if (ctx->use_gpu && !c->gpu) {
        r->status = VV_SKIPPED;
        snprintf(r->message, sizeof r->message, "no GPU path (run without --gpu)");
        return 0;
    }
    if (ctx->level == VV_QUICK && !c->quick) {
        r->status = VV_SKIPPED;
        snprintf(r->message, sizeof r->message, "full level only");
        return 0;
    }
    const double t0 = hem_clock_seconds();
    const int rc = c->run(ctx, r);
    r->elapsed = hem_clock_seconds() - t0;
    if (rc != 0 || r->status == VV_ERROR) {
        r->status = VV_ERROR;
        if (!r->message[0]) {
            snprintf(r->message, sizeof r->message, "the case could not run");
        }
        return 0;
    }
    int fail = 0;
    for (int i = 0; i < r->n_checks; ++i) {
        fail += !r->checks[i].pass;
    }
    for (int i = 0; i < r->n_studies; ++i) {
        fail += !r->studies[i].pass;
    }
    r->status = fail ? VV_FAIL : VV_PASS;
    if (!r->message[0]) {
        snprintf(r->message, sizeof r->message, "%d checks, %d studies, %d failed", r->n_checks,
                 r->n_studies, fail);
    }
    return 0;
}
