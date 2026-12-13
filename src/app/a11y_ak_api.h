/*
 * The AccessKit library, loaded at run time: a table of its functions the app calls through
 * (hem_ak.accesskit_node_new(...)). Only for files built with AccessKit.
 */
#ifndef HEM_APP_A11Y_AK_API_H
#define HEM_APP_A11Y_AK_API_H

#if defined(HEM_HAVE_ACCESSKIT)

#include <accesskit.h>
#include <stddef.h>

typedef struct HemAkApi {
#define HEM_AK_FN(ret, name, args) ret(*name) args;
#include "app/a11y_ak_fns.h"
#undef HEM_AK_FN
} HemAkApi;

extern HemAkApi hem_ak;

/** Load the library once (next to the app, in HEM.app/Contents/Frameworks, or where the
 *  system finds it). 0 when it and every function were found; otherwise -1, with the
 *  reason in `err`, and the app runs without screen-reader support. */
int hem_ak_load(char *err, size_t n);

#endif

#endif
