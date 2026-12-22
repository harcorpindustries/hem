/*
 * Model cards and validity warnings (validity.h). docs/world.md, "Validity limits".
 */
#include "world/validity.h"

#include "scene/checks.h"
#include "world/world_internal.h"

#include <cJSON.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define V_PI    3.14159265358979323846
#define V_QE    1.602176634e-19 /* C (exact) */
#define V_R     8.314462618     /* J/(mol K) (exact) */
#define V_AIR_M 0.0289647       /* kg/mol, dry air */
#define V_AIR_G 1.4
#define V_T_REF 293.15

/* ------------------------------------------------------------------ model cards */

/* clang-format off */
static const HemValidityLimit k_fdtd[] = {
    {"em.cells_per_wavelength", "shortest wavelength in the materials / cell", "10 or more",
     "smaller cells (the pre-run checks offer the size)",
     "numerical dispersion of the Yee scheme (docs/numerics.md); checked by the pre-run checks"},
    {"em.lumped_port", "port length along its axis / free-space wavelength at the highest frequency",
     "below 0.1",
     "a shorter gap, or excite the structure with a plane wave or a distributed source; the port "
     "stops being a lumped element at this size",
     "the lumped-element condition (an element much smaller than the wavelength)"},
    {"em.skin_depth", "cell / skin depth of a good conductor", "1 or less",
     "treat the conductor as perfect (pec: true) when its loss does not matter, or cells of half "
     "the skin depth in it",
     "the skin depth sqrt(2 / (omega mu sigma)) must be resolved for the loss to be right"},
};
static const HemValidityLimit k_em[] = {
    {"em.cells_per_wavelength", "shortest wavelength in the materials / cell", "10 or more",
     "smaller cells (the pre-run checks offer the size)",
     "numerical dispersion of the Yee scheme (docs/numerics.md); checked by the pre-run checks"},
    {"em.skin_depth", "cell / skin depth of a good conductor", "1 or less",
     "treat the conductor as perfect (pec: true) when its loss does not matter, or cells of half "
     "the skin depth in it",
     "the skin depth sqrt(2 / (omega mu sigma)) must be resolved for the loss to be right"},
};
static const HemValidityLimit k_pic[] = {
    {"pic.debye_length", "cell / Debye length of a plasma", "1 or less",
     "cells no larger than the Debye length (else the plasma heats numerically)",
     "Birdsall and Langdon, grid heating (docs/standards.md#pic)"},
    {"pic.plasma_period", "plasma frequency x time step", "0.2 or less",
     "a smaller time step (a lower Courant number); above 2 the leapfrog scheme is unstable",
     "Birdsall and Langdon, leapfrog accuracy and stability (docs/standards.md#pic)"},
};
static const HemValidityLimit k_acoustics[] = {
    {"acoustics.cells_per_wavelength", "shortest sound wavelength / cell", "10 or more",
     "cells of a tenth of the shortest wavelength (phase error about 1 % per wavelength "
     "travelled at 10)",
     "docs/physics/acoustics.md, Limits"},
    {"acoustics.linear", "peak acoustic pressure / (rho c^2) of the medium", "0.01 or less",
     "the compressible flow solver (fluid, solver compressible), which carries nonlinear "
     "steepening and shocks",
     "linear acoustics assumes small amplitudes (docs/physics/acoustics.md, Limits)"},
};
static const HemValidityLimit k_struct[] = {
    {"struct.cells_per_wavelength", "shortest shear wavelength / cell (dynamic analysis)",
     "10 or more (15 along a free surface)", "cells of a tenth of the shortest shear wavelength",
     "docs/physics/structures.md, Limits"},
    {"struct.small_strain", "largest von Mises stress / Young's modulus (strain)", "0.01 or less",
     "a large-deformation model: the material point method (Phase 6)",
     "linear elasticity, small strains (docs/physics/structures.md, Limits)"},
    {"struct.yield", "largest von Mises stress / yield strength", "1 or less",
     "a plasticity model: the material point method (Phase 6); the yield strength is reported "
     "against, not acted on",
     "docs/physics/structures.md, Limits"},
};
static const HemValidityLimit k_fluid[] = {
    {"fluid.low_mach", "flow speed / speed of sound (lattice Boltzmann and projection solvers)",
     "below 0.3", "the compressible solver (solver: compressible)",
     "the weakly compressible lattice Boltzmann model and the incompressible projection model "
     "hold at low Mach numbers (docs/physics/fluids.md)"},
    {"fluid.boussinesq", "expansion coefficient x temperature difference (thermal boussinesq)",
     "0.1 or less", "the compressible solver with heat (solver: compressible), whose density "
     "follows the temperature",
     "the Boussinesq approximation holds for small density changes (docs/physics/fluids.md)"},
};
static const HemValidityLimit k_heat[] = {
    {"heat.property_range", "temperature against the range of a material's property table",
     "inside the table", "extend the table: outside it the property is held at its end value",
     "docs/physics/heat.md (tables are linear between points, constant beyond)"},
    {"heat.boiling", "highest temperature / boiling point of a material", "below 1",
     "a two-phase model (planned); vaporisation is not modelled, only melting",
     "docs/physics/heat.md, Phase change"},
};
static const HemValidityLimit k_rigid[] = {
    {"rigid.tunnelling", "distance a body moves in one step / its smallest half size", "below 1",
     "a smaller time step: no continuous collision detection yet",
     "docs/physics/rigid.md, Limits"},
};

