/*
 * The field catalogue and the module kinds' ports (quantities.h). docs/world.md, "Field
 * catalogue".
 */
#include "world/quantities.h"

#include "world/world_internal.h"

#include <string.h>

#define TRI HEM_TRANSFER_TRILINEAR
#define CON HEM_TRANSFER_CONSERVATIVE

/* clang-format off */
static const HemQuantity k_quantities[] = {
    /* thermal */
    {"temperature", "K", 1, "T", "Thermodynamic temperature", "ISO 80000-5:2019", TRI, 0},
    {"heat_source_density", "W/m^3", 1, "q", "Heat source density: power released as heat per volume (absorbed electromagnetic power, particle impact heat, heat from a wall)", "ISO 80000-5:2019", CON, 1},
    {"energy_density", "J/m^3", 1, "w", "Energy per volume", "ISO 80000-4:2019", CON, 0},
    /* mechanics and kinematics */
    {"displacement", "m", 3, "u", "Displacement from the reference configuration", "ISO 80000-3:2019", TRI, 0},
    {"velocity", "m/s", 3, "v", "Velocity of the material (a fluid, a solid, a body)", "ISO 80000-3:2019", TRI, 0},
    {"acceleration", "m/s^2", 3, "g", "Acceleration of free fall (the environment's gravity)", "ISO 80000-3:2019", TRI, 0},
    {"vorticity", "1/s", 3, "omega", "Vorticity, the curl of the velocity", "ISO 80000-3:2019", TRI, 0},
    {"stress", "Pa", 6, "sigma", "Cauchy stress tensor: xx, yy, zz, yz, xz, xy", "ISO 80000-4:2019", TRI, 0},
    {"equivalent_stress", "Pa", 1, "sigma_vM", "Von Mises equivalent stress", "ISO 80000-4:2019", TRI, 0},
    {"yield_utilisation", "1", 1, "sigma_vM/R_e", "Equivalent stress over the material's yield strength", "ISO 80000-4:2019", TRI, 0},
    {"force_density", "N/m^3", 3, "f", "Force per volume acting on a body", "ISO 80000-4:2019", CON, 0},
    {"pressure", "Pa", 1, "p", "Pressure (gauge where the module says so)", "ISO 80000-4:2019", TRI, 0},
    {"density", "kg/m^3", 1, "rho", "Mass density", "ISO 80000-4:2019", TRI, 0},
    {"mach_number", "1", 1, "Ma", "Mach number: flow speed over the speed of sound", "ISO 80000-11:2019", TRI, 0},
    {"aeroacoustic_source", "Pa/m^2", 1, "d2Tij", "Lighthill's aeroacoustic source term, the double divergence of the Lighthill stress tensor", "", TRI, 0},
    {"body_index", "1", 1, "id", "Which rigid body covers a cell (1-based; 0: none)", "", TRI, 0},
    /* acoustics */
    {"sound_pressure", "Pa", 1, "p", "Sound pressure", "ISO 80000-8:2020", TRI, 0},
    {"sound_particle_velocity", "m/s", 3, "v", "Sound particle velocity", "ISO 80000-8:2020", TRI, 0},
    {"sound_pressure_rms", "Pa", 1, "p_rms", "Root-mean-square sound pressure", "ISO 80000-8:2020", TRI, 0},
    {"sound_pressure_level", "1", 1, "L_p", "Sound pressure level, in decibels re 20 uPa", "ISO 80000-8:2020", TRI, 0},
    /* electromagnetics */
    {"electric_field", "V/m", 3, "E", "Electric field strength (instantaneous)", "IEC 80000-6:2022", TRI, 0},
    {"electric_field_rms", "V/m", 3, "E_rms", "Root-mean-square electric field strength of a time-harmonic field, per component", "IEC 80000-6:2022", TRI, 0},
    {"magnetic_field_strength", "A/m", 3, "H", "Magnetic field strength (instantaneous)", "IEC 80000-6:2022", TRI, 0},
    {"magnetic_flux_density", "T", 3, "B", "Magnetic flux density (the environment's magnetic field)", "IEC 80000-6:2022", TRI, 0},
    {"current_density", "A/m^2", 3, "J", "Electric current density (instantaneous)", "IEC 80000-6:2022", CON, 0},
    {"current_density_rms", "A/m^2", 3, "J_rms", "Root-mean-square conduction current density of a time-harmonic field, per component", "IEC 80000-6:2022", CON, 0},
    /* radiation */
    {"irradiance", "W/m^2", 1, "E_e", "Irradiance from a distant source", "ISO 80000-7:2019", TRI, 0},
    /* species and scalars */
    {"amount_concentration", "mol/m^3", 1, "c", "Amount-of-substance concentration of a species", "ISO 80000-9:2019", TRI, 0},
    {"mass_fraction", "1", 1, "w", "Mass fraction of a species", "ISO 80000-9:2019", TRI, 0},
    {"number_density", "1/m^3", 1, "n", "Number of particles per volume", "ISO 80000-9:2019", CON, 0},
    {"mass_concentration", "kg/m^3", 1, "gamma", "Mass of a dispersed phase (particles, droplets) per volume of the mixture", "ISO 80000-9:2019", CON, 0},
    {"volume_fraction", "1", 1, "phi", "Volume of a dispersed phase per volume of the mixture", "ISO 80000-9:2019", TRI, 0},
    {"passive_scalar", "", 1, "phi", "A transported scalar in the unit its module gives (smoke, a pollutant)", "", TRI, 0},
};

