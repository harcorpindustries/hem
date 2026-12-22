/*
 * Coupling advice in the health list (DESIGN.md, "One health list" and rule A.4; docs/world.md,
 * "Couplings found, not only declared"): under the pre-run checks, each place where two physics
 * of the scene interact, as one row: what HEM saw, the estimate, and its buttons (Couple, Turn
 * on <module>, Not now). Applying or dismissing is one undo step, through the same operator
 * calls as MCP's coupling_apply and coupling_dismiss. Then the validity warnings (docs/world.md,
 * "Validity limits"): where the scene, or the world once it stands still, leaves a model's
 * range, with the model to use instead, the same list as MCP's validity_check.
 */
#ifndef HEM_APP_COUPLINGS_UI_H
#define HEM_APP_COUPLINGS_UI_H

#include "app/app.h"

/* Draw the advice and validity rows in the current panel (nothing when there is none). */
void hem_app_couplings_block(App *app);

#endif