static const HemValidityLimit k_lagrangian[] = {
    {"lagrangian.point_particles", "particle diameter / cell", "below 1",
     "resolve the particles as bodies (rigid bodies, or a resolved fluid-particle model)",
     "docs/physics/particles.md, Limits (particles are point samples of the carrier)"},
};

static const HemModelCard k_cards[] = {
    {"fdtd", "Electromagnetics (FDTD)",
     "Maxwell's equations on a staggered Yee grid, explicit leapfrog in time at the Courant limit; "
     "linear materials with Debye, Lorentz and Drude dispersion; staircased or conformal metal; "
     "absorbing CPML boundaries; ports are lumped Thevenin sources.",
     "IEEE Std 1597.1-2022 for validation, IEC 80000-6:2022 for quantities, Roden and Gedney 2000 "
     "for the CPML",
     "unit.e2_sums, unit.nf2ff, gpu.fdtd*, docs/validation.md (the em. cases)",
     k_fdtd, (int)(sizeof k_fdtd / sizeof k_fdtd[0])},
    {"em", "Electromagnetics, time-harmonic (world)",
     "The FDTD solver run with continuous-wave sources until periodic; the cycle-averaged absorbed "
     "power, RMS field and loss current; materials follow a coupled temperature quasi-statically.",
     "IEC 80000-6:2022",
     "unit.heat_em (transfer-matrix slab within 3 %), unit.coupling_advice",
     k_em, (int)(sizeof k_em / sizeof k_em[0])},
    {"particles", "Charged particles (particle-in-cell)",
     "Macro-particles pushed by the Boris scheme in the FDTD fields, charge-conserving current "
     "deposition; collisionless unless collisions are switched on.",
     "Birdsall and Langdon, Plasma Physics via Computer Simulation",
     "unit.pic, unit.heat_em (beam heat within 0.5 % of I V)",
     k_pic, (int)(sizeof k_pic / sizeof k_pic[0])},
    {"acoustics", "Linear acoustics",
     "Small-amplitude sound in a fluid at rest on a staggered pressure-velocity grid; solids as "
     "fluids (longitudinal waves); locally reacting walls; staircased geometry.",
     "ISO 80000-8:2020, ISO 9613-1:1993 (air absorption), ISO 3382-1:2009 (room parameters)",
     "unit.acoustics, unit.acoustics_room, docs/validation.md (the acoustics. cases)",
     k_acoustics, (int)(sizeof k_acoustics / sizeof k_acoustics[0])},
    {"struct", "Structural mechanics",
     "Linear elasticity with small strains, isotropic materials; elastic waves on a staggered "
     "velocity-stress grid, statics and modes by voxel finite elements; constant-Q attenuation.",
     "ISO 80000-4:2019, Virieux 1986 (velocity-stress scheme)",
     "unit.struct_wave, unit.struct_static, docs/validation.md (the struct. cases)",
     k_struct, (int)(sizeof k_struct / sizeof k_struct[0])},
    {"fluid", "Fluid flow",
     "Lattice Boltzmann (weakly compressible), projection (incompressible) or compressible "
     "finite-volume flow; Boussinesq buoyancy; Smagorinsky and WALE turbulence; staircased walls "
     "at their exact place.",
     "ISO 80000-4:2019, ISO 80000-11:2019; published benchmarks in docs/physics/fluids.md",
     "unit.fluid, unit.fluid_thermal, unit.fluid_proj, unit.fluid_comp",
     k_fluid, (int)(sizeof k_fluid / sizeof k_fluid[0])},
    {"heat", "Heat conduction",
     "Fourier conduction with temperature-dependent properties, gray diffuse radiation, "
     "convection as a boundary coefficient, melting by the enthalpy method.",
     "ISO 80000-5:2019; ASME V&V 20-2009 (R2021) for validation",
     "unit.heat, unit.heat_em, docs/validation.md (the heat. cases)",
     k_heat, (int)(sizeof k_heat / sizeof k_heat[0])},
    {"lagrangian", "Particles and droplets (Lagrangian)",
     "Point particles carried by their own equations of motion, with drag from a carrier flow "
     "interpolated at their centres, gravity from the environment, and walls; number, mass "
     "and volume per cell published for other modules.",
     "ISO 80000-9:2019 (number density, volume fraction); Stokes drag (docs/physics/particles.md)",
     "unit.lagrangian, unit.mcp_lagrangian",
     k_lagrangian, (int)(sizeof k_lagrangian / sizeof k_lagrangian[0])},
    {"rigid", "Rigid bodies",
     "Rigid bodies with velocity Verlet and the DLM rotation splitting; contacts found from "
     "overlaps at the steps, Coulomb friction, restitution.",
     "ISO 80000-4:2019",
     "unit.rigid",
     k_rigid, (int)(sizeof k_rigid / sizeof k_rigid[0])},
};
/* clang-format on */

