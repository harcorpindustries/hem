/*
 * HEM_API marks the functions of the public API.
 *
 * Shared library (default for SDK users): nothing to define. Static linking against the
 * hem_core archive: define HEM_STATIC (the hem::hem_static CMake target does this).
 *
 * Copyright (c) 2026 Harcorp Industries. All rights reserved.
 */
#ifndef HEM_EXPORT_H
#define HEM_EXPORT_H

#if defined(HEM_STATIC)
#define HEM_API
#elif defined(_WIN32)
#if defined(HEM_BUILDING_SHARED)
#define HEM_API __declspec(dllexport)
#else
#define HEM_API __declspec(dllimport)
#endif
#elif defined(__GNUC__) || defined(__clang__)
#define HEM_API __attribute__((visibility("default")))
#else
#define HEM_API
#endif

#endif /* HEM_EXPORT_H */
