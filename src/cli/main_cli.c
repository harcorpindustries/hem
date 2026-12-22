/*
 * hem-cli: headless runner.
 */
#include "hem/hem.h"
#include "hem/scene.h"
#include "hem/solver.h"
#include "hem/world.h"
#include "acoustics/acoustics.h"
#include "acoustics/acoustics_room.h"
#include "cli/cli_validate.h"
#include "fdtd/fdtd_tune.h"
#include "platform/cmdline_utf8.h"
#include "fluid/fluid.h"
#include "io/image_png.h"
#include "struct/struct.h"
#include "particles/particles.h"
#include "io/parse_num.h"
#include "io/slice_image.h"
#include "io/text_safe.h"
#include "api/solver_state.h"
#include "io/run_state.h"
#include "platform/activity.h"
#include "project/project.h"
#include "project/recorder.h"
#include "scene/mesh_gate.h"
#include "scene/scene_json.h"

#include <cJSON.h>

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* A scene name as a file name: folder separators and leading dots become '_', so a monitor
 * named "../x" cannot write outside the output folder. */
static void file_safe(const char *name, char *out, size_t size) {
    size_t o = 0;
    for (const char *p = name; *p && o + 1 < size; ++p) {
        const int bad = *p == '/' || *p == '\\' || *p == ':' || (o == 0 && *p == '.');
        out[o++] = bad ? '_' : *p;
    }
    if (o == 0 && size > 1) {
        out[o++] = '_';
    }
    out[o] = '\0';
}

static void usage(void) {
    printf("HEM headless runner %s\n\n"
           "usage: hem-cli [options]\n"
           "       hem-cli run <scene.json|project.hem> [-o probes.csv] [--cpu] [--steps N]\n"
           "                   [--stop-at K] [--save-project F.hem] [--resume] [--level N]\n"
           "                   [--autosave MIN] [--record x|y|z:POS[:FRAMES]]\n"
           "                   [--record-error-e V/m] [--record-error-h A/m]\n"
           "                   [--out-dir DIR] [--fields-vti FILE] [--particle-dump N]\n"
           "                   [--dft-decimation N|auto] [--gpu-tiling on|off]\n"
           "                   [--precision full|preview]\n"
           "                   [--gpus N|all|same:N] [--halo K]\n"
           "       hem-cli sparams <scene.json> [--cpu] [--out-dir DIR]\n"
           "       hem-cli world <scene.json> [--until S] [--window S] [--every S]\n"
           "                   [--set PATH=VALUE]... [--heat KEY=VALUE]...\n"
           "                   [--heat-scheme S] [--heat-device D] [--ambient K]\n"
           "                   [--acoustics KEY=VALUE]... [--ac-device D]\n"
           "                   [--ac-probes FILE.csv] [--ac-room PROBE] [--ac-fraction 1|3]\n"
           "                   [--ac-wav PROBE=FILE.wav]... [--ac-dry FILE.wav] [--ac-rate HZ]\n"
           "                   [--fluid KEY=VALUE]... [--fl-device D] [--fl-series FILE.csv]\n"
           "                   [--struct KEY=VALUE]... [--st-device D] [--st-probes FILE.csv]\n"
           "                   [--lagrangian KEY=VALUE]... [--lg-device D] [--lg-csv FILE.csv]\n"
           "                   [--probe FIELD@X,Y,Z]... [-o probes.csv]\n"
           "                   [--load-checkpoint F] [--save-checkpoint F]\n"
           "                   [--save-project F.hem] [--resume]\n"
           "       hem-cli validate [--case ID]... [--report DIR] [--quick] [--gpu] [--list]\n"
           "                   (the V&V report, docs/validation.md; validate --help)\n"
           "       hem-cli project info <project.hem> [--verify] [--json]\n"
           "       hem-cli project save <scene.json|project.hem> -o <project.hem> [--level N]\n"
           "                   [--reference-meshes] (mesh files are embedded unless given)\n"
           "       hem-cli project export-scene <project.hem> -o <scene.json>\n"
           "       hem-cli project export-recording <project.hem> [--out-dir DIR]\n"
           "                   [--component Ex|Ey|Ez|Hx|Hy|Hz|E|H] [--format png|csv]\n"
           "                   (.hem project files, docs/hem-format.md; run, sparams and world\n"
           "                   also take a project in place of a scene)\n"
           "       (run, sparams, world and project: --allow-outside-meshes also loads mesh\n"
           "                   files the scene or project names outside its own folder)\n"
           "       hem-cli gpu-tune [--show|--forget] [--json]\n"
           "                   (time the field update workgroup shapes on this GPU and\n"
           "                   cache the fastest; runs once by itself on each new GPU)\n\n"
           "options:\n"
           "  --version        print version and exit\n"
           "  --gpu-info       print the selected GPU adapter and limits\n"
           "  --gpu-selftest   run a compute self-test on the GPU (exit 0 on success)\n"
           "  --verbose        debug logging\n"
           "  --allow-outside-meshes  load mesh files a scene or project names outside its\n"
           "                   own folder, for this command only (default: refused, the\n"
           "                   error names each file; docs/scene-format.md, \"Security\")\n"
           "  --help           this text\n\n"
           "run options:\n"
           "  -o FILE          probe time series CSV (default: probes.csv)\n"
           "  --cpu            use the CPU reference solver instead of the GPU\n"
           "  --steps N        override the number of time steps\n"
           "  --out-dir DIR    directory for monitor outputs (<name>.vti, default .)\n"
           "  --fields-vti F   write the final E/H fields as a .vti snapshot\n"
           "  --particle-dump N  scenes with particles: also write the particles every N steps\n"
           "                   to particle_dump.csv (at most 100000 per dump, 10 million rows)\n"
           "  (scenes with particles also get particles.csv and collected.csv in --out-dir;\n"
           "   with collisions with a gas, particles.csv has their totals too; with secondary\n"
           "   emission also emission.csv, per surface; with either, a breakdown verdict from\n"
           "   the growth of the count and of the ionisation and emission rates is printed)\n"
           "  --dft-decimation N|auto  DFT monitors accumulate every N steps (1: every step;\n"
           "                   auto: from the sources' spectrum, the default)\n"
           "  --stop-at K      stop after step K (the scene keeps its length; with\n"
           "                   --save-project the run can resume later)\n"
           "  --save-project F save the scene and the run's state as a project after the run\n"
           "  --resume         continue the run a project holds (bit for bit, on the backend\n"
           "                   that saved it)\n"
           "  --autosave MIN   also save the project every MIN minutes while running, so a\n"
           "                   crash loses at most that much (with --save-project)\n"
           "  --precision full|preview  field storage on the GPU: full (32-bit, for results)\n"
           "                   or preview (16-bit where the GPU has it: faster, approximate;\n"
           "                   never for results); default: the scene's solver.precision\n"
           "  --gpu-tiling on|off  field updates through workgroup memory (default off;\n"
           "                   same results, speed depends on the GPU)\n"
           "  --gpus N|all|same:N  cut the grid into slabs over N GPUs (all: every GPU;\n"
           "                   same:N: N devices on one GPU, for testing); same results\n"
           "  --halo K         ghost layers between slabs, swapped every K steps (default:\n"
           "                   chosen from the exchange latency)\n\n"
           "world options (multiphysics: heat, ...; docs/world.md):\n"
           "  --until S        run to this time (default: world.end_time)\n"
           "  --window S       synchronisation window (default: world.window)\n"
           "  --set PATH=VALUE set any scene property by its path before building, checked\n"
           "                   against its option (VALUE is JSON), e.g.\n"
           "                   --set physics/heat/boundaries/0/h=25\n"
           "  --heat KEY=VALUE set an option on every heat module (module.heat keys)\n"
           "  --heat-scheme S  explicit | backward_euler | crank_nicolson | steady\n"
           "  --heat-device D  auto | cpu | gpu\n"
           "  --ambient K      the environment's ambient temperature\n"
           "  --acoustics KEY=VALUE  set an option on every acoustics module (module.acoustics\n"
           "                   keys), e.g. --acoustics air_absorption=\"iso9613\"\n"
           "  --ac-device D    auto | cpu | gpu for every acoustics module\n"
           "  --ac-probes F    write every acoustics probe's pressure, every step, to F (CSV)\n"
           "  --ac-room P      print the room acoustics of probe P (ISO 3382-1: EDT, T20, T30,\n"
           "                   C50, C80, D50, centre time) broadband and per band\n"
           "  --ac-fraction N  bands for --ac-room: 1 octaves (default), 3 third octaves\n"
           "  --ac-wav P=F     write what probe P hears as a WAV file F (32-bit float); with\n"
           "                   --ac-dry, a recording convolved with P's response\n"
           "  --ac-dry F       a dry WAV recording to auralise with --ac-wav\n"
           "  --ac-rate HZ     sample rate of --ac-wav files (default 48000)\n"
           "  --fluid KEY=VALUE  set an option on every fluid module (module.fluid keys),\n"
           "                   e.g. --fluid turbulence=\"wale\"\n"
           "  --fl-device D    auto | cpu | gpu for every fluid module\n"
           "  --fl-series F    write every fluid probe's velocity and pressure and every\n"
           "                   force, at each sample, to F (CSV); a report of each fluid\n"
           "                   module (forces, Cd, Cl, Strouhal number, flow rates, budgets)\n"
           "                   is printed after every run\n"
           "  --struct KEY=VALUE  set an option on every structures module (module.struct\n"
           "                   keys), e.g. --struct analysis=\"static\"\n"
           "  --st-device D    auto | cpu | gpu for every structures module\n"
           "  --st-probes F    write every structures probe's velocity and displacement, every\n"
           "                   step, to F (CSV); a report of each structures module\n"
           "                   (displacement, stress, energy, solver, natural frequencies) is\n"
           "                   printed after every run\n"
           "  --lagrangian KEY=VALUE  set an option on every particle module\n"
           "                   (module.lagrangian keys), e.g. --lagrangian seed=7\n"
           "  --lg-device D    auto | cpu | gpu for every particle module\n"
           "  --lg-csv F       write the particles every particle module holds at the end to F\n"
           "                   (CSV: module, id, species, position, velocity); a report of\n"
           "                   each particle module (counts, mass, energy) is printed after\n"
           "                   every run\n"
           "  --probe F@X,Y,Z  write field F at a point every --every seconds (default: every\n"
           "                   window) to -o FILE (default world_probes.csv)\n"
           "  --load-checkpoint F / --save-checkpoint F  resume from / save the whole state\n"
           "  --save-project F save the scene and the world's state as a project (.hem)\n"
           "  --resume         continue the world run the project given as the scene holds\n\n"
           "environment:\n"
           "  HEM_FORCE_FALLBACK_ADAPTER=1   prefer a software adapter\n"
           "  HEM_GPU_BACKEND=vulkan|metal|dx12|gl\n"
           "  HEM_GPU_VALIDATION=1           enable backend validation\n"
           "  HEM_GPU_TILING=1               tiled field updates (as --gpu-tiling on)\n"
           "  HEM_GPUS=N|all|same:N|i,j,...  several GPUs (as --gpus; i,j: adapter numbers)\n"
           "  HEM_HALO=K                     ghost layers (as --halo)\n"
           "  HEM_GPU_TUNE=auto|0|force      workgroup tuning: once per GPU (default), never\n"
           "                                 (built-in shapes), or again on every start\n"
           "  HEM_FIELD_WG=X,Y,Z             field update workgroup shape (benchmarks)\n",
           hem_version_string());
}

static void cli_options(HemSolverOptions *opt, int use_cpu) {
    hem_solver_options_init(opt);
    opt->backend = use_cpu ? HEM_BACKEND_CPU : HEM_BACKEND_GPU;
}

static int print_gpu_info(void) {
    HemSolverOptions opt;
    cli_options(&opt, 0);
    HemDeviceInfo d;
    char err[256];
    if (hem_device_query(&opt, &d, err, sizeof err) != 0) {
        HEM_FAIL("gpu: %s", err);
        return -1;
    }
    printf("adapter      : %s\n", d.name);
    printf("vendor       : %s\n", d.vendor);
    printf("driver       : %s\n", d.driver);
    printf("backend      : %s\n", d.backend);
    printf("type         : %s\n", d.adapter_type);
    printf("max buffer   : %llu MiB\n", (unsigned long long)(d.max_buffer_bytes >> 20));
    printf("max storage  : %llu MiB\n", (unsigned long long)(d.max_storage_binding_bytes >> 20));
    return 0;
}

static int report_progress(long done, long total, void *user) {
    long *next = (long *)user;
    if (done >= *next || done == total) {
        HEM_INFO("run: step %ld / %ld", done, total);
        *next = done + (total / 10 > 0 ? total / 10 : 1);
    }
    return 0;
}

/* A name as one CSV field: quoted when it holds a comma, a quote or a line break. */
/* A name as one CSV cell: quoted when needed, never a spreadsheet formula. */
static void csv_name(FILE *f, const char *name) {
    hem_csv_write_cell(f, name);
}

/* Particle outputs of `hem-cli run`: totals over time, charge collected per object, and
 * optional dumps of the particles themselves. */
typedef struct ParticleOut {
    FILE *series; /* particles.csv */
    FILE *dump;   /* particle_dump.csv, or NULL */
    int coll;     /* the scene has collisions with a gas: their totals are columns too */
    int see;      /* the scene has secondary emission: its total is a column too */
    double *hist; /* rows of (time, count, ionisations, secondary electrons) for breakdown */
    long nhist, caphist;
    long dump_every;
    long dump_rows;
    int nobj;
    double *q_prev; /* collected charge at the previous row, per object */
    double t_prev;
    float *pos, *mom;
    int *spc;
} ParticleOut;

#define DUMP_PER_STEP 100000L
#define DUMP_ROWS_MAX 10000000L