/* Every field each built-in module kind declares. A module may give a field another unit with
 * the same dimensions; the catalogue's unit is the canonical spelling. */
static const HemFieldPort k_ports[] = {
    {"em", "loss_density", "heat_source_density", 1, "always"},
    {"em", "e_rms", "electric_field_rms", 1, "always"},
    {"em", "j_rms", "current_density_rms", 1, "always"},
    {"em", "temperature", "temperature", 0, "a coupling feeds it (temperature-dependent materials)"},
    {"source", "q", "heat_source_density", 1, "always"},
    {"relaxation", "source", "heat_source_density", 0, "always"},
    {"relaxation", "u", "energy_density", 1, "always"},
    {"heat", "T", "temperature", 1, "always"},
    {"heat", "source", "heat_source_density", 0, "a coupling feeds it"},
    {"particles", "wall_heat", "heat_source_density", 1, "always"},
    {"acoustics", "p", "sound_pressure", 1, "always"},
    {"acoustics", "v", "sound_particle_velocity", 1, "always"},
    {"acoustics", "p_rms", "sound_pressure_rms", 1, "always"},
    {"acoustics", "spl", "sound_pressure_level", 1, "always"},
    {"acoustics", "temperature", "temperature", 0, "a coupling feeds it, or the environment gives it"},
    {"fluid", "u", "velocity", 1, "always"},
    {"fluid", "p", "pressure", 1, "always"},
    {"fluid", "rho", "density", 1, "always"},
    {"fluid", "vorticity", "vorticity", 1, "always"},
    {"fluid", "lighthill", "aeroacoustic_source", 1, "always"},
    {"fluid", "mach", "mach_number", 1, "solver compressible"},
    {"fluid", "T", "temperature", 1, "thermal is not none"},
    {"fluid", "wall_heat", "heat_source_density", 1, "thermal is not none"},
    {"fluid", "*", "passive_scalar", 1, "for each of its scalars"},
    {"fluid", "gravity", "acceleration", 0, "thermal boussinesq with gravity from the environment"},
    {"fluid", "wall_temperature", "temperature", 0, "a coupling feeds it"},
    {"struct", "u", "displacement", 1, "always"},
    {"struct", "v", "velocity", 1, "always"},
    {"struct", "stress", "stress", 1, "always"},
    {"struct", "von_mises", "equivalent_stress", 1, "always"},
    {"struct", "yield_ratio", "yield_utilisation", 1, "always"},
    {"struct", "temperature", "temperature", 0, "static analysis with temperature from a coupling"},
    {"struct", "gravity", "acceleration", 0, "static analysis with gravity from the environment"},
    {"rigid", "body_id", "body_index", 1, "always"},
    {"rigid", "velocity", "velocity", 1, "always"},
    {"rigid", "gravity", "acceleration", 0, "gravity from the environment"},
    {"rigid", "force_density", "force_density", 0, "a coupling feeds it"},
    {"lagrangian", "number_density", "number_density", 1, "always"},
    {"lagrangian", "mass_density", "mass_concentration", 1, "always"},
    {"lagrangian", "volume_fraction", "volume_fraction", 1, "always"},
    {"lagrangian", "velocity", "velocity", 1, "always"},
    {"lagrangian", "gravity", "acceleration", 0, "gravity from the environment"},
    {"lagrangian", "carrier_velocity", "velocity", 0, "a coupling feeds it (drag by a carrier flow)"},
};
/* clang-format on */

