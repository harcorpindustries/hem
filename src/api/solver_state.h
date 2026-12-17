/*
 * A solver's run state, for project checkpoints (src/project/run.c). Not part of the public
 * API: hem-cli and the MCP server reach it through src/.
 */
#ifndef HEM_API_SOLVER_STATE_H
#define HEM_API_SOLVER_STATE_H

#include "hem/solver.h"

#include <stddef.h>

struct HemState;

/** "cpu", "gpu" or "multi_gpu": a state resumes only on the backend that saved it. */
const char *hem_solver_state_backend(const HemSolver *sv);
/** Read the whole run state (waits for the GPU). Refused while E^2 is being averaged. 0, or
 *  -1 with a message. */
int hem_solver_state_get(HemSolver *sv, struct HemState *st, char *err, size_t err_size);
/** Take a saved state back (checked against this solver's setup first). 0, or -1 with a
 *  message; on several GPUs a refusal part way leaves the solver to be started again. */
int hem_solver_state_set(HemSolver *sv, const struct HemState *st, char *err, size_t err_size);

#endif