static int particle_out_open(ParticleOut *po, const char *out_dir, const HemScene *s,
                             long dump_every) {
    memset(po, 0, sizeof *po);
    char path[1024];
    snprintf(path, sizeof path, "%s/particles.csv", out_dir);
    po->series = fopen(path, "w");
    if (!po->series) {
        HEM_FAIL("run: cannot write %s", path);
        return -1;
    }
    po->nobj = s->n_shapes;
    po->q_prev = (double *)calloc((size_t)(po->nobj > 0 ? po->nobj : 1), sizeof(double));
    if (!po->q_prev) {
        HEM_FAIL("run: out of memory");
        (void)fclose(po->series); /* failing anyway */
        po->series = NULL;
        return -1;
    }
    fputs("step,time_s,count,injected,removed,dropped,kinetic_energy_j,field_energy_j,"
          "total_energy_j,escaped_charge_c",
          po->series);
    po->coll = s->particles && s->particles->collisions && s->particles->collisions->enabled;
    if (po->coll) {
        fputs(",collisions,ionisations,gas_heat_j,inelastic_energy_j", po->series);
    }
    po->see = s->particles && s->particles->emission && s->particles->emission->enabled;
    if (po->see) {
        fputs(",secondary_electrons", po->series);
    }
    for (int o = 0; o < po->nobj; ++o) {
        char col[96];
        snprintf(col, sizeof col, "collected_c:%s", s->shapes[o].name);
        fputc(',', po->series);
        csv_name(po->series, col); /* quoted as a whole when the name holds a comma */
    }
    fputc('\n', po->series);
    if (dump_every > 0) {
        snprintf(path, sizeof path, "%s/particle_dump.csv", out_dir);
        po->dump = fopen(path, "w");
        po->pos = (float *)malloc((size_t)DUMP_PER_STEP * 3 * sizeof(float));
        po->mom = (float *)malloc((size_t)DUMP_PER_STEP * 3 * sizeof(float));
        po->spc = (int *)malloc((size_t)DUMP_PER_STEP * sizeof(int));
        if (!po->dump || !po->pos || !po->mom || !po->spc) {
            HEM_FAIL("run: cannot write %s", path);
            return -1;
        }
        po->dump_every = dump_every;
        fputs("step,time_s,species,x_m,y_m,z_m,ux_m_s,uy_m_s,uz_m_s\n", po->dump);
    }
    return 0;
}

static void particle_out_row(ParticleOut *po, HemSolver *sv, const HemScene *s, double dt) {
    HemParticleStats st;
    if (hem_solver_particle_stats(sv, &st) != 0) {
        return;
    }
    const long step = hem_solver_steps_done(sv);
    fprintf(po->series, "%ld,%.9e,%ld,%ld,%ld,%ld,%.9e,%.9e,%.9e,%.9e", step, (double)step * dt,
            st.count, st.injected, st.removed, st.dropped, st.kinetic_energy, st.field_energy,
            st.kinetic_energy + st.field_energy, st.escaped_charge);
    if (po->coll) {
        fprintf(po->series, ",%.0f,%.0f,%.9e,%.9e", st.collisions, st.ionisations, st.gas_heat,
                st.inelastic_energy);
    }
    if (po->see) {
        fprintf(po->series, ",%.0f", st.secondary_electrons);
    }
    if ((po->coll || po->see) && po->nhist < 1000000L) {
        if (po->nhist == po->caphist) {
            const long cap = po->caphist ? 2 * po->caphist : 1024;
            double *h = (double *)realloc(po->hist, (size_t)cap * 4 * sizeof(double));
            if (h) {
                po->hist = h;
                po->caphist = cap;
            }
        }
        if (po->nhist < po->caphist) {
            double *row = &po->hist[4 * po->nhist++];
            row[0] = (double)step * dt;
            row[1] = (double)st.count;
            row[2] = st.ionisations;
            row[3] = st.secondary_electrons;
        }
    }
    for (int o = 0; o < po->nobj; ++o) {
        double q = 0.0;
        hem_solver_collected_charge(sv, o, &q);
        fprintf(po->series, ",%.9e", q);
    }
    fputc('\n', po->series);
    if (po->dump && step % po->dump_every == 0 && po->dump_rows < DUMP_ROWS_MAX) {
        const long n = hem_solver_read_particles(sv, po->pos, po->mom, po->spc, DUMP_PER_STEP);
        for (long i = 0; i < n && po->dump_rows < DUMP_ROWS_MAX; ++i, ++po->dump_rows) {
            const int k = po->spc[i];
            fprintf(po->dump, "%ld,%.9e,", step, (double)step * dt);
            csv_name(po->dump,
                     k >= 0 && k < s->particles->n_species ? s->particles->species[k].name : "?");
            fprintf(po->dump, ",%.7e,%.7e,%.7e,%.7e,%.7e,%.7e\n", po->pos[3 * i],
                    po->pos[3 * i + 1], po->pos[3 * i + 2], po->mom[3 * i], po->mom[3 * i + 1],
                    po->mom[3 * i + 2]);
        }
    }
}

/* emission.csv: per surface and species, the real particles that hit it and the electrons it
 * released. */
static int particle_emission_csv(HemSolver *sv, const HemScene *s, const char *out_dir) {
    static const char *const walls[6] = {"x_min", "x_max", "y_min", "y_max", "z_min", "z_max"};
    char path[1024];
    snprintf(path, sizeof path, "%s/emission.csv", out_dir);
    FILE *f = fopen(path, "w");
    if (!f) {
        return -1;
    }
    fputs("surface,species,impacts,electrons_released\n", f);
    for (int k = 0; k < s->n_shapes + 6; ++k) {
        for (int sp = 0; sp < s->particles->n_species; ++sp) {
            double imp = 0.0, emi = 0.0;
            if (hem_solver_emission(sv, k, sp, &imp, &emi) != 0 || (imp == 0.0 && emi == 0.0)) {
                continue;
            }
            csv_name(f, k < s->n_shapes ? s->shapes[k].name : walls[k - s->n_shapes]);
            fputc(',', f);
            csv_name(f, s->particles->species[sp].name);
            fprintf(f, ",%.9e,%.9e\n", imp, emi);
        }
    }
    return fclose(f) != 0 ? -1 : 0;
}

/* Breakdown: the growth of the particle count and of the ionisation and emission rates over
 * the later half of the run (hem_breakdown_analyse), printed. */
static void particle_breakdown(const ParticleOut *po) {
    static const char *const verdicts[4] = {"unknown", "decaying", "steady", "growing"};
    static const char *const names[3] = {"particles", "ionisation rate", "emission rate"};
    double *t = (double *)malloc((size_t)po->nhist * sizeof(double));
    double *y = (double *)malloc((size_t)po->nhist * sizeof(double));
    for (int k = 0; t && y && k < 3; ++k) {
        long n = 0;
        for (long i = k ? 1 : 0; i < po->nhist; ++i) {
            const double *row = &po->hist[4 * i];
            if (k == 0) {
                y[n] = row[1];
            } else {
                const double span = row[0] - row[-4];
                if (!(span > 0.0)) {
                    continue;
                }
                y[n] = (row[1 + k] - row[1 + k - 4]) / span;
            }
            t[n++] = row[0];
        }
        HemBreakdown b;
        memset(&b, 0, sizeof b);
        if (hem_breakdown_analyse(t, y, (int)n, &b) == 0 && b.samples > 0) {
            printf("breakdown: %s %s, growth rate %.4g /s", names[k], verdicts[b.verdict & 3],
                   b.growth_rate);
            if (b.doubling_time > 0.0) {
                printf(", doubling time %.4g s", b.doubling_time);
            }
            printf(" (fit r2 %.3f over %.4g .. %.4g s)\n", b.r2, b.t0, b.t1);
        }
    }
    free(t);
    free(y);
}

/* collected.csv: final charge per object, the mean current over the run and the current over
 * the last part of it. */
static int particle_out_close(ParticleOut *po, HemSolver *sv, const HemScene *s, double dt,
                              const char *out_dir, long last_span) {
    int rc = 0;
    if (po->series) {
        rc |= fclose(po->series) != 0;
    }
    if (po->dump) {
        rc |= fclose(po->dump) != 0;
    }
    char path[1024];
    snprintf(path, sizeof path, "%s/collected.csv", out_dir);
    FILE *f = sv ? fopen(path, "w") : NULL;
    if (sv && !f) {
        rc = 1;
    }
    if (f) {
        const double t = (double)hem_solver_steps_done(sv) * dt;
        fputs("object,name,collected_charge_c,mean_current_a,final_current_a\n", f);
        for (int o = 0; o < po->nobj; ++o) {
            double q = 0.0;
            hem_solver_collected_charge(sv, o, &q);
            const double span = (double)last_span * dt;
            fprintf(f, "%d,", o);
            csv_name(f, s->shapes[o].name);
            fprintf(f, ",%.9e,%.9e,%.9e\n", q, t > 0.0 ? q / t : 0.0,
                    span > 0.0 ? (q - po->q_prev[o]) / span : 0.0);
        }
        rc |= fclose(f) != 0;
    }
    if (sv && po->see && particle_emission_csv(sv, s, out_dir) != 0) {
        rc = 1;
    }
    if (sv && po->nhist >= 3) {
        particle_breakdown(po);
    }
    free(po->hist);
    free(po->q_prev);
    free(po->pos);
    free(po->mom);
    free(po->spc);
    return rc;
}

/* A whole-number argument in [lo, hi]; on bad input, a message naming the flag and -1. */
static int arg_long(const char *cmd, const char *flag, const char *v, long lo, long hi, long *out) {
    if (hem_parse_long(v, lo, hi, out) != 0) {
        fprintf(stderr, "%s: %s needs a whole number from %ld to %ld, got '%s'\n", cmd, flag, lo,
                hi, v);
        return -1;
    }
    return 0;
}

/* A finite number argument in [lo, hi]; on bad input, a message naming the flag and -1. */
static int arg_double(const char *cmd, const char *flag, const char *v, double lo, double hi,
                      double *out) {
    if (hem_parse_double(v, lo, hi, out) != 0) {
        fprintf(stderr, "%s: %s needs a number from %g to %g, got '%s'\n", cmd, flag, lo, hi, v);
        return -1;
    }
    return 0;
}

/* --allow-outside-meshes: mesh files a document names outside its own folder load too, for
 * this command only (scene/mesh_gate.h); otherwise they are refused, by name. */
static int g_allow_outside_meshes;

static HemMeshGate *doc_gate(HemMeshGate *g) {
    memset(g, 0, sizeof *g);
    g->policy = g_allow_outside_meshes ? HEM_MESH_ALLOW : HEM_MESH_REFUSE;
    return g;
}

/* Say which outside mesh files a document loaded with --allow-outside-meshes. */
static void say_outside(const HemMeshGate *g, const char *doc) {
    if (g->n_outside > 0) {
        char list[2048];
        hem_mesh_gate_list(g, list, sizeof list);
        HEM_WARN("%s: loaded mesh files outside its folder (--allow-outside-meshes): %s", doc,
                 list);
    }
}

/* A scene file, or a project's scene (relative mesh paths from the project's folder; mesh
 * files outside it only with --allow-outside-meshes). */
static int load_scene_any(const char *path, HemScene *scene, char *err, size_t n) {
    HemMeshGate g;
    int rc;
    if (!hem_project_is_file(path)) {
        rc = hem_scene_load_json_gated(path, scene, doc_gate(&g), err, n);
    } else {
        HemProject pr;
        if (hem_project_load(path, &pr, NULL, NULL, 0, err, n) != 0) {
            return -1;
        }
        rc = hem_scene_parse_json_in_gated(pr.scene, path, scene, doc_gate(&g), err, n);
        hem_project_free(&pr);
    }
    if (rc == 0) {
        say_outside(&g, path);
    }
    return rc;
}

/* Save `scene` and the solver's state as a project at `out`; the settings and layout of the
 * project it came from (`in`, when that is one) are kept. 0, or -1. */
static int save_run_project(const char *out, const char *in, const HemScene *scene, HemSolver *sv,
                            int level, HemRecorder *rec) {
    char err[1024] = "";
    HemProject pr;
    hem_project_init(&pr);
    if (in && hem_project_is_file(in)) {
        char warn[256];
        if (hem_project_load(in, &pr, NULL, warn, sizeof warn, err, sizeof err) != 0) {
            hem_project_init(&pr);
        }
        free(pr.scene);
        pr.scene = NULL;
    }
    memset(&pr.info, 0, sizeof pr.info);
    pr.scene = hem_scene_to_json(scene);
    HemSolverInfo si;
    hem_solver_get_info(sv, &si);
    const long done = hem_solver_steps_done(sv);
    snprintf(pr.info.title, sizeof pr.info.title, "%s", scene->name);
    snprintf(pr.info.saved_by, sizeof pr.info.saved_by, "cli");
    pr.info.step = done;
    pr.info.steps = si.steps;
    pr.info.state = done >= si.steps ? HEM_PROJECT_DONE : HEM_PROJECT_PAUSED;
    pr.info.has_run = 1;
    pr.info.has_recording = rec && hem_recorder_count(rec) > 0;
    HemState st;
    hem_state_init(&st);
    cJSON *info = hem_project_run_info_new(scene);
    HemFileWriter *w = pr.scene && info && hem_solver_state_get(sv, &st, err, sizeof err) == 0
                           ? hem_project_begin(out, &pr, NULL, err, sizeof err)
                           : NULL;
    hem_file_writer_level(w, level);
    int rc = w ? 0 : -1;
    if (rc == 0) {
        rc = hem_project_put_em(w, info, &st, hem_solver_state_backend(sv), done, si.steps, err,
                                sizeof err);
    }
    if (rc == 0) {
        rc = hem_project_put_run_info(w, info, err, sizeof err);
    }
    if (rc == 0 && pr.info.has_recording) {
        rc = hem_recorder_write_solver(rec, sv, w, err, sizeof err);
    }
    if (rc == 0) {
        rc = hem_project_finish(w, &pr.info, err, sizeof err);
    } else {
        hem_file_writer_abort(w);
    }
    hem_state_free(&st);
    cJSON_Delete(info);
    hem_project_free(&pr);
    if (rc != 0) {
        HEM_FAIL("run: project not saved: %s", err[0] ? err : "out of memory");
        return -1;
    }
    HEM_INFO("run: project saved to %s at step %ld of %ld", out, done, si.steps);
    return 0;
}