int hem_model_card_count(void) {
    return (int)(sizeof k_cards / sizeof k_cards[0]);
}

const HemModelCard *hem_model_card_at(int index) {
    return index >= 0 && index < hem_model_card_count() ? &k_cards[index] : NULL;
}

const HemModelCard *hem_model_card_find(const char *kind) {
    for (int i = 0; kind && i < hem_model_card_count(); ++i) {
        if (strcmp(k_cards[i].kind, kind) == 0) {
            return &k_cards[i];
        }
    }
    return NULL;
}

const HemValidityLimit *hem_validity_limit_find(const char *id) {
    for (int i = 0; id && i < hem_model_card_count(); ++i) {
        for (int k = 0; k < k_cards[i].nlimits; ++k) {
            if (strcmp(k_cards[i].limits[k].id, id) == 0) {
                return &k_cards[i].limits[k];
            }
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------ helpers */

static HemValidityWarning *warn(HemValidityReport *r, const char *limit, const char *module,
                                const char *where, double value, double bound) {
    if (r->n >= HEM_VALIDITY_MAX) {
        return NULL;
    }
    HemValidityWarning *w = &r->items[r->n++];
    memset(w, 0, sizeof *w);
    snprintf(w->limit, sizeof w->limit, "%s", limit);
    snprintf(w->module, sizeof w->module, "%s", module);
    snprintf(w->where, sizeof w->where, "%s", where ? where : "");
    w->value = value;
    w->bound = bound;
    const HemValidityLimit *l = hem_validity_limit_find(limit);
    snprintf(w->alternative, sizeof w->alternative, "%s", l ? l->alternative : "");
    return w;
}

static double jnum(const cJSON *o, const char *k, double def) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsNumber(v) ? v->valuedouble : def;
}

static const char *jstr(const cJSON *o, const char *k, const char *def) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(v) ? v->valuestring : def;
}

/* A physics entry's region box and cell. 0, or -1 when its region is unknown. */
static int module_box(const HemScene *s, const HemPhysicsSpec *p, double lo[3], double hi[3],
                      double *cell) {
    if (strcmp(p->region, "domain") == 0) {
        memcpy(lo, s->domain_min, 3 * sizeof *lo);
        memcpy(hi, s->domain_max, 3 * sizeof *hi);
        *cell = fmax(s->cell[0], fmax(s->cell[1], s->cell[2]));
        return 0;
    }
    for (int r = 0; s->world && r < s->world->n_regions; ++r) {
        const HemRegionSpec *rg = &s->world->regions[r];
        if (strcmp(rg->name, p->region) == 0) {
            *cell = fmax(rg->cell[0], fmax(rg->cell[1], rg->cell[2]));
            return hem_scene_region_bounds(s, rg, lo, hi);
        }
    }
    return -1;
}

static int meets(const double alo[3], const double ahi[3], const double blo[3],
                 const double bhi[3]) {
    for (int a = 0; a < 3; ++a) {
        if (!(fmin(ahi[a], bhi[a]) > fmax(alo[a], blo[a]))) {
            return 0;
        }
    }
    return 1;
}

static double prop(const HemProperty *p, double T) {
    return p && p->n ? hem_property_eval(p, T) : 0.0;
}

static double ambient(const HemScene *s) {
    return s->world && s->world->environment.present && s->world->environment.temperature > 0.0
               ? s->world->environment.temperature
               : V_T_REF;
}

/* Speed of sound in dry air at T (ideal gas). */
static double air_c(double T) {
    return sqrt(V_AIR_G * V_R * T / V_AIR_M);
}

/* The materials of the objects in a box, then the module's background material (named in its
 * entry) when it has one: their physics groups, up to max. */
static int materials_in(const HemScene *s, const double lo[3], const double hi[3],
                        const char *background, const HemMaterialPhysics **out, int max) {
    int n = 0;
    for (int o = 0; o < s->n_shapes && n < max; ++o) {
        double olo[3], ohi[3];
        hem_shape_bounds(&s->shapes[o], olo, ohi);
        const int m = s->shapes[o].material;
        if (m < 0 || m >= s->n_materials || !meets(olo, ohi, lo, hi)) {
            continue;
        }
        const HemMaterialPhysics *ph = hem_scene_material_physics(s, s->materials[m].name);
        int dup = 0;
        for (int k = 0; k < n; ++k) {
            dup |= out[k] == ph;
        }
        if (ph && !dup) {
            out[n++] = ph;
        }
    }
    const HemMaterialPhysics *bg = background ? hem_scene_material_physics(s, background) : NULL;
    int dup = 0;
    for (int k = 0; k < n; ++k) {
        dup |= out[k] == bg;
    }
    if (bg && !dup && n < max) {
        out[n++] = bg;
    }
    return n;
}

/* The highest frequency a module's sources reach (frequency, or frequency_end of a chirp). */
static double sources_fmax(const cJSON *cfg) {
    double f = 0.0;
    const cJSON *it;
    cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(cfg, "sources")) {
        f = fmax(f, jnum(it, "frequency", 0.0));
        f = fmax(f, jnum(it, "frequency_end", 0.0));
    }
    return f;
}