#define NQ ((int)(sizeof k_quantities / sizeof k_quantities[0]))
#define NP ((int)(sizeof k_ports / sizeof k_ports[0]))

int hem_quantity_count(void) {
    return NQ;
}

const HemQuantity *hem_quantity_at(int index) {
    return index >= 0 && index < NQ ? &k_quantities[index] : NULL;
}

const HemQuantity *hem_quantity_find(const char *id) {
    for (int i = 0; id && i < NQ; ++i) {
        if (strcmp(k_quantities[i].id, id) == 0) {
            return &k_quantities[i];
        }
    }
    return NULL;
}

int hem_field_port_count(void) {
    return NP;
}

const HemFieldPort *hem_field_port_at(int index) {
    return index >= 0 && index < NP ? &k_ports[index] : NULL;
}

const HemFieldPort *hem_field_port_find(const char *kind, const char *field, int provided) {
    if (!kind || !field) {
        return NULL;
    }
    const HemFieldPort *any = NULL;
    for (int i = 0; i < NP; ++i) {
        const HemFieldPort *p = &k_ports[i];
        if (strcmp(p->kind, kind) != 0 || (provided >= 0 && p->provided != provided)) {
            continue;
        }
        if (strcmp(p->field, field) == 0) {
            return p;
        }
        if (strcmp(p->field, "*") == 0 && !any) {
            any = p;
        }
    }
    return any;
}

const HemQuantity *hem_field_port_quantity(const char *kind, const char *field, const char *unit,
                                           int provided) {
    const HemFieldPort *p = hem_field_port_find(kind, field, provided);
    if (!p) {
        return NULL;
    }
    if (strcmp(p->field, "*") == 0 && unit) {
        if (hem_unit_compatible(unit, "mol/m^3")) {
            return hem_quantity_find("amount_concentration");
        }
        if (hem_unit_compatible(unit, "1")) {
            return hem_quantity_find("mass_fraction");
        }
    }
    return hem_quantity_find(p->quantity);
}

const char *hem_field_port_resolve(const char *kind, const char *name, int provided) {
    if (!kind || !name || !hem_quantity_find(name)) {
        return NULL;
    }
    for (int pass = 0; pass < 2; ++pass) {
        const int want = provided >= 0 ? provided : pass == 0;
        for (int i = 0; i < NP; ++i) {
            const HemFieldPort *p = &k_ports[i];
            if (p->provided == want && strcmp(p->kind, kind) == 0 && strcmp(p->field, "*") != 0 &&
                strcmp(p->quantity, name) == 0) {
                return p->field;
            }
        }
        if (provided >= 0) {
            break;
        }
    }
    return NULL;
}

const char *hem_world_field_quantity(const HemWorld *w, int field) {
    if (!w || field < 0 || field >= w->nfields) {
        return "";
    }
    const Field *f = &w->field[field];
    const Module *m = &w->module[f->info.module];
    const char *dot = strchr(f->info.name, '.');
    const HemQuantity *q = hem_field_port_quantity(m->cls.name, dot ? dot + 1 : f->info.name,
                                                   f->info.unit, f->info.provided);
    return q ? q->id : "";
}