/* Take the run state of project `path` back into `sv` (built from the project's scene). */
static int resume_run(const char *path, const HemScene *scene, HemSolver *sv) {
    char err[1024] = "";
    HemFile *f = hem_project_is_file(path) ? hem_file_open(path, err, sizeof err) : NULL;
    if (!f) {
        HEM_FAIL("run: --resume needs a project (.hem) with a run: %s",
                 err[0] ? err : "not a project");
        return -1;
    }
    cJSON *info = hem_project_get_run_info(f, err, sizeof err);
    HemState st;
    hem_state_init(&st);
    int rc = info ? 0 : -1;
    if (!info && !err[0]) {
        snprintf(err, sizeof err, "the project holds no run to resume");
    }
    if (rc == 0) {
        rc = hem_project_check_scene(info, scene, err, sizeof err);
    }
    if (rc == 0) {
        const int got =
            hem_project_get_em(f, info, hem_solver_state_backend(sv), &st, err, sizeof err);
        if (got == 1) {
            snprintf(err, sizeof err, "the project's run has no electromagnetic state");
        }
        rc = got == 0 ? 0 : -1;
    }
    if (rc == 0) {
        rc = hem_solver_state_set(sv, &st, err, sizeof err);
    }
    hem_state_free(&st);
    cJSON_Delete(info);
    hem_file_close(f);
    if (rc != 0) {
        HEM_FAIL("run: cannot resume: %s", err);
        return -1;
    }
    HEM_INFO("run: resumed at step %ld", hem_solver_steps_done(sv));
    return 0;
}