/* ------------------------------------------------------------------ before a run */

static void scene_em(const HemScene *s, HemValidityReport *r) {
    HemCheckReport ck;
    hem_checks_run(s, &ck);
    const double f = ck.f_hi;
    if (!(f > 0.0)) {
        return;
    }
    const double lambda = HEM_C0 / f;
    for (int i = 0; i < s->n_ports; ++i) {
        const HemPort *p = &s->ports[i];
        const double len = fabs(p->max[p->axis] - p->min[p->axis]);
        const double q = len / lambda;
        if (q >= 0.1) {
            HemValidityWarning *w = warn(r, "em.lumped_port", "scene", p->name, q, 0.1);
            if (w) {
                snprintf(w->text, sizeof w->text,
                         "Port '%s' is %.3g mm long, %.2g of the wavelength at %.3g GHz: a lumped "
                         "port holds below 0.1, so its voltage and current are not well "
                         "defined.",
                         p->name, 1e3 * len, q, 1e-9 * f);
            }
        }
    }
    const double cell = fmax(s->cell[0], fmax(s->cell[1], s->cell[2]));
    const double omega = 2.0 * V_PI * f;
    for (int o = 0; o < s->n_shapes; ++o) {
        const int mi = s->shapes[o].material;
        if (mi < 0 || mi >= s->n_materials) {
            continue;
        }
        const HemMaterial *m = &s->materials[mi];
        const double mu = m->mu_r > 0.0 ? m->mu_r : 1.0;
        if (m->pec || !(m->sigma > 0.0) || m->sigma < omega * HEM_EPS0 * fmax(m->eps_r, 1.0)) {
            continue; /* not a good conductor at f: the field inside is resolved like a dielectric
                       */
        }
        const double delta = sqrt(2.0 / (omega * HEM_MU0 * mu * m->sigma));
        const double q = cell / delta;
        if (q > 1.0) {
            HemValidityWarning *w = warn(r, "em.skin_depth", "scene", s->shapes[o].name, q, 1.0);
            if (w) {
                snprintf(w->text, sizeof w->text,
                         "'%s' (%s, %.3g S/m) is a good conductor at %.3g GHz with a skin depth "
                         "of %.3g um, %.3g times smaller than the %.3g mm cell: its loss and the "
                         "field in it are not resolved.",
                         s->shapes[o].name, m->name, m->sigma, 1e-9 * f, 1e6 * delta, q,
                         1e3 * cell);
            }
        }
    }
}

