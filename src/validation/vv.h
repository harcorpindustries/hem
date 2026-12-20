/*
 * Verification and validation (V&V) report: the case registry, the comparison metrics and the
 * report writer (docs/validation.md).
 *
 * A case runs one canonical problem (an exact solution, published tables or a published
 * benchmark) and records, for the report:
 *   - checks: a computed value against a reference with an error, a tolerance and where that
 *     tolerance comes from (pass or fail);
 *   - series: computed and reference curves, compared by Feature Selective Validation (FSV,
 *     IEEE Std 1597.1) when the case asks for it;
 *   - studies: a quantity on three or more grids, for the observed order of accuracy (code
 *     verification against an exact solution) and Roache's grid convergence index (solution
 *     verification, the procedure of Celik et al. 2008);
 *   - validation comparisons: E = S - D and u_val in the sense of ASME V&V 20.
 *
 * The ctest programs stay the authoritative pass/fail; a case adds evidence and never replaces a
 * check. Each case names the ctest it mirrors.
 */
#ifndef HEM_VV_H
#define HEM_VV_H

#include <stddef.h>

#define VV_MAX_CHECKS  64
#define VV_MAX_SERIES  16
#define VV_MAX_STUDIES 6
#define VV_MAX_GRIDS   5
#define VV_MAX_VALS    6

/* FSV confidence categories: Excellent, Very good, Good, Fair, Poor, Very poor */
#define VV_FSV_CATS 6

typedef enum VvLevel {
    VV_QUICK = 0, /* small grids, seconds: pull-request CI and the app's quick run */
    VV_FULL = 1   /* every grid of the convergence studies: the nightly report */
} VvLevel;

typedef enum VvStatus { VV_PASS = 0, VV_FAIL = 1, VV_ERROR = 2, VV_SKIPPED = 3 } VvStatus;

/* How a check's error is formed from its computed value c and reference r. */
typedef enum VvErrKind {
    VV_ERR_REL = 0, /* |c - r| / |r| <= tol */
    VV_ERR_ABS,     /* |c - r| <= tol */
    VV_ERR_DB,      /* |20 log10(c / r)| <= tol (amplitudes; dB) */
    VV_ERR_UPPER,   /* c <= tol (a limit, e.g. a reflection in dB); r unused */
    VV_ERR_LOWER,   /* c >= tol; r unused */
    VV_ERR_RANGE    /* tol_lo <= c <= tol (acceptance limits); r is the nominal value */
} VvErrKind;

typedef struct VvCheck {
    char quantity[112];
    char unit[24];
    double computed, reference;
    double error; /* by kind (the computed value itself for the limit kinds) */
    double tol, tol_lo;
    VvErrKind kind;
    int pass;
    char tol_source[160]; /* where the tolerance comes from */
} VvCheck;

/* Feature Selective Validation of two curves (IEEE Std 1597.1; Duffy et al. 2006). */
typedef struct VvFsv {
    int ok;
    double adm, fdm, gdm;        /* means over the points (mADM, mFDM, mGDM) */
    double hist[3][VV_FSV_CATS]; /* ADMc, FDMc, GDMc: fraction of points per category */
    int grade[3], spread[3];     /* ADM, FDM, GDM: 1..6 */
    int breakpoint;              /* the low/high split in the transform (index) */
} VvFsv;

typedef struct VvSeries {
    char name[112];
    char x_label[48], y_label[48];
    int n;
    double *x, *computed, *reference; /* malloc'd, owned by the result */
    int fsv;                          /* 1: compare by FSV (the report shows the histogram) */
    int log_x;
    VvFsv fsv_result;
} VvSeries;

/* Grid convergence: Celik et al. (2008), J. Fluids Eng. 130, 078001, with Roache's factor of
 * safety 1.25 for three grids. */
typedef struct VvGci {
    int ok;
    int convergence;     /* 1 monotonic, -1 oscillatory, 0 divergent or not resolved */
    double r21, r32;     /* refinement ratios */
    double p;            /* observed (apparent) order */
    double phi_ext;      /* extrapolated value */
    double ea21, ea32;   /* approximate relative errors */
    double eext21;       /* extrapolated relative error */
    double gci21, gci32; /* fine- and medium-grid convergence index (relative) */
    double asymptotic;   /* gci32 / (r21^p gci21): about 1 in the asymptotic range */
    double p_exact;      /* observed order from the errors against the exact value (NAN: none) */
} VvGci;

typedef struct VvStudy {
    char quantity[112];
    char unit[24];
    int n;                    /* grids, finest first */
    double h[VV_MAX_GRIDS];   /* representative cell size (or time step) */
    double phi[VV_MAX_GRIDS]; /* the quantity on each grid */
    double exact;             /* NAN when no exact value is known */
    double formal_order;      /* the scheme's design order (0: not stated) */
    double min_order;         /* acceptance: observed order >= min_order (0: not checked) */
    char order_source[160];   /* where min_order comes from */
    char h_label[32];         /* "cell (mm)", "dt (s)" */
    double h_scale;           /* h is multiplied by this for display */
    int pass;                 /* 1 when there is no order check */
    VvGci gci;
} VvStudy;

/* Coverage factor of the expanded validation uncertainty (JCGM 100:2008 and NIST TN 1297,
 * 1994: k = 2, about 95 % for a normal distribution). */
#define VV_COVERAGE_K 2.0

/* A validation comparison in the sense of ASME V&V 20: E = S - D, u_val from the numerical,
 * input and data uncertainties (standard uncertainties, root sum square: the combined standard
 * uncertainty of the GUM), and the expanded uncertainty U_val = k u_val. */
