/*
 * The field catalogue: the canonical physical quantities modules exchange through the world
 * (temperature, heat source density, displacement, velocity, stress, pressure, density, electric
 * field, current density, species...), each with its SI unit, number of components and the
 * standard that defines it, and the table of which module kind publishes or needs which
 * quantity under which field name (its ports). docs/world.md, "Field catalogue".
 *
 * Every field a built-in module declares maps to one catalogue quantity, so the output of any
 * module is described the same way as the input of any other, and a coupling end may be written
 * with the quantity's name instead of the module's own field name ("heat.temperature" for
 * "heat.T", "em.heat_source_density" for "em.loss_density").
 */
#ifndef HEM_WORLD_QUANTITIES_H
#define HEM_WORLD_QUANTITIES_H

#include "hem/world.h"

typedef struct HemQuantity {
    const char *id;           /* "temperature" */
    const char *unit;         /* canonical SI unit string: "K" */
    int components;           /* 1, 3 (x, y, z) or 6 (xx, yy, zz, yz, xz, xy); 0: any */
    const char *symbol;       /* "T" */
    const char *title;        /* "Thermodynamic temperature" */
    const char *standard;     /* "ISO 80000-5:2019", or "" for a quantity HEM defines itself */
    HemTransferMode transfer; /* how a coupling should move it between grids */
    int power;                /* 1: a power density; couplings count the energy it carries */
} HemQuantity;

typedef struct HemFieldPort {
    const char *kind;     /* module kind: "heat" */
    const char *field;    /* the module's own field name: "T" ("*": any other it publishes) */
    const char *quantity; /* catalogue id */
    int provided;         /* 1: the module publishes it; 0: the module needs it */
    const char *when;     /* when the module declares it: "always", or the condition */
} HemFieldPort;

int hem_quantity_count(void);
const HemQuantity *hem_quantity_at(int index);
const HemQuantity *hem_quantity_find(const char *id);

int hem_field_port_count(void);
const HemFieldPort *hem_field_port_at(int index);
/* The port of a module kind's field (exact field name; "*" ports match any other published
 * field), or NULL. */
const HemFieldPort *hem_field_port_find(const char *kind, const char *field, int provided);

/* The catalogue quantity of a field a module of `kind` declared, by its name, unit and
 * direction; NULL when the kind declares no port for it. A field matched by a "*" port is
 * classified by its unit (mol/m^3: amount_concentration, 1: mass_fraction, else
 * passive_scalar). */
const HemQuantity *hem_field_port_quantity(const char *kind, const char *field, const char *unit,
                                           int provided);

/* A field name of a module of `kind`, which may be a catalogue id: the module's own field name
 * for that quantity in the given direction (1 published, 0 needed, -1 published first, then
 * needed), or NULL when `name` is no quantity the kind has a port for. */
const char *hem_field_port_resolve(const char *kind, const char *name, int provided);

#endif
