/*
 * hem-cli validate: runs the V&V report's cases and writes the report (docs/validation.md).
 */
#include "cli/cli_validate.h"

#include "hem/hem.h"
#include "validation/vv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *platform_name(void) {
#if defined(_WIN32)
    return "Windows";
#elif defined(__APPLE__)
    return "macOS";
#elif defined(__linux__)
    return "Linux";
#else
    return "unknown platform";
#endif
}

static void progress(void *user, const char *text) {
    (void)user;
    printf("    %s\n", text);
    (void)fflush(stdout); /* progress text only: nothing depends on it arriving */
}

/* --verbose: every check, curve comparison and study of a case, for CI logs */
static void print_details(const VvResult *r) {
    static const char *const kinds[6] = {"rel", "abs", "dB", "upper", "lower", "range"};
    for (int k = 0; k < r->n_checks; ++k) {
        const VvCheck *c = &r->checks[k];
        printf("      check %s: %s = %.6g %s (reference %.6g), error %.4g, %s tol %.4g [%s]\n",
               c->pass ? "pass" : "FAIL", c->quantity, c->computed, c->unit, c->reference, c->error,
               kinds[c->kind], c->tol, c->tol_source);
    }
    for (int k = 0; k < r->n_series; ++k) {
        const VvSeries *s = &r->series[k];
        if (s->fsv && s->fsv_result.ok) {
            const VvFsv *f = &s->fsv_result;
            printf("      FSV %s: ADM %.3f FDM %.3f GDM %.3f (%s), GDM grade %d spread %d\n",
                   s->name, f->adm, f->fdm, f->gdm, vv_fsv_category_name(vv_fsv_category(f->gdm)),
                   f->grade[2], f->spread[2]);
        }
    }
    for (int k = 0; k < r->n_studies; ++k) {
        const VvStudy *st = &r->studies[k];
        const VvGci *g = &st->gci;
        printf("      study %s: phi =", st->quantity);
        for (int i = 0; i < st->n; ++i) {
            printf(" %.8g (h %.4g)", st->phi[i], st->h[i] * st->h_scale);
        }
        printf("; p %.3f, p_exact %.3f, GCI21 %.3e, convergence %d, phi_ext %.8g\n", g->p,
               g->p_exact, g->gci21, g->convergence, g->phi_ext);
    }
    for (int k = 0; k < r->n_vals; ++k) {
        const VvValidation *v = &r->vals[k];
        printf("      validation %s: E = %.4g %s, u_val = %.4g\n", v->quantity, v->E, v->unit,
               v->u_val);
    }
    if (r->notes[0]) {
        printf("      notes: %s\n", r->notes);
    }
}

static void validate_usage(void) {
    printf("usage: hem-cli validate [--case ID]... [--report DIR] [--quick | --full] [--gpu]\n"
           "                        [--list] [--verbose]\n\n"
           "  --case ID     a case id (em.cavity), a group (em. or em*) or all (default all;\n"
           "                repeatable)\n"
           "  --report DIR  write report.md, report.html and report.json there\n"
           "                (default validation-report)\n"
           "  --quick       the small grids only: cases that take seconds\n"
           "  --full        every grid of the convergence studies (default)\n"
           "  --gpu         cases with a GPU path run on the GPU solver\n"
           "  --list        list the cases and the standards they follow, then exit\n"
           "  --verbose     print every check, FSV result and convergence study\n\n"
           "Exit status 0 when every case run passes, 1 when one fails or cannot run.\n");
}