static int cmd_run(int argc, char **argv) {
    const char *scene_path = NULL;
    const char *out_path = "probes.csv";
    int use_cpu = 0;
    long steps_override = 0;
    const char *out_dir = ".";
    const char *fields_vti = NULL;
    long particle_dump = 0;
    long dft_decimation = -1; /* -1: as the scene says */
    int tiling = 0;           /* 0: HEM_GPU_TILING, 1: on, 2: off */
    int precision = -1;       /* -1: the scene's solver.precision */
    int gpus = 0, halo = 0;   /* 0: HEM_GPUS / HEM_HALO */
    long stop_at = 0;         /* stop after this step (the scene keeps its length) */
    const char *save_project = NULL;
    int resume = 0, level = 3;
    double autosave_min = 0.0;           /* minutes between autosaves of the project (0: none) */
    int rec_axis = -1, rec_frames = 200; /* --record: a field plane into the project */
    double rec_pos = 0.0, rec_err_e = 0.0, rec_err_h = 0.0;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
            out_path = argv[++i];
        } else if (strcmp(argv[i], "--record") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            char *end = NULL;
            rec_axis = (v[0] == 'x' || v[0] == 'y' || v[0] == 'z') && v[1] == ':' ? v[0] - 'x' : -1;
            rec_pos = rec_axis >= 0 ? strtod(v + 2, &end) : 0.0;
            if (rec_axis >= 0 && end && *end == ':') {
                const long f = strtol(end + 1, &end, 10);
                rec_frames = f >= 1 && f <= HEM_PROJECT_REC_MAX_FRAMES - 1 ? (int)f : -1;
            }
            if (rec_axis < 0 || !end || *end != '\0' || !isfinite(rec_pos) || rec_frames < 1) {
                fprintf(stderr,
                        "run: --record needs x|y|z:POSITION[:FRAMES] (position in m, "
                        "1 to %d frames)\n",
                        HEM_PROJECT_REC_MAX_FRAMES - 1);
                return 2;
            }
        } else if (strcmp(argv[i], "--record-error-e") == 0 && i + 1 < argc) {
            if (hem_parse_double(argv[++i], 0.0, 1e30, &rec_err_e) != 0) {
                fprintf(stderr, "run: --record-error-e needs a bound in V/m (0: exact)\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--record-error-h") == 0 && i + 1 < argc) {
            if (hem_parse_double(argv[++i], 0.0, 1e30, &rec_err_h) != 0) {
                fprintf(stderr, "run: --record-error-h needs a bound in A/m (0: exact)\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--stop-at") == 0 && i + 1 < argc) {
            if (arg_long("run", "--stop-at", argv[++i], 1, LONG_MAX, &stop_at) != 0) {
                return 2;
            }
        } else if (strcmp(argv[i], "--save-project") == 0 && i + 1 < argc) {
            save_project = argv[++i];
        } else if (strcmp(argv[i], "--level") == 0 && i + 1 < argc) {
            if (hem_parse_int(argv[++i], 1, 19, &level) != 0) {
                fprintf(stderr, "run: --level is 1 to 19\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--resume") == 0) {
            resume = 1;
        } else if (strcmp(argv[i], "--autosave") == 0 && i + 1 < argc) {
            if (hem_parse_double(argv[++i], 0.0, 1440.0, &autosave_min) != 0) {
                fprintf(stderr, "run: --autosave needs minutes (0 to 1440)\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--cpu") == 0) {
            use_cpu = 1;
        } else if (strcmp(argv[i], "--steps") == 0 && i + 1 < argc) {
            if (arg_long("run", "--steps", argv[++i], 1, LONG_MAX, &steps_override) != 0) {
                return 2;
            }
        } else if (strcmp(argv[i], "--out-dir") == 0 && i + 1 < argc) {
            out_dir = argv[++i];
        } else if (strcmp(argv[i], "--fields-vti") == 0 && i + 1 < argc) {
            fields_vti = argv[++i];
        } else if (strcmp(argv[i], "--particle-dump") == 0 && i + 1 < argc) {
            if (arg_long("run", "--particle-dump", argv[++i], 1, LONG_MAX, &particle_dump) != 0) {
                return 2;
            }
        } else if (strcmp(argv[i], "--gpus") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            int same = 0;
            if (strcmp(v, "all") == 0) {
                gpus = HEM_GPUS_ALL;
            } else if (strncmp(v, "same:", 5) == 0 && hem_parse_int(v + 5, 1, 16, &same) == 0) {
                gpus = -same;
            } else if (hem_parse_int(v, 1, HEM_GPUS_ALL - 1, &gpus) != 0) {
                gpus = 0;
            }
            if (gpus == 0 || gpus < -16) {
                fprintf(stderr, "run: --gpus needs a count, all or same:N\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--halo") == 0 && i + 1 < argc) {
            if (hem_parse_int(argv[++i], 1, 64, &halo) != 0) {
                fprintf(stderr, "run: --halo needs 1 to 64\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--gpu-tiling") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            if (strcmp(v, "on") == 0) {
                tiling = 1;
            } else if (strcmp(v, "off") == 0) {
                tiling = 2;
            } else {
                fprintf(stderr, "run: --gpu-tiling needs on or off\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--precision") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            if (strcmp(v, "full") == 0) {
                precision = HEM_PRECISION_FULL;
            } else if (strcmp(v, "preview") == 0) {
                precision = HEM_PRECISION_PREVIEW;
            } else {
                fprintf(stderr, "run: --precision needs full or preview\n");
                return 2;
            }
        } else if (strcmp(argv[i], "--dft-decimation") == 0 && i + 1 < argc) {
            const char *v = argv[++i];
            dft_decimation = 0;
            if (strcmp(v, "auto") != 0 &&
                hem_parse_long(v, 1, HEM_MAX_DFT_DECIMATION, &dft_decimation) != 0) {
                fprintf(stderr, "run: --dft-decimation needs auto or 1 to %d\n",
                        HEM_MAX_DFT_DECIMATION);
                return 2;
            }
        } else if (strcmp(argv[i], "--verbose") == 0) {
            hem_log_set_level(HEM_LOG_DEBUG);
        } else if (argv[i][0] != '-' && !scene_path) {
            scene_path = argv[i];
        } else {
            fprintf(stderr, "run: unknown argument '%s'\n", argv[i]);
            return 2;
        }
    }
    if (!scene_path) {
        fprintf(stderr, "run: missing scene file\n");
        return 2;
    }

    char err[2048];
    HemScene scene;
    if (load_scene_any(scene_path, &scene, err, sizeof err) != 0) {
        HEM_FAIL("scene: %s", err);
        return 1;
    }
    if (steps_override > 0) {
        scene.steps = steps_override;
    }
    if (dft_decimation >= 0) {
        scene.dft_decimation = (int)dft_decimation;
    }
    if (precision >= 0) {
        scene.field_precision = precision;
    }
    HemSolverOptions opt;
    cli_options(&opt, use_cpu);
    opt.gpu_tiling = tiling;
    opt.gpu_count = gpus;
    opt.gpu_halo = halo;
    HemSolver *sv = hem_solver_create(&scene, &opt, err, sizeof err);
    if (!sv) {
        HEM_FAIL("setup: %s", err);
        hem_scene_free(&scene);
        return 1;
    }
    HemSolverInfo info;
    hem_solver_get_info(sv, &info);
    const double nodes = (double)info.nodes[0] * info.nodes[1] * info.nodes[2];
    HEM_INFO("scene '%s': grid %dx%dx%d (%.2f M nodes), dt=%.4g s, %ld steps, %d probes",
             scene.name, info.nodes[0], info.nodes[1], info.nodes[2], nodes * 1e-6, info.dt,
             info.steps, info.n_probes);
    if (info.subcell_faces) {
        HEM_INFO("sub-cell: %u face corrections, Courant factor %.3f", info.subcell_faces,
                 info.courant);
    }
    HEM_INFO("solver: %s (%s), %.1f MiB", use_cpu ? "cpu" : "gpu", info.device,
             (double)info.gpu_bytes / (1024.0 * 1024.0));
    if (info.gpu_count > 1) {
        HEM_INFO("solver: %d GPUs, %d ghost layers", info.gpu_count, info.gpu_halo);
    }
    if (info.n_monitors || info.far_field || info.n_detectors) {
        HEM_INFO("DFT monitors: every %d step%s", info.dft_decimation,
                 info.dft_decimation == 1 ? "" : "s");
    }
    const int n_monitors = info.n_monitors;
    const int n_detectors = info.n_detectors;
    const int has_particles = hem_scene_has_particles(&scene);
    if (resume && resume_run(scene_path, &scene, sv) != 0) {
        hem_solver_destroy(sv);
        hem_scene_free(&scene);
        return 1;
    }
    const long limit = stop_at > 0 && stop_at < info.steps ? stop_at : info.steps;

    const double t0 = hem_clock_seconds();
    long next = 0;
    int rc = 0;
    if (autosave_min > 0.0 && !save_project) {
        fprintf(stderr, "run: --autosave needs --save-project (where to keep the run)\n");
        hem_solver_destroy(sv);
        hem_scene_free(&scene);
        return 2;
    }
    HemRecorder *rec = NULL;
    if (rec_axis >= 0) {
        char rerr[256] = "";
        if (!save_project) {
            fprintf(stderr, "run: --record needs --save-project (where the recording goes)\n");
            rc = 2;
        } else if (!(rec = hem_recorder_for_solver(sv, rec_axis, rec_pos, rec_frames, rec_err_e,
                                                   rec_err_h, rerr, sizeof rerr))) {
            fprintf(stderr, "run: %s\n", rerr);
            rc = 2;
        } else {
            rc = hem_recorder_capture(rec, sv) < 0 ? 1 : 0;
        }
        if (rc != 0) {
            hem_recorder_free(rec);
            hem_solver_destroy(sv);
            hem_scene_free(&scene);
            return rc;
        }
    }
    double saved_at = hem_clock_seconds();
    if (!has_particles && limit == info.steps && !resume && autosave_min <= 0.0 && !rec) {
        rc = hem_solver_run(sv, report_progress, &next) == 0 ? 0 : 1;
    } else if (!has_particles) {
        while (rc == 0 && hem_solver_steps_done(sv) < limit) {
            const long at = hem_solver_steps_done(sv);
            long n = limit - at < 1000 ? limit - at : 1000;
            if (rec) {
                /* stop at each frame's step; the worker compresses it while the run goes on */
                const long every = (long)hem_recorder_interval(rec);
                n = every - at % every < n ? every - at % every : n;
            }
            const long done = hem_solver_step(sv, n);
            rc = done < 0 ? 1 : 0;
            if (rc == 0 && rec && hem_recorder_capture(rec, sv) < 0) {
                rc = 1;
            }
            report_progress(done, info.steps, &next);
            /* autosave: the run so far, so a crash loses at most this much */
            if (rc == 0 && autosave_min > 0.0 && done < limit &&
                hem_clock_seconds() - saved_at >= 60.0 * autosave_min) {
                rc = save_run_project(save_project, scene_path, &scene, sv, level, NULL) == 0 ? 0
                                                                                              : 1;
                saved_at = hem_clock_seconds();
            }
        }
    } else {
        /* step in blocks so the particle totals can be written about 1000 times a run */
        ParticleOut po;
        rc = particle_out_open(&po, out_dir, &scene, particle_dump) == 0 ? 0 : 1;
        long every = info.steps / 1000 > 0 ? info.steps / 1000 : 1;
        if (particle_dump > 0 && particle_dump < every) {
            every = particle_dump;
        }
        long last_span = 0;
        if (rc == 0) {
            particle_out_row(&po, sv, &scene, info.dt);
        }
        while (rc == 0 && hem_solver_steps_done(sv) < limit) {
            const long before = hem_solver_steps_done(sv);
            long n = every - before % every;
            if (n > limit - before) {
                n = limit - before;
            }
            if (particle_dump > 0) {
                const long to_dump = particle_dump - before % particle_dump;
                n = to_dump < n ? to_dump : n;
            }
            for (int o = 0; o < po.nobj; ++o) {
                hem_solver_collected_charge(sv, o, &po.q_prev[o]);
            }
            const long done = hem_solver_step(sv, n);
            if (done < 0) {
                rc = 1;
                break;
            }
            last_span = done - before;
            if (rec && hem_recorder_capture(rec, sv) < 0) {
                rc = 1;
                break;
            }
            particle_out_row(&po, sv, &scene, info.dt);
            report_progress(done, info.steps, &next);
        }
        if (particle_out_close(&po, rc == 0 ? sv : NULL, &scene, info.dt, out_dir, last_span) !=
                0 &&
            rc == 0) {
            HEM_FAIL("run: cannot write the particle files in %s", out_dir);
            rc = 1;
        }
        if (rc == 0) {
            HEM_INFO("run: wrote %s/particles.csv and %s/collected.csv%s", out_dir, out_dir,
                     particle_dump > 0 ? " and particle_dump.csv" : "");
        }
    }
    if (rc == 0 && save_project &&
        save_run_project(save_project, scene_path, &scene, sv, level, rec) != 0) {
        rc = 1;
    }
    hem_recorder_free(rec);
    hem_scene_free(&scene);
    const double elapsed = hem_clock_seconds() - t0;
    if (rc != 0) {
        HEM_FAIL("run: %s", hem_solver_error(sv));
    } else {
        const double rate = nodes * (double)info.steps / (elapsed > 0 ? elapsed : 1e-9);
        HEM_INFO("run: done in %.2f s (%.1f Mcell-updates/s, %s)", elapsed, rate * 1e-6,
                 use_cpu ? "cpu" : "gpu");
    }
    char path[1024];
    if (rc == 0 && info.n_probes) {
        rc = hem_solver_write_probes_csv(sv, out_path) == 0 ? 0 : 1;
        if (rc == 0) {
            HEM_INFO("run: wrote %s", out_path);
        }
    }
    if (rc == 0 && info.far_field) {
        snprintf(path, sizeof path, "%s/farfield.csv", out_dir);
        rc = hem_solver_write_far_field_csv(sv, path) == 0 ? 0 : 1;
        if (rc == 0) {
            HEM_INFO("run: wrote %s", path);
        }
    }
    for (int m = 0; m < n_monitors && rc == 0; ++m) {
        HemMonitorInfo mi;
        hem_solver_monitor_info(sv, m, &mi);
        char file[64];
        file_safe(mi.name, file, sizeof file);
        snprintf(path, sizeof path, "%s/%s.vti", out_dir, file);
        rc = hem_solver_write_monitor_vti(sv, m, path) == 0 ? 0 : 1;
        if (rc == 0) {
            HEM_INFO("run: wrote %s", path);
        }
    }
    for (int d = 0; d < n_detectors && rc == 0; ++d) {
        HemDetectorInfo di;
        if (hem_solver_detector_info(sv, d, &di) != 0) {
            rc = 1;
            break;
        }
        char file[64];
        file_safe(di.name, file, sizeof file);
        snprintf(path, sizeof path, "%s/photons_%s.csv", out_dir, file);
        rc = hem_solver_write_photons_csv(sv, d, path) == 0 ? 0 : 1;
        if (rc == 0) {
            HEM_INFO("run: wrote %s (%ld photons at %.4g GHz, %.3e photons/Hz)", path, di.photons,
                     di.frequency * 1e-9, di.photons_per_hz);
        }
    }
    if (rc == 0 && fields_vti) {
        rc = hem_solver_write_fields_vti(sv, fields_vti) == 0 ? 0 : 1;
        if (rc == 0) {
            HEM_INFO("run: wrote %s", fields_vti);
        }
    }
    if (rc != 0 && hem_solver_error(sv)[0]) {
        HEM_FAIL("run: %s", hem_solver_error(sv));
    }
    hem_solver_destroy(sv);
    return rc;
}

static int sweep_progress(long done, long total, void *user) {
    (void)user;
    HEM_INFO("sparams: %ld / %ld ports", done, total);
    return 0;
}

/* S-parameter sweep: one run per port, Touchstone + CSV output. */
static int cmd_sparams(int argc, char **argv) {
    const char *scene_path = NULL, *out_dir = ".";
    int use_cpu = 0;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--cpu") == 0) {
            use_cpu = 1;
        } else if (strcmp(argv[i], "--out-dir") == 0 && i + 1 < argc) {
            out_dir = argv[++i];
        } else if (argv[i][0] != '-' && !scene_path) {
            scene_path = argv[i];
        } else {
            fprintf(stderr, "sparams: unknown argument '%s'\n", argv[i]);
            return 2;
        }
    }
    if (!scene_path) {
        fprintf(stderr, "sparams: missing scene file\n");
        return 2;
    }
    char err[2048];
    HemScene scene;
    if (load_scene_any(scene_path, &scene, err, sizeof err) != 0) {
        HEM_FAIL("scene: %s", err);
        return 1;
    }
    HemSolverOptions opt;
    cli_options(&opt, use_cpu);
    const double t0 = hem_clock_seconds();
    HemSParamResult *sp = hem_sparams_run(&scene, &opt, sweep_progress, NULL, err, sizeof err);
    hem_scene_free(&scene);
    if (!sp) {
        HEM_FAIL("sparams: %s", err);
        return 1;
    }
    const int np = hem_sparams_port_count(sp);
    HEM_INFO("sparams: %d ports x %d frequencies in %.2f s", np, hem_sparams_freq_count(sp),
             hem_clock_seconds() - t0);
    int rc = 0;
    char path[1024];
    snprintf(path, sizeof path, "%s/sparams.s%dp", out_dir, np);
    const int w = hem_sparams_write_touchstone(sp, path);
    if (w == 0) {
        HEM_INFO("sparams: wrote %s", path);
    } else {
        HEM_FAIL("sparams: cannot write %s", path);
        rc = 1;
    }
    snprintf(path, sizeof path, "%s/sparams.csv", out_dir);
    if (hem_sparams_write_csv(sp, path) == 0) {
        HEM_INFO("sparams: wrote %s", path);
    } else {
        HEM_FAIL("sparams: cannot write %s", path);
        rc = 1;
    }
    hem_sparams_destroy(sp);
    return rc;
}

/* ------------------------------------------------------------------ world */

#define CLI_MAX_PROBES 64

typedef struct CliProbe {
    char field[128];
    double at[3];
    int index;
} CliProbe;

static char *read_text(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        return NULL;
    }
    char *buf = NULL;
    size_t len = 0, cap = 0;
    for (;;) {
        if (len + 4096 + 1 > cap) {
            cap = cap ? 2 * cap : 65536;
            char *nb = (char *)realloc(buf, cap);
            if (!nb) {
                free(buf);
                (void)fclose(f); /* read only */
                return NULL;
            }
            buf = nb;
        }
        const size_t got = fread(buf + len, 1, 4096, f);
        len += got;
        if (got < 4096) {
            break;
        }
    }
    (void)fclose(f); /* read only */
    buf[len] = '\0';
    return buf;
}

/* The scene text of a scene file or of a project (.hem; its scene.json), malloc'd. */
static char *read_scene_text(const char *path) {
    if (!hem_project_is_file(path)) {
        return read_text(path);
    }
    HemProject pr;
    char err[512];
    if (hem_project_load(path, &pr, NULL, NULL, 0, err, sizeof err) != 0) {
        HEM_FAIL("%s: %s", path, err);
        return NULL;
    }
    char *text = pr.scene;
    pr.scene = NULL;
    hem_project_free(&pr);
    return text;
}

/* Set path = value in the scene text (replaced); 0 on success. */
static int set_path(char **json, const char *path, const char *value) {
    char err[512] = "";
    char *next = hem_scene_json_set(*json, path, value, err, sizeof err);
    if (!next) {
        fprintf(stderr, "world: --set %s: %s\n", path, err);
        return -1;
    }
    free(*json);
    *json = next;
    return 0;
}

/* key=value on every heat module of the scene. */
static int set_heat(char **json, const char *kv) {
    const char *eq = strchr(kv, '=');
    if (!eq || eq == kv) {
        fprintf(stderr, "world: --heat needs KEY=VALUE\n");
        return -1;
    }
    char key[128];
    snprintf(key, sizeof key, "%.*s", (int)(eq - kv), kv);
    HemScene s;
    char err[512] = "";
    if (hem_scene_parse_json(*json, &s, err, sizeof err) != 0) {
        fprintf(stderr, "world: %s\n", err);
        return -1;
    }
    int n = 0, rc = 0;
    for (int i = 0; s.world && rc == 0 && i < s.world->n_physics; ++i) {
        if (strcmp(s.world->physics[i].kind, "heat") == 0) {
            char path[256];
            snprintf(path, sizeof path, "physics/%s/%s", s.world->physics[i].name, key);
            rc = set_path(json, path, eq + 1);
            ++n;
        }
    }
    hem_scene_free(&s);
    if (rc == 0 && n == 0) {
        fprintf(stderr, "world: --heat: the scene has no heat module\n");
        rc = -1;
    }
    return rc;
}

/* key=value on every acoustics module of the scene. */
static int set_acoustics(char **json, const char *kv) {
    const char *eq = strchr(kv, '=');
    if (!eq || eq == kv) {
        fprintf(stderr, "world: --acoustics needs KEY=VALUE\n");
        return -1;
    }
    char key[128];
    snprintf(key, sizeof key, "%.*s", (int)(eq - kv), kv);
    HemScene s;
    char err[512] = "";
    if (hem_scene_parse_json(*json, &s, err, sizeof err) != 0) {
        fprintf(stderr, "world: %s\n", err);
        return -1;
    }
    int n = 0, rc = 0;
    for (int i = 0; s.world && rc == 0 && i < s.world->n_physics; ++i) {
        if (strcmp(s.world->physics[i].kind, "acoustics") == 0) {
            char path[256];
            snprintf(path, sizeof path, "physics/%s/%s", s.world->physics[i].name, key);
            rc = set_path(json, path, eq + 1);
            ++n;
        }
    }
    hem_scene_free(&s);
    if (rc == 0 && n == 0) {
        fprintf(stderr, "world: --acoustics: the scene has no acoustics module\n");
        rc = -1;
    }
    return rc;
}

/* key=value on every fluid module of the scene. */
static int set_fluid(char **json, const char *kv) {
    const char *eq = strchr(kv, '=');
    if (!eq || eq == kv) {
        fprintf(stderr, "world: --fluid needs KEY=VALUE\n");
        return -1;
    }
    char key[128];
    snprintf(key, sizeof key, "%.*s", (int)(eq - kv), kv);
    HemScene s;
    char err[512] = "";
    if (hem_scene_parse_json(*json, &s, err, sizeof err) != 0) {
        fprintf(stderr, "world: %s\n", err);
        return -1;
    }
    int n = 0, rc = 0;
    for (int i = 0; s.world && rc == 0 && i < s.world->n_physics; ++i) {
        if (strcmp(s.world->physics[i].kind, "fluid") == 0) {
            char path[256];
            snprintf(path, sizeof path, "physics/%s/%s", s.world->physics[i].name, key);
            rc = set_path(json, path, eq + 1);
            ++n;
        }
    }
    hem_scene_free(&s);
    if (rc == 0 && n == 0) {
        fprintf(stderr, "world: --fluid: the scene has no fluid module\n");
        rc = -1;
    }
    return rc;
}

/* key=value on every structures module of the scene. */
static int set_struct(char **json, const char *kv) {
    const char *eq = strchr(kv, '=');
    if (!eq || eq == kv) {
        fprintf(stderr, "world: --struct needs KEY=VALUE\n");
        return -1;
    }
    char key[128];
    snprintf(key, sizeof key, "%.*s", (int)(eq - kv), kv);
    HemScene s;
    char err[512] = "";
    if (hem_scene_parse_json(*json, &s, err, sizeof err) != 0) {
        fprintf(stderr, "world: %s\n", err);
        return -1;
    }
    int n = 0, rc = 0;
    for (int i = 0; s.world && rc == 0 && i < s.world->n_physics; ++i) {
        if (strcmp(s.world->physics[i].kind, "struct") == 0) {
            char path[256];
            snprintf(path, sizeof path, "physics/%s/%s", s.world->physics[i].name, key);
            rc = set_path(json, path, eq + 1);
            ++n;
        }
    }
    hem_scene_free(&s);
    if (rc == 0 && n == 0) {
        fprintf(stderr, "world: --struct: the scene has no structures module\n");
        rc = -1;
    }
    return rc;
}

/* key=value on every particle module of the scene. */
static int set_lagrangian(char **json, const char *kv) {
    const char *eq = strchr(kv, '=');
    if (!eq || eq == kv) {
        fprintf(stderr, "world: --lagrangian needs KEY=VALUE\n");
        return -1;
    }
    char key[128];
    snprintf(key, sizeof key, "%.*s", (int)(eq - kv), kv);
    HemScene s;
    char err[512] = "";
    if (hem_scene_parse_json(*json, &s, err, sizeof err) != 0) {
        fprintf(stderr, "world: %s\n", err);
        return -1;
    }
    int n = 0, rc = 0;
    for (int i = 0; s.world && rc == 0 && i < s.world->n_physics; ++i) {
        if (strcmp(s.world->physics[i].kind, "lagrangian") == 0) {
            char path[256];
            snprintf(path, sizeof path, "physics/%s/%s", s.world->physics[i].name, key);
            rc = set_path(json, path, eq + 1);
            ++n;
        }
    }
    hem_scene_free(&s);
    if (rc == 0 && n == 0) {
        fprintf(stderr, "world: --lagrangian: the scene has no particle module\n");
        rc = -1;
    }
    return rc;
}

/* A report of every structures module, and with probes_csv their probes' series. */
/* A report of every particle module, and with csv the particles each holds. */
static int lagrangian_outputs(HemWorld *w, const char *csv) {
    FILE *f = NULL;
    int rc = 0;
    for (int m = 0; rc == 0 && m < hem_world_module_count(w); ++m) {
        const char *name = NULL;
        void *st = pt_world_module(w, m, &name);
        PtReport rep;
        if (!st || pt_module_report(st, &rep) != 0) {
            continue;
        }
        HEM_INFO("particles '%s' (%s): t %.6g s, %ld steps; held %ld, injected %ld, removed %ld, "
                 "dropped %ld; mass %.6g kg; kinetic %.6g J, potential %.6g J; %d frames",
                 name, rep.on_gpu ? "gpu" : "cpu", rep.time, rep.steps, rep.held, rep.injected,
                 rep.removed, rep.dropped, rep.mass, rep.kinetic, rep.potential, rep.frames);
        if (rep.has_sph) {
            HEM_INFO("particles '%s' SPH: h %.6g m, sound speed %.6g m/s, sub-step %.6g s (%ld per "
                     "step); max speed %.6g m/s (Mach %.4f), density error %.4g, pressure %.6g to "
                     "%.6g Pa",
                     name, rep.sph_h, rep.sph_c0, rep.sph_dt, rep.sph_substeps, rep.sph_max_speed,
                     rep.sph_mach, rep.sph_density_error, rep.sph_pressure_min,
                     rep.sph_pressure_max);
        }
        if (rep.two_way) {
            HEM_INFO("particles '%s': drag on the carrier %.6g %.6g %.6g N (last window), "
                     "impulse so far %.6g %.6g %.6g N s",
                     name, rep.carrier_force[0], rep.carrier_force[1], rep.carrier_force[2],
                     rep.carrier_impulse[0], rep.carrier_impulse[1], rep.carrier_impulse[2]);
        }
        if (rep.mpm_held > 0) {
            HEM_INFO("particles '%s' mpm: %ld points, step %.4g s (elastic limit %.4g s), CFL "
                     "%.3g; plastic strain max %.4g mean %.4g; von Mises stress max %.4g Pa "
                     "mean %.4g Pa; J %.4g to %.4g",
                     name, rep.mpm_held, rep.dt, rep.dt_wave, rep.cfl, rep.plastic_max,
                     rep.plastic_mean, rep.mises_max, rep.mises_mean, rep.J_min, rep.J_max);
        }
        if (rep.has_dem) {
            HEM_INFO("particles '%s': grains: %ld sub-steps of %.6g s (contact %.6g s, Rayleigh "
                     "%.6g s, impact %.6g m/s); %.6g contacts, %.6g with walls, coordination "
                     "%.4g, largest overlap %.4g of a diameter",
                     name, rep.dem_substeps, rep.dem_dt, rep.dem_contact_time,
                     rep.dem_rayleigh_time, rep.dem_impact_speed, rep.dem_contacts,
                     rep.dem_wall_contacts, rep.dem_coordination, rep.dem_max_overlap);
            HEM_INFO("particles '%s': grains' energy: rotational %.6g J, elastic %.6g J, lost to "
                     "damping %.6g J, to friction %.6g J, drag work %.6g J; budget residual "
                     "%.6g J",
                     name, rep.rotational, rep.elastic, rep.loss_damping, rep.loss_friction,
                     rep.drag_work, rep.budget_residual);
        }
        if (!csv) {
            continue;
        }
        if (!f) {
            f = fopen(csv, "w");
            if (!f) {
                HEM_FAIL("world: cannot write %s", csv);
                return -1;
            }
            fprintf(f, "module,id,species,x,y,z,vx,vy,vz,density,pressure,radius,wx,wy,wz\n");
        }
        const PtStore *s = pt_module_store(st);
        const PtConfig *cfg = pt_module_config(st);
        const double *o = pt_module_origin(st);
        const size_t cap = s ? (size_t)s->cap : 0;
        for (long i = 0; s && i < s->n; ++i) {
            /* SPH density and pressure, grains' radius and angular velocity (0 for others) */
            const size_t q = (size_t)i;
            const double rr = s->dem ? s->dem[q] : 0.0, wx = s->dem ? s->dem[cap + q] : 0.0,
                         wy = s->dem ? s->dem[2 * cap + q] : 0.0,
                         wz = s->dem ? s->dem[3 * cap + q] : 0.0;
            fprintf(f, "%s,%u,%s,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g,%.9g\n",
                    name, s->id[i], cfg->species[s->sp[i] % PT_MAX_SPECIES].name, o[0] + s->x[i],
                    o[1] + s->x[cap + q], o[2] + s->x[2 * cap + q], s->v[i], s->v[cap + q],
                    s->v[2 * cap + q], s->rho ? (double)s->rho[i] : 0.0,
                    s->p ? (double)s->p[i] : 0.0, rr, wx, wy, wz);
        }
    }
    if (f) {
        rc = fclose(f) == 0 ? 0 : -1;
        if (rc == 0) {
            HEM_INFO("world: wrote %s", csv);
        }
    }
    return rc;
}

static int struct_outputs(HemWorld *w, const char *probes_csv) {
    static const char *const analysis[] = {"dynamic", "static", "modal"};
    int nmods = 0;
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        const char *name = NULL;
        void *st = sm_world_module(w, m, &name);
        SmReport rep;
        memset(&rep, 0, sizeof rep);
        if (!st || sm_module_report(st, &rep) != 0) {
            continue;
        }
        ++nmods;
        const SmConfig *cfg = sm_module_config(st);
        printf("struct %s: %s analysis on the %s, %d solid cells; largest displacement %.5g m, "
               "von Mises %.5g Pa\n",
               name, analysis[rep.analysis], rep.on_gpu ? "GPU" : "CPU", rep.active, rep.u_max,
               rep.vm_max);
        if (rep.analysis == SM_DYNAMIC) {
            printf("  %ld steps of %.4g s; P waves up to %.6g m/s, S waves from %.6g m/s; "
                   "energy stored %.4g J, put in %.4g J, lost %.4g J\n",
                   rep.steps, rep.dt, rep.cp_max, rep.cs_min, rep.energy_stored, rep.energy_in,
                   rep.energy_lost);
        } else if (rep.analysis == SM_STATIC) {
            printf("  %ld solves, the last %d conjugate-gradient iterations to a residual of "
                   "%.3g\n",
                   rep.steps, rep.iterations, rep.residual);
        }
        if (rep.analysis == SM_STATIC) {
            printf("  energy stored %.6g J, work in %.6g J, difference %.3g J\n", rep.energy_stored,
                   rep.energy_in, rep.energy_lost);
        }
        const SmModes *md = rep.analysis == SM_MODAL ? sm_module_modes(st) : NULL;
        if (md) {
            if (md->direct) {
                printf("  %d modes after %d subspace iterations (%s), solves by a banded "
                       "Cholesky factorisation\n",
                       md->count, md->iterations, md->converged ? "converged" : "not converged");
            } else {
                printf("  %d modes after %d subspace iterations (%s), %ld conjugate-gradient "
                       "iterations\n",
                       md->count, md->iterations, md->converged ? "converged" : "not converged",
                       md->cg_iterations);
            }
        }
        for (int i = 0; md && i < md->count; ++i) {
            const double *em = md->effective_mass + 3 * i;
            printf("  mode %2d: %12.6g Hz; effective mass x %.4g, y %.4g, z %.4g kg\n", i + 1,
                   md->freq[i], em[0], em[1], em[2]);
        }
        if (!probes_csv || !cfg || cfg->nprobe == 0 || rep.analysis != SM_DYNAMIC) {
            continue;
        }
        char path[1024];
        if (nmods == 1) {
            snprintf(path, sizeof path, "%s", probes_csv);
        } else {
            snprintf(path, sizeof path, "%s_%s", name, probes_csv);
        }
        FILE *f = fopen(path, "w");
        if (!f) {
            HEM_FAIL("world: cannot write %s", path);
            return -1;
        }
        static const char *const col[6] = {"vx_m_s", "vy_m_s", "vz_m_s", "ux_m", "uy_m", "uz_m"};
        fprintf(f, "time_s");
        size_t len = 0;
        double dt = 0.0;
        for (int i = 0; i < cfg->nprobe; ++i) {
            size_t n = 0;
            sm_module_probe_series(st, i, &n, &dt);
            len = n > len ? n : len;
            for (int k = 0; k < 6; ++k) {
                fprintf(f, ",%s.%s_%s", name, cfg->probe[i].name, col[k]);
            }
        }
        fprintf(f, "\n");
        for (size_t k = 0; k < len; ++k) {
            fprintf(f, "%.9g", (double)(k + 1) * dt);
            for (int i = 0; i < cfg->nprobe; ++i) {
                size_t n = 0;
                const double *s = sm_module_probe_series(st, i, &n, NULL);
                for (int c = 0; c < 6; ++c) {
                    if (k < n) {
                        fprintf(f, ",%.9g", s[6 * k + (size_t)c]);
                    } else {
                        fprintf(f, ",");
                    }
                }
            }
            fprintf(f, "\n");
        }
        if (fclose(f) != 0) {
            HEM_FAIL("world: could not finish writing %s", path);
            return -1;
        }
        HEM_INFO("world: wrote %s", path);
    }
    return 0;
}

/* A report of every fluid module, and with series_csv their probes and forces. */
static int fluid_outputs(HemWorld *w, const char *series_csv) {
    int nmods = 0;
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        const char *name = NULL;
        void *st = fl_world_module(w, m, &name);
        FlReport rep;
        memset(&rep, 0, sizeof rep);
        if (!st || fl_module_report(st, &rep) != 0) {
            continue;
        }
        ++nmods;
        const FlConfig *cfg = fl_module_config(st);
        printf("fluid %s: %s, %d fluid cells, %ld steps of %.4g s; tau %.4f, Re %.4g, Mach %.3f "
               "(%.4g m/s); mass %.6g kg (%.3g kg in); kinetic energy %.4g J, compression "
               "%.4g J, put in %.4g J, dissipated %.4g J\n",
               name, rep.on_gpu ? "GPU" : "CPU", rep.active, rep.steps, rep.dt, rep.tau,
               rep.reynolds, rep.mach_max, rep.u_max, rep.mass, rep.mass_inflow, rep.kinetic_energy,
               rep.compression_energy, rep.energy_in, rep.dissipated);
        if (cfg && cfg->thermal != FL_THERMAL_NONE) {
            printf("  heat: %.3f to %.3f K (mean %.3f K); %.4g W into bodies, %.4g J so far\n",
                   rep.t_min, rep.t_max, rep.t_mean, rep.heat_to_walls, rep.heat_to_walls_total);
        }
        for (int k = 0; k < rep.nforce; ++k) {
            const FlForceReport *f = &rep.force[k];
            printf("  force %s: (%.5g, %.5g, %.5g) N, mean (%.5g, %.5g, %.5g) N; Cd %.4f, Cl "
                   "%.4f, St %.4f\n",
                   f->name, f->force[0], f->force[1], f->force[2], f->mean[0], f->mean[1],
                   f->mean[2], f->cd, f->cl, f->strouhal);
        }
        for (int k = 0; k < rep.nplane; ++k) {
            const FlPlaneReport *p = &rep.plane[k];
            printf("  plane %s: %.5g m^3/s, %.5g kg/s, mean %.5g m/s, %.5g Pa\n", p->name, p->flow,
                   p->mass_flow, p->mean_velocity, p->mean_pressure);
        }
        if (!series_csv || !cfg || (cfg->nprobe == 0 && cfg->nforce == 0)) {
            continue;
        }
        char path[1024];
        if (nmods == 1) {
            snprintf(path, sizeof path, "%s", series_csv);
        } else {
            snprintf(path, sizeof path, "%s_%s", name, series_csv);
        }
        FILE *f = fopen(path, "w");
        if (!f) {
            HEM_FAIL("world: cannot write %s", path);
            return -1;
        }
        fprintf(f, "time_s");
        for (int i = 0; i < cfg->nprobe; ++i) {
            fprintf(f, ",%s.%s_ux,%s.%s_uy,%s.%s_uz,%s.%s_p_Pa", name, cfg->probe[i].name, name,
                    cfg->probe[i].name, name, cfg->probe[i].name, name, cfg->probe[i].name);
        }
        for (int i = 0; i < cfg->nforce; ++i) {
            fprintf(f, ",%s.%s_Fx_N,%s.%s_Fy_N,%s.%s_Fz_N", name, cfg->force[i].name, name,
                    cfg->force[i].name, name, cfg->force[i].name);
        }
        fprintf(f, "\n");
        size_t nt = 0, np = 0, nf = 0;
        const double *t = fl_module_sample_times(st, &nt);
        const double *ps = cfg->nprobe ? fl_module_probe_series(st, 0, &np) : NULL;
        const double *fs = cfg->nforce ? fl_module_force_series(st, 0, &nf) : NULL;
        for (size_t k = 0; t && k < nt; ++k) {
            fprintf(f, "%.9g", t[k]);
            for (size_t i = 0; ps && i < 4u * (size_t)cfg->nprobe; ++i) {
                fprintf(f, ",%.9g", ps[k * 4u * (size_t)cfg->nprobe + i]);
            }
            for (size_t i = 0; fs && i < 3u * (size_t)cfg->nforce; ++i) {
                fprintf(f, ",%.9g", fs[k * 3u * (size_t)cfg->nforce + i]);
            }
            fprintf(f, "\n");
        }
        if (fclose(f) != 0) {
            HEM_FAIL("world: could not finish writing %s", path);
            return -1;
        }
        HEM_INFO("world: wrote %s", path);
    }
    return 0;
}

