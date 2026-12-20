/*
 * The validation report's tools (docs/validation.md): validation_list describes the cases and
 * the standards and editions they follow; validation_run runs one case, a group or all of them
 * and returns the results as JSON (checks, FSV, grid studies with the GCI, E and u_val), and can
 * write the report (Markdown, HTML, JSON) to a folder. The same registry hem-cli validate and
 * the app's Help > Validation report use.
 */
#include "mcp/internal.h"

#include "validation/vv.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int t_validation_list(McpCall *c, const cJSON *args, McpResult *r) {
    (void)c;
    const char *pattern = mcp_arg_str(args, "case");
    cJSON *arr = cJSON_AddArrayToObject(r->data, "cases");
    for (int i = 0; i < vv_case_count(); ++i) {
        const VvCase *k = vv_case_at(i);
        if (vv_case_match(k, pattern)) {
            cJSON_AddItemToArray(arr, vv_case_json(k));
        }
    }
    cJSON *stds = cJSON_AddArrayToObject(r->data, "standards");
    for (int i = 0; i < vv_standard_count(); ++i) {
        const VvStandard *s = vv_standard_at(i);
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "key", s->key);
        cJSON_AddStringToObject(o, "edition", s->edition);
        cJSON_AddStringToObject(o, "title", s->title);
        cJSON_AddStringToObject(o, "publisher", s->body);
        cJSON_AddStringToObject(o, "why", s->why);
        cJSON_AddItemToArray(stds, o);
    }
    cJSON_AddStringToObject(r->data, "note",
                            "Cases follow the procedures of the standards listed; this is "
                            "evidence, not a certification. The ctest suite stays authoritative.");
    return 0;
}

static int t_validation_run(McpCall *c, const cJSON *args, McpResult *r) {
    const char *pattern = mcp_arg_str(args, "case");
    const char *level = mcp_arg_str(args, "level");
    const char *report = mcp_arg_str(args, "report_dir");
    const int with_series = mcp_arg_bool(args, "series", 0);
    VvContext ctx = {.level = VV_QUICK, .use_gpu = mcp_arg_bool(args, "gpu", 0)};
    if (level && strcmp(level, "full") == 0) {
        ctx.level = VV_FULL;
    } else if (level && strcmp(level, "quick") != 0) {
        return mcp_fail(r, "level must be quick or full, not '%.40s'", level);
    }
    const int total = vv_case_count();
    const VvCase **cases = (const VvCase **)calloc((size_t)total + 1, sizeof *cases);
    VvResult *res = (VvResult *)calloc((size_t)total + 1, sizeof *res);
    if (!cases || !res) {
        free(cases);
        free(res);
        return mcp_fail(r, "out of memory");
    }
    int n = 0;
    for (int i = 0; i < total; ++i) {
        if (vv_case_match(vv_case_at(i), pattern)) {
            cases[n++] = vv_case_at(i);
        }
    }
    if (n == 0) {
        free(cases);
        free(res);
        return mcp_fail(r, "no case matches '%.80s' (validation_list lists them)",
                        pattern ? pattern : "");
    }
    int counts[4] = {0, 0, 0, 0};
    cJSON *arr = cJSON_AddArrayToObject(r->data, "cases");
    for (int i = 0; i < n; ++i) {
        if (c->cancelled) {
            n = i;
            cJSON_AddBoolToObject(r->data, "cancelled", 1);
            break;
        }
        mcp_progress(c, (double)i, (double)n, cases[i]->id);
        vv_run_case(cases[i], &ctx, &res[i]);
        counts[res[i].status]++;
        cJSON_AddItemToArray(arr, vv_result_json(cases[i], &res[i], with_series));
    }
    cJSON *sum = cJSON_AddObjectToObject(r->data, "summary");
    cJSON_AddNumberToObject(sum, "cases", n);
    cJSON_AddNumberToObject(sum, "passed", counts[VV_PASS]);
    cJSON_AddNumberToObject(sum, "failed", counts[VV_FAIL]);
    cJSON_AddNumberToObject(sum, "errors", counts[VV_ERROR]);
    cJSON_AddNumberToObject(sum, "skipped", counts[VV_SKIPPED]);
    cJSON_AddStringToObject(sum, "level", ctx.level == VV_FULL ? "full" : "quick");
    int rc = 0;
    if (report) {
        char dir[MCP_PATH_MAX];
        if (mcp_out_path(c->srv, report, "validation-report", dir, sizeof dir, r) != 0) {
            rc = -1;
        } else {
            char date[32] = "";
            const time_t now = time(NULL);
            const struct tm *tm = gmtime(&now);
            if (tm) {
                if (strftime(date, sizeof date, "%Y-%m-%dT%H:%M:%SZ", tm) == 0) {
                    date[0] = '\0'; /* contents are unspecified when it does not fit */
                }
            }
            const VvReportInfo info = {.version = hem_version_string(),
                                       .git_sha = hem_git_sha(),
                                       .device = ctx.use_gpu ? "GPU where the case has one"
                                                             : "CPU reference solver",
                                       .level = ctx.level == VV_FULL ? "full" : "quick",
                                       .date = date,
                                       .platform = "hem-mcp"};
            char err[512] = "";
            if (vv_report_write(dir, cases, res, n, &info, err, sizeof err) != 0) {
                rc = mcp_fail(r, "%s", err);
            } else {
                char path[MCP_PATH_MAX + 16];
                snprintf(path, sizeof path, "%s/report.html", dir);
                cJSON_AddStringToObject(r->data, "report", path);
                mcp_add_file_link(r, path, "text/html", "validation report");
            }
        }
    }
    for (int i = 0; i < n; ++i) {
        vv_result_free(&res[i]);
    }
    free(cases);
    free(res);
    return rc;
}