int cli_validate(int argc, char **argv) {
    const char *patterns[64];
    int n_pat = 0, list = 0, verbose = 0;
    const char *dir = "validation-report";
    VvContext ctx = {.level = VV_FULL, .use_gpu = 0, .progress = progress, .user = NULL};
    for (int i = 0; i < argc; ++i) {
        const char *a = argv[i];
        if (strcmp(a, "--case") == 0 && i + 1 < argc) {
            if (n_pat < 64) {
                patterns[n_pat++] = argv[++i];
            }
        } else if (strcmp(a, "--report") == 0 && i + 1 < argc) {
            dir = argv[++i];
        } else if (strcmp(a, "--quick") == 0) {
            ctx.level = VV_QUICK;
        } else if (strcmp(a, "--full") == 0) {
            ctx.level = VV_FULL;
        } else if (strcmp(a, "--gpu") == 0) {
            ctx.use_gpu = 1;
        } else if (strcmp(a, "--list") == 0) {
            list = 1;
        } else if (strcmp(a, "--verbose") == 0 || strcmp(a, "-v") == 0) {
            verbose = 1;
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            validate_usage();
            return 0;
        } else {
            fprintf(stderr, "validate: unknown option %s\n\n", a);
            validate_usage();
            return 2;
        }
    }
    const int total = vv_case_count();
    const VvCase **cases = (const VvCase **)calloc((size_t)total + 1, sizeof *cases);
    VvResult *res = (VvResult *)calloc((size_t)total + 1, sizeof *res);
    if (!cases || !res) {
        free(cases);
        free(res);
        fprintf(stderr, "validate: out of memory\n");
        return 1;
    }
    int n = 0;
    for (int i = 0; i < total; ++i) {
        const VvCase *c = vv_case_at(i);
        int take = n_pat == 0;
        for (int k = 0; k < n_pat && !take; ++k) {
            take = vv_case_match(c, patterns[k]);
        }
        if (take) {
            cases[n++] = c;
        }
    }
    if (n == 0) {
        fprintf(stderr, "validate: no case matches (hem-cli validate --list)\n");
        free(cases);
        free(res);
        return 2;
    }
    if (list) {
        for (int i = 0; i < n; ++i) {
            const VvStandard *st = vv_standard_find(cases[i]->standard);
            printf("%-28s %-8s %s\n    follows %s, %s\n", cases[i]->id,
                   cases[i]->quick ? "quick" : "full", cases[i]->title,
                   st ? st->edition : cases[i]->standard, cases[i]->clause);
        }
        free(cases);
        free(res);
        return 0;
    }
    int bad = 0;
    for (int i = 0; i < n; ++i) {
        printf("[%d/%d] %s: %s\n", i + 1, n, cases[i]->id, cases[i]->title);
        (void)fflush(stdout); /* progress text only: nothing depends on it arriving */
        vv_run_case(cases[i], &ctx, &res[i]);
        const VvResult *r = &res[i];
        static const char *const names[4] = {"PASS", "FAIL", "ERROR", "SKIPPED"};
        printf("    %s (%.2f s): %s\n", names[r->status], r->elapsed, r->message);
        if (verbose) {
            print_details(r);
        }
        for (int k = 0; k < r->n_checks && !verbose; ++k) {
            if (!r->checks[k].pass) {
                printf("    failed: %s = %.8g (reference %.8g)\n", r->checks[k].quantity,
                       r->checks[k].computed, r->checks[k].reference);
            }
        }
        bad += r->status == VV_FAIL || r->status == VV_ERROR;
    }
    char date[32] = "";
    const time_t now = time(NULL);
    const struct tm *tm = gmtime(&now);
    if (tm) {
        if (strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%SZ", tm) == 0) {
            date[0] = '\0'; /* contents are unspecified when it does not fit */
        }
    }
    char version[64];
    snprintf(version, sizeof version, "%s", hem_version_string());
    const VvReportInfo info = {
        .version = version,
        .git_sha = hem_git_sha(),
        .device = ctx.use_gpu ? "GPU solver where the case has one, else the CPU reference"
                              : "CPU reference solver",
        .level = ctx.level == VV_QUICK ? "quick" : "full",
        .date = date,
        .platform = platform_name(),
    };
    char err[512];
    int rc = vv_report_write(dir, cases, res, n, &info, err, sizeof err);
    if (rc != 0) {
        fprintf(stderr, "validate: %s\n", err);
    } else {
        printf("report: %s/report.html (also report.md, report.json)\n", dir);
    }
    for (int i = 0; i < n; ++i) {
        vv_result_free(&res[i]);
    }
    free(cases);
    free(res);
    printf("%d of %d cases failed or could not run\n", bad, n);
    return bad || rc != 0 ? 1 : 0;
}