/* What hem-cli world writes and prints for acoustics modules after the run. */
#define CLI_MAX_WAVS 16
typedef struct CliAcoustics {
    const char *probes_csv, *room, *dry;
    int fraction;
    double rate;
    const char *wav[CLI_MAX_WAVS][2]; /* probe, file */
    char wav_probe[CLI_MAX_WAVS][64];
    int nwav;
} CliAcoustics;

static void print_room(const char *label, const AcRoomMetrics *m) {
    printf("  %-9s EDT %7.3f s  T20 %7.3f s  T30 %7.3f s  C50 %6.2f dB  C80 %6.2f dB  D50 %5.3f  "
           "Ts %6.1f ms\n",
           label, m->edt, m->t20, m->t30, m->c50, m->c80, m->d50, 1e3 * m->ts);
}

static int acoustics_outputs(HemWorld *w, const CliAcoustics *ac) {
    int rc = 0, found_room = !ac->room, nmods = 0;
    int found_wav[CLI_MAX_WAVS] = {0};
    for (int m = 0; rc == 0 && m < hem_world_module_count(w); ++m) {
        const char *name = NULL;
        void *st = ac_world_module(w, m, &name);
        AcReport rep;
        memset(&rep, 0, sizeof rep);
        if (!st || ac_module_report(st, &rep) != 0) {
            continue;
        }
        ++nmods;
        const AcConfig *cfg = ac_module_config(st);
        printf("acoustics %s: %s, %d cells, %ld steps of %.4g s (%.0f samples/s); sound %.2f to "
               "%.2f m/s; energy stored %.4g J, put in %.4g J, lost %.4g J\n",
               name, rep.on_gpu ? "GPU" : "CPU", rep.active, rep.steps, rep.dt, 1.0 / rep.dt,
               rep.c_min, rep.c_max, rep.energy_stored, rep.energy_in, rep.energy_lost);
        if (ac->probes_csv && cfg->nprobe > 0) {
            char path[1024];
            if (nmods == 1) {
                snprintf(path, sizeof path, "%s", ac->probes_csv);
            } else {
                snprintf(path, sizeof path, "%s_%s", name, ac->probes_csv);
            }
            FILE *f = fopen(path, "w");
            if (!f) {
                HEM_FAIL("world: cannot write %s", path);
                rc = -1;
                break;
            }
            fprintf(f, "time_s");
            size_t len = 0;
            double dt = 0.0;
            for (int i = 0; i < cfg->nprobe; ++i) {
                size_t n = 0;
                ac_module_probe_series(st, i, &n, &dt);
                len = n > len ? n : len;
                fprintf(f, ",%s.%s_Pa", name, cfg->probe[i].name);
            }
            fprintf(f, "\n");
            for (size_t k = 0; k < len; ++k) {
                fprintf(f, "%.9g", (double)(k + 1) * dt);
                for (int i = 0; i < cfg->nprobe; ++i) {
                    size_t n = 0;
                    const double *s = ac_module_probe_series(st, i, &n, NULL);
                    if (k < n) {
                        fprintf(f, ",%.9g", s[k]);
                    } else {
                        fprintf(f, ",");
                    }
                }
                fprintf(f, "\n");
            }
            if (fclose(f) != 0) {
                HEM_FAIL("world: could not finish writing %s", path);
                rc = -1;
            } else {
                HEM_INFO("world: wrote %s", path);
            }
        }
        const int room = ac->room ? ac_module_probe_find(st, ac->room) : -1;
        if (room >= 0) {
            found_room = 1;
            size_t n = 0;
            double dt = 0.0;
            const double *s = ac_module_probe_series(st, room, &n, &dt);
            AcRoomMetrics mt;
            printf("room acoustics at %s.%s (ISO 3382-1):\n", name, ac->room);
            if (ac_room_metrics(s, n, dt, 0.0, 1, &mt) == 0) {
                print_room("broadband", &mt);
            }
            /* bands by an integer index (FLP30-C) */
            const double fc0 = ac->fraction == 3 ? 50.0 : 63.0;
            const double ratio = ac->fraction == 3 ? pow(2.0, 1.0 / 3.0) : 2.0;
            for (int band = 0; fc0 * pow(ratio, band) < 10000.0; ++band) {
                const double fc = fc0 * pow(ratio, band);
                char label[32];
                snprintf(label, sizeof label, "%.0f Hz", fc);
                if (ac_room_metrics(s, n, dt, fc, ac->fraction, &mt) == 0) {
                    print_room(label, &mt);
                }
            }
        }
        for (int k = 0; rc == 0 && k < ac->nwav; ++k) {
            const int pi = ac_module_probe_find(st, ac->wav[k][0]);
            if (pi < 0) {
                continue;
            }
            found_wav[k] = 1;
            float *dry = NULL;
            size_t dry_n = 0;
            double dry_rate = 0.0;
            char err[512] = "";
            if (ac->dry && ac_wav_read(ac->dry, 0, &dry, &dry_n, &dry_rate, err, sizeof err) != 0) {
                HEM_FAIL("world: %s", err);
                rc = -1;
                break;
            }
            size_t n = 0, ny = 0;
            double dt = 0.0, *y = NULL;
            const double *s = ac_module_probe_series(st, pi, &n, &dt);
            if (n == 0 || ac_auralise(s, n, dt, ac->rate, dry, dry_n, dry_rate, &y, &ny, err,
                                      sizeof err) != 0) {
                HEM_FAIL("world: --ac-wav %s: %s", ac->wav[k][0], n ? err : "no samples");
                rc = -1;
            } else {
                double peak = 0.0;
                for (size_t i = 0; i < ny; ++i) {
                    peak = fmax(peak, fabs(y[i]));
                }
                float *out = (float *)malloc((ny ? ny : 1) * sizeof(float));
                for (size_t i = 0; out && i < ny; ++i) {
                    out[i] = (float)(peak > 0.0 ? 0.891 * y[i] / peak : 0.0);
                }
                if (!out ||
                    ac_wav_write(ac->wav[k][1], out, ny, 1, ac->rate, 0, err, sizeof err) != 0) {
                    HEM_FAIL("world: %s", out ? err : "out of memory");
                    rc = -1;
                } else {
                    HEM_INFO("world: wrote %s (%.2f s at %.0f Hz, peak %.4g Pa at -1 dBFS)",
                             ac->wav[k][1], (double)ny / ac->rate, ac->rate, peak);
                }
                free(out);
            }
            free(y);
            free(dry);
        }
    }
    if (rc == 0 && !found_room) {
        HEM_FAIL("world: --ac-room: no acoustics probe '%s'", ac->room);
        rc = -1;
    }
    for (int k = 0; rc == 0 && k < ac->nwav; ++k) {
        if (!found_wav[k]) {
            HEM_FAIL("world: --ac-wav: no acoustics probe '%s'", ac->wav[k][0]);
            rc = -1;
        }
    }
    return rc;
}

