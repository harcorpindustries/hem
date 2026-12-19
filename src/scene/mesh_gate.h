/*
 * Which mesh files a document may name (docs/scene-format.md, "Security").
 *
 * A scene file or a project names its mesh files by path. Such a path is followed only when,
 * resolved with every symbolic link (realpath; GetFinalPathNameByHandleW on Windows), it lies
 * in the document's own folder or below it (CWE-22, CWE-59), or when it is a copy of a mesh
 * the project embeds (the mesh cache: named by its SHA-256, and checked against it). A path
 * anywhere else is "outside": it is loaded only when the person opening the document says so,
 * for that open only. Mesh files are always regular files, never devices or pipes.
 *
 * Every mesh this process loads is remembered (by resolved path): a project embeds the bytes
 * of such a mesh only, so saving cannot copy a file that was never loaded with permission into
 * a project (CWE-200).
 */
#ifndef HEM_SCENE_MESH_GATE_H
#define HEM_SCENE_MESH_GATE_H

#include "hem/scene.h"

#include <stddef.h>
#include <stdio.h>

/** What a document load does with a mesh file outside the document's folder. */
typedef enum HemMeshPolicy {
    HEM_MESH_REFUSE = 0, /* the document does not load; the error names each such file */
    HEM_MESH_SKIP,       /* the document loads without those mesh objects */
    HEM_MESH_ALLOW       /* they load too: the person opening it said so, for this open only */
} HemMeshPolicy;

#define HEM_MESH_GATE_LIST 8    /* outside files listed by name */
#define HEM_MESH_GATE_PATH 1024 /* bytes of each listed path */

/** A document load's mesh policy, and what it found. Zeroed: refuse. */
typedef struct HemMeshGate {
    HemMeshPolicy policy;
    int n_outside; /* mesh objects whose file is outside (all of them) */
    int n_listed;  /* distinct files in `outside` */
    char outside[HEM_MESH_GATE_LIST][HEM_MESH_GATE_PATH]; /* resolved paths */
} HemMeshGate;

/** Where a mesh path from a document leads. */
typedef enum HemMeshPlace {
    HEM_MESH_PLACE_INSIDE = 0, /* in the document's folder or below it */
    HEM_MESH_PLACE_CACHE,      /* an embedded mesh's checked copy in the mesh cache */
    HEM_MESH_PLACE_OUTSIDE,    /* anywhere else */
    HEM_MESH_PLACE_MISSING,    /* nothing there (or it cannot be resolved) */
    HEM_MESH_PLACE_NOT_FILE    /* a folder, device, pipe or socket: never a mesh */
} HemMeshPlace;

/* ------------------------------------------------------------------ paths (pure strings) */

/** 1 when `path` is absolute in the given style: POSIX ("/..."), or Windows when `windows`
 *  ("C:\...", "C:/...", "\\server\share\...", "\\?\...", or "\..." / "/..." on the current
 *  drive; "C:name" is drive-relative and counts as absolute too, never as inside a folder). */
int hem_path_is_absolute_style(const char *path, int windows);
/** hem_path_is_absolute_style for this system. */
int hem_path_is_absolute(const char *path);
/** 1 when `path` lies strictly below the folder `dir` (both resolved: no "." or ".." parts,
 *  no links). '/' and '\' are the same separator in the Windows style, and letters compare
 *  without case there. */
int hem_path_within_style(const char *dir, const char *path, int windows);
int hem_path_within(const char *dir, const char *path);
/** The folder part of `file` with a trailing separator ("" when it has none). */
void hem_path_dir_of(const char *file, char *out, size_t size);

/* ------------------------------------------------------------------ files */

/** `path` with every link and "." / ".." resolved, as an absolute path: realpath on POSIX,
 *  GetFinalPathNameByHandleW on Windows (without its "\\?\" prefix). 0, or -1 when it does
 *  not exist or cannot be resolved. */
int hem_path_resolve(const char *path, char *out, size_t size);
/** Open `path` for reading when it is a regular file (never blocks on a pipe or device);
 *  NULL with the reason otherwise. */
FILE *hem_open_regular(const char *path, char *why, size_t why_size);

/** The mesh cache folder (HEM_MESH_CACHE, else hem-meshes in the temporary folder); created
 *  when `create`. 0, or -1. */
int hem_mesh_cache_dir(char *out, size_t size, int create);
/** 1 when the resolved path is an embedded mesh's copy in the mesh cache: its name is a
 *  SHA-256 in lowercase hexadecimal plus ".stl" and its contents have that digest. */
int hem_mesh_cache_holds(const char *resolved);

/** Where the mesh path `file`, named by a document whose folder is `doc_dir` (from
 *  hem_path_dir_of; "" for the working folder), leads; the resolved path goes to `resolved`
 *  (when it exists). */
HemMeshPlace hem_mesh_place(const char *doc_dir, const char *file, char *resolved, size_t size);

/* ------------------------------------------------------------------ loaded meshes */

/** Remember that the mesh file at `resolved` was loaded (hem_mesh_load_stl does this). */
void hem_mesh_mark_loaded(const char *resolved);
/** 1 when the file at `path` (resolved here) was loaded as a mesh by this process. */
int hem_mesh_was_loaded(const char *path);

/* ------------------------------------------------------------------ document loads */

/** hem_scene_load_json with the mesh policy in `gate` (NULL: refuse), which also gets the
 *  outside files found. */
int hem_scene_load_json_gated(const char *path, HemScene *s, HemMeshGate *gate, char *err,
                              size_t err_size);
/** hem_scene_parse_json_in with the mesh policy in `gate` (NULL: refuse). */
int hem_scene_parse_json_in_gated(const char *text, const char *file, HemScene *s,
                                  HemMeshGate *gate, char *err, size_t err_size);
/** The outside files of a document without loading it (`gate`'s policy is not used): the
 *  number found, or -1 when the text is not JSON. */
int hem_scene_outside_meshes(const char *text, const char *file, HemMeshGate *gate);
/** Count an outside file in `gate` and list it (each file once). */
void hem_mesh_gate_add(HemMeshGate *gate, const char *resolved);
/** hem_scene_outside_meshes of a scene file: the number found, or -1 when it cannot be read
 *  as JSON (its load then says why). */
int hem_scene_file_outside_meshes(const char *path, HemMeshGate *gate);
/** "'a', 'b' and 3 more" for a message. */
void hem_mesh_gate_list(const HemMeshGate *gate, char *out, size_t size);

#endif