static void scene_pic(const HemScene *s, HemValidityReport *r) {
    const HemParticles *pa = s->particles;
    if (!pa) {
        return;
    }
    const double cell = fmin(s->cell[0], fmin(s->cell[1], s->cell[2]));
    const double dt = hem_scene_dt(s);
    for (int i = 0; i < pa->n_sources; ++i) {
        const HemParticleSource *ps = &pa->sources[i];
        if (ps->type != HEM_PSRC_PLASMA || !(ps->density > 0.0) || ps->species < 0 ||
            ps->species >= pa->n_species) {
            continue;
        }
        const HemSpecies *sp = &pa->species[ps->species];
        if (ps->temperature_ev > 0.0) {
            const double ld = sqrt(HEM_EPS0 * ps->temperature_ev / (ps->density * V_QE));
            const double q = cell / ld;
            if (q > 1.0) {
                HemValidityWarning *w = warn(r, "pic.debye_length", "scene", ps->name, q, 1.0);
                if (w) {
                    snprintf(w->text, sizeof w->text,
                             "Plasma '%s' has a Debye length of %.3g um, %.3g times smaller than "
                             "the %.3g mm cell: the grid heats it numerically.",
                             ps->name, 1e6 * ld, q, 1e3 * cell);
                }
            }
        }
        if (sp->mass > 0.0 && dt > 0.0) {
            const double wp = sqrt(ps->density * sp->charge * sp->charge / (HEM_EPS0 * sp->mass));
            const double q = wp * dt;
            if (q > 0.2) {
                HemValidityWarning *w = warn(r, "pic.plasma_period", "scene", ps->name, q, 0.2);
                if (w) {
                    snprintf(w->text, sizeof w->text,
                             "Plasma '%s': plasma frequency x time step is %.3g (%s species '%s'); "
                             "the leapfrog push is accurate up to 0.2 and unstable above 2.",
                             ps->name, q, q > 2.0 ? "unstable for" : "too coarse for", sp->name);
                }
            }
        }
    }
}