const McpTool mcp_tools_validation[] = {
    {"validation_list", "List validation cases",
     "The validation report's cases (docs/validation.md): for each, the standard and edition whose "
     "procedure it follows (IEEE Std 1597.1-2022, ASME V&V 20-2009 (R2021), IAPWS-IF97, ISO "
     "3382, IEC 61260-1, ...), the reference with its citation, the quantity, the tolerance and "
     "where it comes from, the grids, whether it runs at the quick level, and the authoritative "
     "ctest; and the standards table with why each edition. 'case' filters: an id (em.cavity), "
     "a group (em. or em*) or all.",
     "{'type':'object','properties':{'case':{'type':'string'}}}", MCP_READ_ONLY | MCP_IDEMPOTENT,
     t_validation_list},
    {"validation_run", "Run validation cases",
     "Run validation cases and return their results as JSON: per check the computed and "
     "reference values, error, tolerance and its source, pass or fail; FSV (ADM, FDM, GDM, "
     "confidence histograms, GRADE, SPREAD) of each curve; grid studies with the observed order, "
     "the extrapolated value and the GCI (Celik et al. 2008); validation comparisons E, u_val "
     "and U_val = k u_val (k = 2). "
     "level 'quick' (default: the small grids, seconds to a minute) or 'full' (every grid of the "
     "convergence studies, up to tens of minutes). 'gpu' runs cases that have a GPU path on the "
     "GPU. 'series' adds the curves' points. 'report_dir' also writes report.md, report.html and "
     "report.json there. Progress is reported per case.",
     "{'type':'object','properties':{'case':{'type':'string','description':'id, group (em.) or "
     "all'},'level':{'type':'string','enum':['quick','full']},'gpu':{'type':'boolean'},"
     "'series':{'type':'boolean'},'report_dir':{'type':'string'}}}",
     MCP_FILES, t_validation_run},
};

const int mcp_tools_validation_count =
    (int)(sizeof mcp_tools_validation / sizeof mcp_tools_validation[0]);