static int parse_probe(const char *arg, CliProbe *p) {
    const char *at = strchr(arg, '@');
    if (!at || at == arg || (size_t)(at - arg) >= sizeof p->field) {
        return -1;
    }
    snprintf(p->field, sizeof p->field, "%.*s", (int)(at - arg), arg);
    return hem_parse_doubles(at + 1, ',', -1e30, 1e30, p->at, 3, 3) == 3 ? 0 : -1;
}

static void print_budget(HemWorld *w) {
    double in = 0.0, lost = 0.0, stored = 0.0;
    for (int m = 0; m < hem_world_module_count(w); ++m) {
        HemModuleStats st;
        hem_world_module_stats(w, m, &st);
        printf("  %-16s stored %.6g J, in %.6g J, out %.6g J, lost %.6g J, %ld steps\n",
               hem_world_module_name(w, m), st.energy_stored, st.energy_in, st.energy_out,
               st.energy_lost, st.steps);
        in += st.energy_in;
        lost += st.energy_lost;
        stored += st.energy_stored;
    }
    printf("  balance (in - lost - stored): %.3g J\n", in - lost - stored);
    for (int c = 0; c < hem_world_coupling_count(w); ++c) {
        HemCouplingEnergy e;
        if (hem_world_coupling_energy(w, c, &e) != 0) {
            continue;
        }
        if (e.carries_energy) {
            printf("  coupling %s -> %s (%s): sent %.6g J, received %.6g J\n", e.from, e.to,
                   e.quantity, e.sent, e.received);
        } else {
            printf("  coupling %s -> %s (%s): %s, no energy\n", e.from, e.to, e.quantity,
                   e.environment ? "from the environment" : "a state");
        }
    }
    HemWorldEnergy we;
    if (hem_world_energy(w, &we) == 0 && we.energy_couplings) {
        printf("  energy no coupling accounts for: %.3g J of %.6g J moved\n", we.unaccounted,
               we.sent);
    }
}

static void print_fields(HemWorld *w) {
    for (int f = 0; f < hem_world_field_count(w); ++f) {
        HemFieldInfo fi;
        hem_world_field_info(w, f, &fi);
        const float *d = hem_world_field_data(w, f);
        if (!fi.provided || !d || fi.values == 0) {
            continue;
        }
        double lo = d[0], hi = d[0], sum = 0.0;
        for (size_t i = 0; i < fi.values; ++i) {
            lo = fmin(lo, d[i]);
            hi = fmax(hi, d[i]);
            sum += d[i];
        }
        const double k = hem_world_field_si_factor(w, f);
        printf("  %-20s %s: min %.6g, max %.6g, mean %.6g\n", fi.name, fi.unit, lo * k, hi * k,
               sum / (double)fi.values * k);
    }
}