static void scene_modules(const HemScene *s, HemValidityReport *r) {
    const HemWorldScene *ws = s->world;
    for (int i = 0; ws && i < ws->n_physics; ++i) {
        const HemPhysicsSpec *p = &ws->physics[i];
        double lo[3], hi[3], cell = 0.0;
        if (module_box(s, p, lo, hi, &cell) != 0) {
            continue;
        }
        cJSON *cfg = cJSON_Parse(p->config ? p->config : "{}");
        const HemMaterialPhysics *mats[32];
        const int nm = materials_in(s, lo, hi, jstr(cfg, "background", NULL), mats, 32);
        const double T = ambient(s);
        if (strcmp(p->kind, "acoustics") == 0) {
            const double f = sources_fmax(cfg);
            double c = air_c(T); /* the environment's gas (dry air) unless a material says so */
            for (int k = 0; k < nm; ++k) {
                const double cm = prop(&mats[k]->sound_speed, T);
                if (cm > 0.0) {
                    c = fmin(c, cm);
                }
            }
            const double q = f > 0.0 ? c / f / cell : INFINITY;
            if (q < 10.0) {
                HemValidityWarning *w =
                    warn(r, "acoustics.cells_per_wavelength", p->name, "", q, 10.0);
                if (w) {
                    snprintf(w->text, sizeof w->text,
                             "%s: the shortest sound wavelength (%.3g mm at %.3g kHz, %.4g m/s) "
                             "is %.3g cells; linear acoustics needs 10 or more for about 1 %% "
                             "phase error per wavelength.",
                             p->name, 1e3 * c / f, 1e-3 * f, c, q);
                }
            }
            const double rho = 101325.0 * V_AIR_M / (V_R * T);
            const double rc2 = rho * air_c(T) * air_c(T);
            const cJSON *it;
            cJSON_ArrayForEach(it, cJSON_GetObjectItemCaseSensitive(cfg, "sources")) {
                const double pp = fabs(jnum(it, "pressure", 0.0));
                const double vv = fabs(jnum(it, "velocity", 0.0));
                const double m = fmax(pp / rc2, vv / air_c(T));
                if (strcmp(jstr(it, "kind", ""), "pressure") != 0 &&
                    strcmp(jstr(it, "kind", ""), "piston") != 0 &&
                    strcmp(jstr(it, "kind", ""), "plane") != 0) {
                    continue;
                }
                if (m > 0.01) {
                    HemValidityWarning *w =
                        warn(r, "acoustics.linear", p->name, jstr(it, "name", ""), m, 0.01);
                    if (w) {
                        snprintf(w->text, sizeof w->text,
                                 "%s: a source drives the air at %.3g of rho c^2 (acoustic Mach "
                                 "number); linear acoustics holds to about 0.01 (about 154 dB "
                                 "in air).",
                                 p->name, m);
                    }
                }
            }
        } else if (strcmp(p->kind, "struct") == 0 &&
                   strcmp(jstr(cfg, "analysis", "dynamic"), "dynamic") == 0) {
            const double f = sources_fmax(cfg);
            double cs = INFINITY;
            for (int k = 0; k < nm; ++k) {
                const double e = prop(&mats[k]->youngs_modulus, T);
                const double nu = prop(&mats[k]->poisson_ratio, T);
                const double rho = prop(&mats[k]->density, T);
                if (e > 0.0 && rho > 0.0) {
                    cs = fmin(cs, sqrt(e / (2.0 * (1.0 + nu) * rho)));
                }
            }
            const double q = f > 0.0 && isfinite(cs) ? cs / f / cell : INFINITY;
            if (q < 10.0) {
                HemValidityWarning *w =
                    warn(r, "struct.cells_per_wavelength", p->name, "", q, 10.0);
                if (w) {
                    snprintf(w->text, sizeof w->text,
                             "%s: the shortest shear wavelength (%.3g mm at %.3g kHz) is %.3g "
                             "cells; elastic waves need 10 or more (15 along a free surface).",
                             p->name, 1e3 * cs / f, 1e-3 * f, q);
                }
            }
        } else if (strcmp(p->kind, "fluid") == 0 &&
                   strcmp(jstr(cfg, "solver", "lbm"), "compressible") != 0) {
            const double tf = jnum(cfg, "temperature", T);
            const double u = jnum(cfg, "velocity_scale", 0.0);
            const double q = u / air_c(tf);
            if (q >= 0.3) {
                HemValidityWarning *w = warn(r, "fluid.low_mach", p->name, "", q, 0.3);
                if (w) {
                    snprintf(w->text, sizeof w->text,
                             "%s: a flow of %.4g m/s is Mach %.3g; the %s solver holds below "
                             "Mach 0.3.",
                             p->name, u, q, jstr(cfg, "solver", "lbm"));
                }
            }
        }
        cJSON_Delete(cfg);
    }
}