typedef struct VvValidation {
    char quantity[112];
    char unit[24];
    double S, D, E;
    double u_num, u_input, u_D, u_val;
    double k, U_val; /* coverage factor (VV_COVERAGE_K) and k u_val */
    char u_num_source[160];
} VvValidation;

typedef struct VvResult {
    VvStatus status;
    char message[256];
    char device[8];
    double elapsed;
    int n_checks, n_series, n_studies, n_vals;
    VvCheck checks[VV_MAX_CHECKS];
    VvSeries series[VV_MAX_SERIES];
    VvStudy studies[VV_MAX_STUDIES];
    VvValidation vals[VV_MAX_VALS];
    char notes[1024];
} VvResult;

typedef struct VvContext {
    VvLevel level;
    int use_gpu;
    void (*progress)(void *user, const char *text); /* may be NULL */
    void *user;
} VvContext;

typedef struct VvCase {
    const char *id; /* "em.cavity" */
    const char *title;
    const char *domain;    /* "Electromagnetics", "Heat transfer", ... */
    const char *standard;  /* a key of the standards table (vv_standard_find) */
    const char *clause;    /* which part of the standard's procedure the case follows */
    const char *reference; /* the exact solution, tables or data, with the citation */
    const char *quantity;  /* what is compared */
    const char *tolerance; /* the tolerance and where it comes from */
    const char *grids;     /* the grids (quick level / full level) */
    const char *ctest;     /* the authoritative ctest(s) this case mirrors */
    int quick;             /* 1: runs at the quick level too (seconds on a CPU) */
    int gpu;               /* 1: --gpu runs it on the GPU solver */
    int (*run)(const VvContext *ctx, VvResult *r);
} VvCase;

/* A standard the report follows: the edition, and why that edition. */
typedef struct VvStandard {
    const char *key;     /* "IEEE 1597.1" */
    const char *edition; /* "IEEE Std 1597.1-2008" */
    const char *title;
    const char *body; /* publisher */
    const char *why;  /* why this edition (latest, reaffirmed, revision status) */
} VvStandard;

/* ------------------------------------------------------------------ registry */

int vv_case_count(void);
const VvCase *vv_case_at(int i);
const VvCase *vv_case_find(const char *id);
/* 1 when the case id matches the pattern: an exact id, a prefix ending in '.' or '*' ("em.",
 * "em*"), or "all". */
int vv_case_match(const VvCase *c, const char *pattern);

int vv_standard_count(void);
const VvStandard *vv_standard_at(int i);
const VvStandard *vv_standard_find(const char *key);

/* Runs one case into r (r is reset first; free it with vv_result_free). The status is
 * VV_FAIL when any check or order study fails, VV_ERROR when the case could not run. */
int vv_run_case(const VvCase *c, const VvContext *ctx, VvResult *r);
void vv_result_free(VvResult *r);

/* ------------------------------------------------------------------ recording (for cases) */

VvCheck *vv_check(VvResult *r, const char *quantity, const char *unit, double computed,
                  double reference, VvErrKind kind, double tol, const char *tol_source);
VvCheck *vv_check_range(VvResult *r, const char *quantity, const char *unit, double computed,
                        double nominal, double lo, double hi, const char *tol_source);
/* Copies the arrays (x may be NULL: 0..n-1). Runs FSV when fsv is 1. */
VvSeries *vv_series(VvResult *r, const char *name, const char *x_label, const char *y_label,
                    const double *x, const double *computed, const double *reference, int n,
                    int fsv);
/* A study on n grids given finest first; computes the GCI and the observed order. */
VvStudy *vv_study(VvResult *r, const char *quantity, const char *unit, const double *h,
                  const double *phi, int n, double exact, double formal_order, double min_order,
                  const char *order_source);
VvValidation *vv_validation(VvResult *r, const char *quantity, const char *unit, double S, double D,
                            double u_num, double u_input, double u_D, const char *u_num_source);
void vv_note(VvResult *r, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;
int vv_error(VvResult *r, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;
void vv_progress(const VvContext *ctx, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

/* ------------------------------------------------------------------ metrics */

/* FSV of computed a against reference b on n >= 8 common points; 0 or -1. */
int vv_fsv(const double *a, const double *b, int n, VvFsv *out);
/* Category index 0..5 of an FSV value (0.1, 0.2, 0.4, 0.8, 1.6 bounds). */
int vv_fsv_category(double v);
const char *vv_fsv_category_name(int cat);
/* The natural-language reading of a SPREAD value. */
const char *vv_fsv_spread_name(int spread);

/* GCI of phi on n = 3 grids h[0] < h[1] < h[2] (finest first); exact may be NAN. 0 or -1. */
int vv_gci(const double *h, const double *phi, int n, double exact, VvGci *out);
/* Relative L2 difference ||a - b|| / ||b||. */
double vv_l2_rel(const double *a, const double *b, int n);
/* Largest |a - b|. */
double vv_max_abs(const double *a, const double *b, int n);

/* ------------------------------------------------------------------ report */

typedef struct VvReportInfo {
    const char *version; /* HEM version */
    const char *git_sha;
    const char *device; /* "CPU reference solver", or the GPU adapter */
    const char *level;  /* "quick" / "full" */
    const char *date;   /* UTC, ISO 8601 */
    const char *platform;
} VvReportInfo;

/* Writes report.md, report.html (self-contained, SVG plots) and report.json into dir
 * (created when missing). 0, or -1 with a message. */
int vv_report_write(const char *dir, const VvCase *const *cases, const VvResult *results, int n,
                    const VvReportInfo *info, char *err, size_t err_size);

struct cJSON;
/* One case's result as JSON (for MCP and report.json); the caller frees it. */
struct cJSON *vv_result_json(const VvCase *c, const VvResult *r, int with_series);
/* The case's description as JSON (for listing). */
struct cJSON *vv_case_json(const VvCase *c);

#endif