/* Run a scene's world: hem-cli world scene.json [options]. */
static int cmd_world(int argc, char **argv) {
    const char *scene_path = NULL, *csv = "world_probes.csv", *load = NULL, *save = NULL;
    const char *save_project = NULL;
    int resume = 0;
    double until = 0.0, window = 0.0, every = 0.0;
    CliProbe probes[CLI_MAX_PROBES];
    int nprobes = 0;
    /* edits are applied in order after the scene is read */
    const char *edits[256][2];
    int nedits = 0;
    CliAcoustics ac;
    memset(&ac, 0, sizeof ac);
    const char *fl_series = NULL, *st_probes = NULL, *lg_csv = NULL;
    ac.fraction = 1;
    ac.rate = 48000.0;
    for (int i = 0; i < argc; ++i) {
        const char *a = argv[i];
        const int more = i + 1 < argc;
        if (strcmp(a, "--until") == 0 && more) {
            if (arg_double("world", "--until", argv[++i], 0.0, 1e30, &until) != 0) {
                return 2;
            }
        } else if (strcmp(a, "--window") == 0 && more) {
            if (arg_double("world", "--window", argv[++i], 0.0, 1e30, &window) != 0) {
                return 2;
            }
        } else if (strcmp(a, "--every") == 0 && more) {
            if (arg_double("world", "--every", argv[++i], 0.0, 1e30, &every) != 0) {
                return 2;
            }
        } else if (strcmp(a, "-o") == 0 && more) {
            csv = argv[++i];
        } else if (strcmp(a, "--load-checkpoint") == 0 && more) {
            load = argv[++i];
        } else if (strcmp(a, "--save-checkpoint") == 0 && more) {
            save = argv[++i];
        } else if (strcmp(a, "--save-project") == 0 && more) {
            save_project = argv[++i];
        } else if (strcmp(a, "--resume") == 0) {
            resume = 1;
        } else if (strcmp(a, "--probe") == 0 && more) {
            if (nprobes == CLI_MAX_PROBES || parse_probe(argv[++i], &probes[nprobes]) != 0) {
                fprintf(stderr, "world: --probe FIELD@X,Y,Z (at most %d)\n", CLI_MAX_PROBES);
                return 2;
            }
            ++nprobes;
        } else if (strcmp(a, "--fl-series") == 0 && more) {
            fl_series = argv[++i];
        } else if (strcmp(a, "--st-probes") == 0 && more) {
            st_probes = argv[++i];
        } else if (strcmp(a, "--lg-csv") == 0 && more) {
            lg_csv = argv[++i];
        } else if (strcmp(a, "--ac-probes") == 0 && more) {
            ac.probes_csv = argv[++i];
        } else if (strcmp(a, "--ac-room") == 0 && more) {
            ac.room = argv[++i];
        } else if (strcmp(a, "--ac-fraction") == 0 && more) {
            if (hem_parse_int(argv[++i], 1, 3, &ac.fraction) != 0 || ac.fraction == 2) {
                fprintf(stderr, "world: --ac-fraction needs 1 (octaves) or 3 (third octaves)\n");
                return 2;
            }
        } else if (strcmp(a, "--ac-dry") == 0 && more) {
            ac.dry = argv[++i];
        } else if (strcmp(a, "--ac-rate") == 0 && more) {
            if (hem_parse_double(argv[++i], 8000.0, 384000.0, &ac.rate) != 0) {
                fprintf(stderr, "world: --ac-rate must be 8000 .. 384000 Hz\n");
                return 2;
            }
        } else if (strcmp(a, "--ac-wav") == 0 && more) {
            const char *arg = argv[++i], *eq = strchr(arg, '=');
            if (!eq || eq == arg || !eq[1] || ac.nwav == CLI_MAX_WAVS) {
                fprintf(stderr, "world: --ac-wav PROBE=FILE.wav (at most %d)\n", CLI_MAX_WAVS);
                return 2;
            }
            snprintf(ac.wav_probe[ac.nwav], sizeof ac.wav_probe[0], "%.*s", (int)(eq - arg), arg);
            ac.wav[ac.nwav][0] = ac.wav_probe[ac.nwav];
            ac.wav[ac.nwav][1] = eq + 1;
            ++ac.nwav;
        } else if ((strcmp(a, "--set") == 0 || strcmp(a, "--heat") == 0 ||
                    strcmp(a, "--heat-scheme") == 0 || strcmp(a, "--heat-device") == 0 ||
                    strcmp(a, "--ambient") == 0 || strcmp(a, "--acoustics") == 0 ||
                    strcmp(a, "--ac-device") == 0 || strcmp(a, "--fluid") == 0 ||
                    strcmp(a, "--fl-device") == 0 || strcmp(a, "--struct") == 0 ||
                    strcmp(a, "--st-device") == 0 || strcmp(a, "--lagrangian") == 0 ||
                    strcmp(a, "--lg-device") == 0) &&
                   more && nedits < 256) {
            edits[nedits][0] = a;
            edits[nedits][1] = argv[++i];
            ++nedits;
        } else if (a[0] != '-' && !scene_path) {
            scene_path = a;
        } else {
            fprintf(stderr, "world: unknown or incomplete argument '%s'\n", a);
            return 2;
        }
    }
    if (!scene_path) {
        fprintf(stderr, "world: missing scene file\n");
        return 2;
    }
    char *json = read_scene_text(scene_path);
    if (!json) {
        HEM_FAIL("world: cannot read %s", scene_path);
        return 1;
    }
    int rc = 0;
    {
        /* the document's mesh files, checked before anything reads them (mesh_gate.h) */
        HemMeshGate g;
        HemScene chk;
        char cerr[2048] = "";
        if (hem_scene_parse_json_in_gated(json, scene_path, &chk, doc_gate(&g), cerr,
                                          sizeof cerr) != 0) {
            HEM_FAIL("world: %s", cerr);
            free(json);
            return 1;
        }
        say_outside(&g, scene_path);
        hem_scene_free(&chk);
    }
    for (int e = 0; rc == 0 && e < nedits; ++e) {
        const char *flag = edits[e][0], *arg = edits[e][1];
        char buf[512];
        if (strcmp(flag, "--set") == 0) {
            const char *eq = strchr(arg, '=');
            if (!eq || eq == arg) {
                fprintf(stderr, "world: --set needs PATH=VALUE\n");
                rc = -1;
                break;
            }
            snprintf(buf, sizeof buf, "%.*s", (int)(eq - arg), arg);
            rc = set_path(&json, buf, eq + 1);
        } else if (strcmp(flag, "--heat") == 0) {
            rc = set_heat(&json, arg);
        } else if (strcmp(flag, "--acoustics") == 0) {
            rc = set_acoustics(&json, arg);
        } else if (strcmp(flag, "--fluid") == 0) {
            rc = set_fluid(&json, arg);
        } else if (strcmp(flag, "--fl-device") == 0) {
            snprintf(buf, sizeof buf, "device=\"%s\"", arg);
            rc = set_fluid(&json, buf);
        } else if (strcmp(flag, "--struct") == 0) {
            rc = set_struct(&json, arg);
        } else if (strcmp(flag, "--st-device") == 0) {
            snprintf(buf, sizeof buf, "device=\"%s\"", arg);
            rc = set_struct(&json, buf);
        } else if (strcmp(flag, "--lagrangian") == 0) {
            rc = set_lagrangian(&json, arg);
        } else if (strcmp(flag, "--lg-device") == 0) {
            snprintf(buf, sizeof buf, "device=\"%s\"", arg);
            rc = set_lagrangian(&json, buf);
        } else if (strcmp(flag, "--ac-device") == 0) {
            snprintf(buf, sizeof buf, "device=\"%s\"", arg);
            rc = set_acoustics(&json, buf);
        } else if (strcmp(flag, "--heat-scheme") == 0 || strcmp(flag, "--heat-device") == 0) {
            snprintf(buf, sizeof buf, "%s=\"%s\"",
                     strcmp(flag, "--heat-scheme") == 0 ? "scheme" : "device", arg);
            rc = set_heat(&json, buf);
        } else {
            rc = set_path(&json, "environment/ambient/temperature", arg);
        }
    }
    HemScene scene;
    memset(&scene, 0, sizeof scene);
    char err[2048] = "";
    HemMeshGate gate;
    if (rc == 0 && hem_scene_parse_json_in_gated(json, scene_path, &scene, doc_gate(&gate), err,
                                                 sizeof err) != 0) {
        HEM_FAIL("world: %s", err);
        rc = -1;
    }
    free(json);
    if (rc != 0) {
        return 1;
    }
    if (window <= 0.0) {
        window = scene.world ? scene.world->window : 0.0;
    }
    if (until <= 0.0) {
        until = scene.world ? scene.world->end_time : 0.0;
    }
    HemWorld *w = hem_world_build(&scene, err, sizeof err);
    /* what a project of this run needs once the scene is gone */
    char *scene_text = save_project ? hem_scene_to_json(&scene) : NULL;
    char scene_name[96];
    snprintf(scene_name, sizeof scene_name, "%s", scene.name);
    cJSON *run_info = (save_project || resume) ? hem_project_run_info_new(&scene) : NULL;
    hem_scene_free(&scene);
    if (!w) {
        HEM_FAIL("world: %s", err);
        free(scene_text);
        cJSON_Delete(run_info);
        return 1;
    }
    if (resume) {
        HemFile *f =
            hem_project_is_file(scene_path) ? hem_file_open(scene_path, err, sizeof err) : NULL;
        cJSON *saved = f ? hem_project_get_run_info(f, err, sizeof err) : NULL;
        const char *want =
            cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(saved, "scene_sha256"));
        const char *have =
            cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(run_info, "scene_sha256"));
        int ok = saved && want && have && strcmp(want, have) == 0;
        if (saved && !ok) {
            snprintf(err, sizeof err, "the scene was changed after the run was saved");
        } else if (!saved && !err[0]) {
            snprintf(err, sizeof err, "the project holds no run to resume");
        }
        if (ok) {
            const int got = hem_project_get_world(f, saved, w, err, sizeof err);
            if (got == 1) {
                snprintf(err, sizeof err, "the project's run has no world state");
            }
            ok = got == 0;
        }
        cJSON_Delete(saved);
        hem_file_close(f);
        if (!ok) {
            HEM_FAIL("world: cannot resume: %s", err);
            free(scene_text);
            cJSON_Delete(run_info);
            hem_world_destroy(w);
            return 1;
        }
        HEM_INFO("world: resumed at t = %g s", hem_world_time(w));
    }
    if (!(window > 0.0) || !(until > 0.0)) {
        HEM_FAIL("world: give --window and --until (or world.window and world.end_time)");
        free(scene_text);
        cJSON_Delete(run_info);
        hem_world_destroy(w);
        return 1;
    }
    if (load && hem_world_load(w, load) != 0) {
        HEM_FAIL("world: %s", hem_world_error(w));
        free(scene_text);
        cJSON_Delete(run_info);
        hem_world_destroy(w);
        return 1;
    }
    for (int p = 0; p < nprobes; ++p) {
        probes[p].index = hem_world_find_field(w, probes[p].field);
        if (probes[p].index < 0) {
            HEM_FAIL("world: no field '%s'", probes[p].field);
            free(scene_text);
            cJSON_Delete(run_info);
            hem_world_destroy(w);
            return 1;
        }
    }
    FILE *out = nprobes ? fopen(csv, "w") : NULL;
    if (nprobes && !out) {
        HEM_FAIL("world: cannot write %s", csv);
        free(scene_text);
        cJSON_Delete(run_info);
        hem_world_destroy(w);
        return 1;
    }
    if (out) {
        fprintf(out, "time_s");
        for (int p = 0; p < nprobes; ++p) {
            fprintf(out, ",%s@%g;%g;%g", probes[p].field, probes[p].at[0], probes[p].at[1],
                    probes[p].at[2]);
        }
        fprintf(out, "\n");
    }
    const double t0 = hem_clock_seconds();
    double next_row = hem_world_time(w);
    long windows = 0;
    while (rc == 0 && hem_world_time(w) < until * (1.0 - 1e-12)) {
        if (out && hem_world_time(w) >= next_row - 1e-12 * until) {
            fprintf(out, "%.9g", hem_world_time(w));
            for (int p = 0; p < nprobes; ++p) {
                double v = NAN;
                hem_world_field_at(w, probes[p].index, 0, probes[p].at, &v);
                fprintf(out, ",%.9g", v);
            }
            fprintf(out, "\n");
            next_row += every > 0.0 ? every : window;
        }
        const double left = until - hem_world_time(w);
        if (hem_world_step(w, left < window ? left : window) != 0) {
            HEM_FAIL("world: %s", hem_world_error(w));
            rc = -1;
        }
        ++windows;
    }
    if (out) {
        fprintf(out, "%.9g", hem_world_time(w));
        for (int p = 0; p < nprobes; ++p) {
            double v = NAN;
            hem_world_field_at(w, probes[p].index, 0, probes[p].at, &v);
            fprintf(out, ",%.9g", v);
        }
        fprintf(out, "\n");
        if (fclose(out) != 0) {
            HEM_FAIL("world: could not finish writing %s", csv);
            rc = -1;
        }
    }
    if (rc == 0) {
        HEM_INFO("world: %ld windows to t = %g s in %.2f s", windows, hem_world_time(w),
                 hem_clock_seconds() - t0);
        printf("fields at t = %g s:\n", hem_world_time(w));
        print_fields(w);
        printf("energy:\n");
        print_budget(w);
        if (nprobes) {
            HEM_INFO("world: wrote %s", csv);
        }
        rc = acoustics_outputs(w, &ac);
        if (rc == 0) {
            rc = fluid_outputs(w, fl_series);
        }
        if (rc == 0) {
            rc = struct_outputs(w, st_probes);
        }
        if (rc == 0) {
            rc = lagrangian_outputs(w, lg_csv);
        }
    }
    if (rc == 0 && save && hem_world_save(w, save) != 0) {
        HEM_FAIL("world: %s", hem_world_error(w));
        rc = -1;
    }
    if (rc == 0 && save_project) {
        HemProject pr;
        hem_project_init(&pr);
        if (hem_project_is_file(scene_path)) {
            char warn[256];
            if (hem_project_load(scene_path, &pr, NULL, warn, sizeof warn, err, sizeof err) != 0) {
                hem_project_init(&pr);
            }
            free(pr.scene);
            memset(&pr.info, 0, sizeof pr.info);
        }
        pr.scene = scene_text;
        scene_text = NULL;
        snprintf(pr.info.title, sizeof pr.info.title, "%s", scene_name);
        snprintf(pr.info.saved_by, sizeof pr.info.saved_by, "cli");
        pr.info.time = hem_world_time(w);
        pr.info.end_time = until;
        pr.info.state =
            pr.info.time >= until * (1.0 - 1e-12) ? HEM_PROJECT_DONE : HEM_PROJECT_PAUSED;
        pr.info.has_run = 1;
        HemFileWriter *wr = pr.scene && run_info
                                ? hem_project_begin(save_project, &pr, NULL, err, sizeof err)
                                : NULL;
        rc = wr ? hem_project_put_world(wr, run_info, w, err, sizeof err) : -1;
        if (rc == 0) {
            rc = hem_project_put_run_info(wr, run_info, err, sizeof err);
        }
        if (rc == 0) {
            rc = hem_project_finish(wr, &pr.info, err, sizeof err);
        } else {
            hem_file_writer_abort(wr);
        }
        hem_project_free(&pr);
        if (rc != 0) {
            HEM_FAIL("world: project not saved: %s", err[0] ? err : "out of memory");
        } else {
            HEM_INFO("world: project saved to %s at t = %g s", save_project, hem_world_time(w));
        }
    }
    free(scene_text);
    cJSON_Delete(run_info);
    hem_world_destroy(w);
    return rc == 0 ? 0 : 1;
}

/* ------------------------------------------------------------------ projects (.hem) */

static int project_info_cmd(const char *path, int verify, int as_json) {
    char err[1024] = "";
    HemFile *f = hem_file_open(path, err, sizeof err);
    HemProjectInfo info;
    if (!f || hem_project_info(f, &info, err, sizeof err) != 0) {
        HEM_FAIL("%s: %s", path, err);
        hem_file_close(f);
        return 1;
    }
    int rc = 0;
    const int checked = verify ? hem_file_verify(f, err, sizeof err) == 0 : -1;
    if (checked == 0) {
        rc = 1;
    }
    if (as_json) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "file", path);
        cJSON_AddNumberToObject(o, "bytes", (double)hem_file_size(f));
        cJSON_AddItemToObject(o, "project", hem_project_info_json(&info));
        cJSON *arr = cJSON_AddArrayToObject(o, "chunks");
        for (int i = 0; i < hem_file_chunk_count(f); ++i) {
            const HemFileChunk *c = hem_file_chunk(f, i);
            cJSON *e = cJSON_CreateObject();
            cJSON_AddStringToObject(e, "name", c->name);
            cJSON_AddNumberToObject(e, "size", (double)c->size);
            cJSON_AddNumberToObject(e, "stored", (double)c->stored);
            cJSON_AddItemToArray(arr, e);
        }
        if (checked >= 0) {
            cJSON_AddBoolToObject(o, "verified", checked == 1);
            if (checked == 0) {
                cJSON_AddStringToObject(o, "problem", err);
            }
        }
        char *text = cJSON_Print(o);
        cJSON_Delete(o);
        if (text) {
            printf("%s\n", text);
        }
        cJSON_free(text);
    } else {
        printf("%s\n  title     %s\n  state     %s%s%s\n", path, info.title,
               hem_project_state_name(info.state), info.error[0] ? ": " : "", info.error);
        if (info.steps > 0) {
            printf("  steps     %ld of %ld\n", info.step, info.steps);
        }
        if (info.end_time > 0.0 || info.time > 0.0) {
            printf("  time      %g s of %g s\n", info.time, info.end_time);
        }
        printf("  run state %s, recording %s\n", info.has_run ? "kept" : "none",
               info.has_recording ? "kept" : "none");
        printf("  format    %d.%d.%d, written by %s (%s), created %s, saved %s\n", info.version[0],
               info.version[1], info.version[2], info.writer,
               info.saved_by[0] ? info.saved_by : "?", info.created, info.modified);
        for (int i = 0; i < hem_file_chunk_count(f); ++i) {
            const HemFileChunk *c = hem_file_chunk(f, i);
            printf("  %-28s %12llu bytes (%llu stored)\n", c->name, (unsigned long long)c->size,
                   (unsigned long long)c->stored);
        }
        if (checked == 1) {
            printf("  every chunk checks\n");
        } else if (checked == 0) {
            printf("  DAMAGED: %s\n", err);
        }
    }
    hem_file_close(f);
    return rc;
}

/* project save: a scene file becomes a project; a project is written again (its settings
 * and layout kept) */
static int project_save_cmd(const char *in, const char *out, int level, int reference_meshes) {
    char err[2048] = "";
    HemProject pr;
    hem_project_init(&pr);
    if (hem_project_is_file(in)) {
        if (hem_project_load(in, &pr, NULL, NULL, 0, err, sizeof err) != 0) {
            HEM_FAIL("%s: %s", in, err);
            return 1;
        }
        /* its mesh files are checked (and loaded) before any is copied into the new project */
        HemScene chk;
        HemMeshGate g;
        if (hem_scene_parse_json_in_gated(pr.scene, in, &chk, doc_gate(&g), err, sizeof err) != 0) {
            HEM_FAIL("%s: %s", in, err);
            hem_project_free(&pr);
            return 1;
        }
        say_outside(&g, in);
        hem_scene_free(&chk);
        pr.info.has_run = pr.info.has_recording = 0; /* only what is copied */
        pr.info.autosave = 0;
    } else {
        HemScene s;
        if (load_scene_any(in, &s, err, sizeof err) != 0) {
            HEM_FAIL("%s: %s", in, err);
            return 1;
        }
        pr.scene = hem_scene_to_json(&s);
        snprintf(pr.info.title, sizeof pr.info.title, "%s", s.name);
        hem_scene_free(&s);
        if (!pr.scene) {
            HEM_FAIL("out of memory");
            return 1;
        }
    }
    snprintf(pr.info.saved_by, sizeof pr.info.saved_by, "cli");
    pr.reference_meshes = reference_meshes;
    HemFileWriter *w = hem_project_begin(out, &pr, NULL, err, sizeof err);
    hem_file_writer_level(w, level);
    const int rc = w ? hem_project_finish(w, &pr.info, err, sizeof err) : -1;
    hem_project_free(&pr);
    if (rc != 0) {
        HEM_FAIL("%s: %s", out, err);
        return 1;
    }
    HEM_INFO("project saved to %s", out);
    return 0;
}

static int project_export_cmd(const char *in, const char *out) {
    char err[2048] = "";
    HemScene s;
    if (load_scene_any(in, &s, err, sizeof err) != 0) {
        HEM_FAIL("%s: %s", in, err);
        return 1;
    }
    const int rc = hem_scene_save_json(&s, out, err, sizeof err);
    hem_scene_free(&s);
    if (rc != 0) {
        HEM_FAIL("%s: %s", out, err);
        return 1;
    }
    HEM_INFO("scene written to %s", out);
    return 0;
}

/* project export-recording: every recorded frame as a picture (PNG, one colour scale for all
 * frames) or values (CSV), the probes as CSV, and recording.json with the plane and the
 * error bounds */