void hem_validity_scene(const HemScene *s, HemValidityReport *r) {
    memset(r, 0, sizeof *r);
    if (!s) {
        return;
    }
    scene_em(s, r);
    scene_pic(s, r);
    scene_modules(s, r);
}

/* ------------------------------------------------------------------ after steps */

/* Largest and smallest value of a field (component c, or the magnitude over all components
 * when c < 0), in SI. 0, or -1 when there is no such field. */
static int field_range(HemWorld *w, const char *name, int c, double *lo, double *hi) {
    const int f = hem_world_find_field(w, name);
    HemFieldInfo fi;
    if (f < 0 || hem_world_field_info(w, f, &fi) != 0) {
        return -1;
    }
    const float *d = hem_world_field_data(w, f);
    const double k = hem_world_field_si_factor(w, f);
    const size_t per = fi.values / (size_t)fi.components;
    *lo = INFINITY;
    *hi = -INFINITY;
    for (size_t q = 0; d && q < per; ++q) {
        double v = 0.0;
        if (c >= 0) {
            v = d[(size_t)c * per + q];
        } else {
            for (int m = 0; m < fi.components; ++m) {
                v += (double)d[(size_t)m * per + q] * d[(size_t)m * per + q];
            }
            v = sqrt(v);
        }
        *lo = fmin(*lo, v * k);
        *hi = fmax(*hi, v * k);
    }
    return per ? 0 : -1;
}

static void world_fluid(const HemPhysicsSpec *p, const cJSON *cfg, HemWorld *w, double T,
                        HemValidityReport *r) {
    char name[160];
    double lo, hi;
    const double tf = jnum(cfg, "temperature", T);
    if (strcmp(jstr(cfg, "solver", "lbm"), "compressible") != 0) {
        snprintf(name, sizeof name, "%s.u", p->name);
        if (field_range(w, name, -1, &lo, &hi) == 0) {
            const double q = hi / air_c(tf);
            if (q >= 0.3) {
                HemValidityWarning *v = warn(r, "fluid.low_mach", p->name, "", q, 0.3);
                if (v) {
                    v->after_run = 1;
                    snprintf(v->text, sizeof v->text,
                             "%s: the flow reached %.4g m/s, Mach %.3g; the %s solver holds below "
                             "Mach 0.3.",
                             p->name, hi, q, jstr(cfg, "solver", "lbm"));
                }
            }
        }
    }
    if (strcmp(jstr(cfg, "thermal", "none"), "boussinesq") == 0) {
        snprintf(name, sizeof name, "%s.T", p->name);
        if (field_range(w, name, 0, &lo, &hi) == 0) {
            const double dT = fmax(hi - tf, tf - lo);
            const double q = dT / tf; /* beta = 1 / T for a gas */
            if (q > 0.1) {
                HemValidityWarning *v = warn(r, "fluid.boussinesq", p->name, "", q, 0.1);
                if (v) {
                    v->after_run = 1;
                    snprintf(v->text, sizeof v->text,
                             "%s: the temperature ranges %.4g to %.4g K about %.4g K, beta dT = "
                             "%.3g; the Boussinesq approximation holds to about 0.1.",
                             p->name, lo, hi, tf, q);
                }
            }
        }
    }
}

static void world_struct(const HemScene *s, const HemPhysicsSpec *p, HemWorld *w,
                         const HemMaterialPhysics **mats, int nm, double T, HemValidityReport *r) {
    (void)s;
    char name[160];
    double lo, hi;
    double emin = INFINITY;
    for (int k = 0; k < nm; ++k) {
        const double e = prop(&mats[k]->youngs_modulus, T);
        if (e > 0.0) {
            emin = fmin(emin, e);
        }
    }
    snprintf(name, sizeof name, "%s.von_mises", p->name);
    if (isfinite(emin) && field_range(w, name, 0, &lo, &hi) == 0) {
        const double q = hi / emin;
        if (q > 0.01) {
            HemValidityWarning *v = warn(r, "struct.small_strain", p->name, "", q, 0.01);
            if (v) {
                v->after_run = 1;
                snprintf(v->text, sizeof v->text,
                         "%s: a von Mises stress of %.3g MPa is a strain of about %.3g; linear "
                         "elasticity holds for small strains (0.01).",
                         p->name, 1e-6 * hi, q);
            }
        }
    }
    snprintf(name, sizeof name, "%s.yield_ratio", p->name);
    if (field_range(w, name, 0, &lo, &hi) == 0 && hi > 1.0) {
        HemValidityWarning *v = warn(r, "struct.yield", p->name, "", hi, 1.0);
        if (v) {
            v->after_run = 1;
            snprintf(v->text, sizeof v->text,
                     "%s: the stress reaches %.3g times the yield strength; the material would "
                     "yield, which the elastic model does not follow.",
                     p->name, hi);
        }
    }
}

static void world_heat(const HemScene *s, const HemPhysicsSpec *p, HemWorld *w,
                       const HemMaterialPhysics **mats, int nm, HemValidityReport *r) {
    char name[160];
    double lo, hi;
    snprintf(name, sizeof name, "%s.T", p->name);
    if (field_range(w, name, 0, &lo, &hi) != 0) {
        return;
    }
    (void)s;
    for (int k = 0; k < nm; ++k) {
        const HemMaterialPhysics *m = mats[k];
        if (m->boiling_point > 0.0 && hi >= m->boiling_point) {
            HemValidityWarning *v =
                warn(r, "heat.boiling", p->name, m->name, hi / m->boiling_point, 1.0);
            if (v) {
                v->after_run = 1;
                snprintf(v->text, sizeof v->text,
                         "%s: '%s' reaches %.4g K, above its boiling point of %.4g K; "
                         "vaporisation is not modelled.",
                         p->name, m->name, hi, m->boiling_point);
            }
        }
        const HemProperty *tabs[3] = {&m->conductivity, &m->heat_capacity, &m->density};
        static const char *const names[3] = {"conductivity", "heat capacity", "density"};
        for (int t = 0; t < 3; ++t) {
            const HemProperty *pr = tabs[t];
            if (pr->n < 2) {
                continue;
            }
            const double t0 = pr->T[0], t1 = pr->T[pr->n - 1];
            if (hi > t1 || lo < t0) {
                const double out = fmax(hi - t1, t0 - lo);
                HemValidityWarning *v = warn(r, "heat.property_range", p->name, m->name, out, 0.0);
                if (v) {
                    v->after_run = 1;
                    snprintf(v->text, sizeof v->text,
                             "%s: '%s' reaches %.4g to %.4g K, outside its %s table (%.4g to "
                             "%.4g K); the property is held at the table's end value there.",
                             p->name, m->name, lo, hi, names[t], t0, t1);
                }
                break;
            }
        }
    }
}

void hem_validity_world(const HemScene *s, HemWorld *w, HemValidityReport *r) {
    if (!s || !w || !s->world) {
        return;
    }
    hem_world_sync(w);
    const double T = ambient(s);
    for (int i = 0; i < s->world->n_physics; ++i) {
        const HemPhysicsSpec *p = &s->world->physics[i];
        double lo[3], hi[3], cell = 0.0;
        if (module_box(s, p, lo, hi, &cell) != 0) {
            continue;
        }
        cJSON *cfg = cJSON_Parse(p->config ? p->config : "{}");
        const HemMaterialPhysics *mats[32];
        const int nm = materials_in(s, lo, hi, jstr(cfg, "background", NULL), mats, 32);
        if (strcmp(p->kind, "fluid") == 0) {
            world_fluid(p, cfg, w, T, r);
        } else if (strcmp(p->kind, "struct") == 0) {
            world_struct(s, p, w, mats, nm, T, r);
        } else if (strcmp(p->kind, "heat") == 0) {
            world_heat(s, p, w, mats, nm, r);
        }
        cJSON_Delete(cfg);
    }
}