static int project_export_recording(const char *in, const char *dir, const char *comp_name,
                                    const char *format) {
    char err[1024] = "";
    HemFile *f = hem_file_open(in, err, sizeof err);
    HemRecordingInfo ri;
    memset(&ri, 0, sizeof ri);
    const int got = f ? hem_project_recording(f, &ri, err, sizeof err) : -1;
    if (got != 0) {
        HEM_FAIL("%s: %s", in, got == 1 ? "the project holds no recording" : err);
        hem_file_close(f);
        return 1;
    }
    const int comp = hem_recording_component_from_name(comp_name);
    const int png = strcmp(format, "png") == 0;
    if (comp < 0 || (!png && strcmp(format, "csv") != 0)) {
        fprintf(stderr, "project export-recording: --component Ex..Hz, E or H; --format png "
                        "or csv\n");
        hem_recording_info_free(&ri);
        hem_file_close(f);
        return 2;
    }
    const double bound = comp == 6 || (comp >= 0 && comp < 3) ? ri.bound_e : ri.bound_h;
    const char *unit = comp == 6 || comp < 3 ? "V/m" : "A/m";
    const size_t plane = (size_t)ri.width * ri.height;
    float *e = (float *)malloc(3 * plane * sizeof(float));
    float *h = (float *)malloc(3 * plane * sizeof(float));
    float *v = (float *)malloc(plane * sizeof(float));
    int rc = e && h && v ? 0 : 1;
    /* one colour scale for every picture: the largest value of any frame */
    float range = 0.0f;
    for (int i = 0; png && rc == 0 && i < ri.count; ++i) {
        rc = hem_project_read_frame(f, &ri, i, e, h, err, sizeof err) == 0 ? 0 : 1;
        hem_recording_component(e, h, plane, comp, v);
        for (size_t k = 0; rc == 0 && k < plane; ++k) {
            range = fabsf(v[k]) > range ? fabsf(v[k]) : range;
        }
    }
    char path[1200];
    for (int i = 0; rc == 0 && i < ri.count; ++i) {
        rc = hem_project_read_frame(f, &ri, i, e, h, err, sizeof err) == 0 ? 0 : 1;
        if (rc != 0) {
            break;
        }
        hem_recording_component(e, h, plane, comp, v);
        if (png) {
            HemSliceStyle st;
            memset(&st, 0, sizeof st);
            st.cmap = HEM_IMAGE_CMAP_AUTO;
            st.is_signed = comp < 6;
            st.range = range > 0.0f ? range : 1.0f;
            st.scale = 1;
            uint8_t *rgba = NULL;
            snprintf(path, sizeof path, "%s/frame_%06u.png", dir, ri.steps[i]);
            rc = hem_slice_to_rgba(v, (int)ri.width, (int)ri.height, &st, &rgba) >= 0.0f &&
                         hem_write_png_rgba8(path, ri.width, ri.height, rgba, ri.width * 4u) == 0
                     ? 0
                     : 1;
            free(rgba);
        } else {
            snprintf(path, sizeof path, "%s/frame_%06u.csv", dir, ri.steps[i]);
            FILE *o = fopen(path, "w");
            if (!o) {
                rc = 1;
                break;
            }
            fprintf(o, "# %s at step %u (t = %.9g s), plane %c = node %d, %u x %u", comp_name,
                    ri.steps[i], ri.steps[i] * ri.dt, 'x' + ri.axis, ri.index, ri.width, ri.height);
            if (bound > 0.0) {
                fprintf(o, ", every value within %g %s of the run's", bound, unit);
            }
            fprintf(o, "\nu,v,%s_%s\n", comp_name, unit);
            for (uint32_t y = 0; y < ri.height; ++y) {
                for (uint32_t x = 0; x < ri.width; ++x) {
                    fprintf(o, "%u,%u,%.9g\n", x, y, (double)v[(size_t)y * ri.width + x]);
                }
            }
            rc = fclose(o) == 0 ? 0 : 1;
        }
    }
    if (rc == 0) {
        snprintf(path, sizeof path, "%s/recording.json", dir);
        FILE *o = fopen(path, "w");
        rc = o ? 0 : 1;
        if (o) {
            fprintf(o,
                    "{\"frames\": %d, \"plane\": {\"axis\": \"%c\", \"index\": %d, "
                    "\"width\": %u, \"height\": %u}, \"component\": \"%s\", \"unit\": "
                    "\"%s\", \"error_bound\": %.17g, \"colour_range\": %.9g, \"dt\": %.17g}\n",
                    ri.count, 'x' + ri.axis, ri.index, ri.width, ri.height, comp_name, unit, bound,
                    (double)range, ri.dt);
            rc = fclose(o) == 0 ? 0 : 1;
        }
    }
    if (rc == 0 && ri.nprobe && ri.probe_steps) {
        float *p = (float *)malloc((size_t)ri.nprobe * ri.probe_steps * sizeof(float));
        if (p && hem_project_read_rec_probes(f, &ri, p, err, sizeof err) == 0) {
            snprintf(path, sizeof path, "%s/probes.csv", dir);
            FILE *o = fopen(path, "w");
            if (o) {
                fprintf(o, "step,time_s");
                for (uint32_t k = 0; k < ri.nprobe; ++k) {
                    fprintf(o, ",probe%u", k);
                }
                fprintf(o, "\n");
                for (uint32_t s = 0; s < ri.probe_steps; ++s) {
                    fprintf(o, "%u,%.9g", s, s * ri.dt);
                    for (uint32_t k = 0; k < ri.nprobe; ++k) {
                        fprintf(o, ",%.9g", (double)p[(size_t)s * ri.nprobe + k]);
                    }
                    fprintf(o, "\n");
                }
                rc = fclose(o) == 0 ? 0 : 1;
            }
        }
        free(p);
    }
    if (rc != 0) {
        HEM_FAIL("project export-recording: %s", err[0] ? err : "cannot write the frames");
    } else {
        HEM_INFO("project export-recording: %d frames of %s to %s%s", ri.count, comp_name, dir,
                 bound > 0.0 ? " (within the recording's error bound, see recording.json)" : "");
    }
    free(e);
    free(h);
    free(v);
    hem_recording_info_free(&ri);
    hem_file_close(f);
    return rc;
}

static int cmd_project(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "project: give info, save or export-scene and a file\n");
        return 2;
    }
    const char *what = argv[0], *in = NULL, *out = NULL, *comp = "E", *format = "png";
    const char *out_dir = ".";
    int verify = 0, as_json = 0, level = 3, reference_meshes = 0;
    for (int i = 1; i < argc; ++i) {
        const char *a = argv[i];
        if (strcmp(a, "-o") == 0 && i + 1 < argc) {
            out = argv[++i];
        } else if (strcmp(a, "--verify") == 0) {
            verify = 1;
        } else if (strcmp(a, "--reference-meshes") == 0) {
            reference_meshes = 1;
        } else if (strcmp(a, "--out-dir") == 0 && i + 1 < argc) {
            out_dir = argv[++i];
        } else if (strcmp(a, "--component") == 0 && i + 1 < argc) {
            comp = argv[++i];
        } else if (strcmp(a, "--format") == 0 && i + 1 < argc) {
            format = argv[++i];
        } else if (strcmp(a, "--json") == 0) {
            as_json = 1;
        } else if (strcmp(a, "--level") == 0 && i + 1 < argc) {
            if (hem_parse_int(argv[++i], 1, 19, &level) != 0) {
                fprintf(stderr, "project: --level is 1 to 19\n");
                return 2;
            }
        } else if (a[0] != '-' && !in) {
            in = a;
        } else {
            fprintf(stderr, "project: unknown argument '%s'\n", a);
            return 2;
        }
    }
    if (!in) {
        fprintf(stderr, "project: missing file\n");
        return 2;
    }
    if (strcmp(what, "info") == 0) {
        return project_info_cmd(in, verify, as_json);
    }
    if (strcmp(what, "export-recording") == 0) {
        return project_export_recording(in, out_dir, comp, format);
    }
    if (!out) {
        fprintf(stderr, "project %s: give the output file with -o\n", what);
        return 2;
    }
    if (strcmp(what, "save") == 0) {
        return project_save_cmd(in, out, level, reference_meshes);
    }
    if (strcmp(what, "export-scene") == 0) {
        return project_export_cmd(in, out);
    }
    fprintf(stderr,
            "project: unknown command '%s' (info, save, export-scene, "
            "export-recording)\n",
            what);
    return 2;
}

/* A command that runs solvers, holding the run activity (no App Nap, no idle sleep) while it
 * goes. */
static int run_command(int (*cmd)(int, char **), int argc, char **argv) {
    hem_activity_begin();
    const int rc = cmd(argc, argv);
    hem_activity_end();
    return rc;
}

/* hem-cli gpu-tune [--show|--forget] [--json] */
static int cmd_gpu_tune(int argc, char **argv) {
    HemTuneAction action = HEM_TUNE_RUN;
    int json = 0;
    for (int i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--show") == 0) {
            action = HEM_TUNE_SHOW;
        } else if (strcmp(argv[i], "--forget") == 0) {
            action = HEM_TUNE_FORGET;
        } else if (strcmp(argv[i], "--json") == 0) {
            json = 1;
        } else {
            fprintf(stderr, "gpu-tune: unknown option '%s' (--show, --forget, --json)\n", argv[i]);
            return 2;
        }
    }
    HemTuneStatus st;
    HemFdtdTune t;
    memset(&t, 0, sizeof t);
    char err[256] = "";
    if (hem_fdtd_tune_command(NULL, action, &st, &t, err, sizeof err) != 0) {
        fprintf(stderr, "gpu-tune: %s\n", err);
        return 1;
    }
    if (json) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "adapter", st.adapter);
        cJSON_AddStringToObject(o, "backend", st.backend);
        cJSON_AddStringToObject(o, "key", st.key);
        cJSON_AddStringToObject(o, "cache", st.path);
        cJSON_AddBoolToObject(o, "cached", st.cached);
        cJSON_AddBoolToObject(o, "hardware", st.hardware);
        const int wg[3] = {(int)st.wg[0], (int)st.wg[1], (int)st.wg[2]};
        cJSON_AddItemToObject(o, "field_workgroup", cJSON_CreateIntArray(wg, 3));
        cJSON_AddStringToObject(o, "from", st.from);
        if (action == HEM_TUNE_RUN) {
            cJSON_AddNumberToObject(o, "speedup", t.speedup);
            cJSON_AddNumberToObject(o, "seconds", t.seconds);
            cJSON *c = cJSON_AddArrayToObject(o, "candidates");
            for (int i = 0; i < t.n; ++i) {
                cJSON *e = cJSON_CreateObject();
                const int w[3] = {(int)t.cand[i].wg[0], (int)t.cand[i].wg[1], (int)t.cand[i].wg[2]};
                cJSON_AddItemToObject(e, "workgroup", cJSON_CreateIntArray(w, 3));
                cJSON_AddNumberToObject(e, "steps_per_s", t.cand[i].steps_per_s);
                cJSON_AddItemToArray(c, e);
            }
        }
        char *txt = cJSON_Print(o);
        if (txt) {
            printf("%s\n", txt);
            cJSON_free(txt);
        }
        cJSON_Delete(o);
        return 0;
    }
    printf("adapter        : %s [%s]\n", st.adapter, st.backend);
    if (action == HEM_TUNE_RUN) {
        printf("tuning box     : %llu nodes, %.1f s\n", (unsigned long long)t.nodes, t.seconds);
        for (int i = 0; i < t.n; ++i) {
            printf("  %3ux%-3ux%-3u %9.1f steps/s  %+6.1f %%\n", t.cand[i].wg[0], t.cand[i].wg[1],
                   t.cand[i].wg[2], t.cand[i].steps_per_s,
                   100.0 * (t.cand[i].steps_per_s / t.base_steps_per_s - 1.0));
        }
        printf("kept           : %ux%ux%u (%.2fx the built-in 8x8x4)\n", t.best[0], t.best[1],
               t.best[2], t.speedup);
    } else if (action == HEM_TUNE_FORGET) {
        printf("forgot         : this GPU is tuned again on its next run\n");
    }
    printf("field updates  : %ux%ux%u (%s)\n", st.wg[0], st.wg[1], st.wg[2], st.from);
    printf("cache          : %s\n", st.path[0] ? st.path : "(no settings folder)");
    return 0;
}

int main(int argc, char **argv) {
#ifdef _WIN32
    /* the arguments as UTF-8, not in the legacy code page (platform/cmdline_utf8.h) */
    hem_cmdline_utf8(&argc, &argv);
#endif
    /* --allow-outside-meshes, anywhere on the line: for every command that opens a document */
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--allow-outside-meshes") == 0) {
            g_allow_outside_meshes = 1;
            for (int k = i; k + 1 < argc; ++k) {
                argv[k] = argv[k + 1];
            }
            --argc;
            --i;
        }
    }
    if (argc >= 2 && strcmp(argv[1], "gpu-tune") == 0) {
        return cmd_gpu_tune(argc - 2, argv + 2);
    }
    if (argc >= 2 && strcmp(argv[1], "world") == 0) {
        return run_command(cmd_world, argc - 2, argv + 2);
    }
    if (argc >= 2 && strcmp(argv[1], "run") == 0) {
        return run_command(cmd_run, argc - 2, argv + 2);
    }
    if (argc >= 2 && strcmp(argv[1], "sparams") == 0) {
        return run_command(cmd_sparams, argc - 2, argv + 2);
    }
    if (argc >= 2 && strcmp(argv[1], "validate") == 0) {
        return run_command(cli_validate, argc - 2, argv + 2);
    }
    if (argc >= 2 && strcmp(argv[1], "project") == 0) {
        return cmd_project(argc - 2, argv + 2);
    }
    int want_info = 0;
    int want_selftest = 0;
    for (int i = 1; i < argc; ++i) {
        const char *a = argv[i];
        if (strcmp(a, "--version") == 0) {
            printf("hem-cli %s (%s)\nHEM by Harcorp Industries - https://harcorp.ai\n",
                   hem_version_string(), hem_git_sha());
            return 0;
        } else if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            usage();
            return 0;
        } else if (strcmp(a, "--gpu-info") == 0) {
            want_info = 1;
        } else if (strcmp(a, "--gpu-selftest") == 0) {
            want_selftest = 1;
        } else if (strcmp(a, "--verbose") == 0) {
            hem_log_set_level(HEM_LOG_DEBUG);
        } else {
            fprintf(stderr, "unknown option: %s\n\n", a);
            usage();
            return 2;
        }
    }
    if (!want_info && !want_selftest) {
        usage();
        return 0;
    }
    int rc = 0;
    if (want_info && print_gpu_info() != 0) {
        rc = 1;
    }
    if (want_selftest) {
        HemSolverOptions opt;
        cli_options(&opt, 0);
        char err[256];
        if (hem_device_selftest(&opt, err, sizeof err) == 0) {
            HEM_INFO("gpu self-test passed");
        } else {
            HEM_FAIL("gpu self-test: %s", err);
            rc = 1;
        }
    }
    return rc;
}
