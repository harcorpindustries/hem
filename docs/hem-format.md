# HEM project file format (.hem)

A `.hem` file holds one HEM project: the scene, its materials, settings and workspace layout,
and optionally the state of a run and its recording, so a project reopens exactly as it was
left. This page specifies the container (the bytes on disk) and the contents of a project.
The reader is `src/io/hemfile.c`; the project layer that fills it is described under
[Project contents](#project-contents).

- **Media type:** `application/vnd.harcorp.hem`, a vendor-tree name after
  [RFC 6838](standards.md#media-types) (clause 3.2). It is not registered with IANA: the name is
  used as is, by HEM and by the file types it declares to the operating system
  ([below](#how-the-operating-system-recognises-a-hem-file)).
- **File extension:** `.hem`.
- **Format version:** 1.0.0. The version follows
  [Semantic Versioning 2.0.0](standards.md#semver): a new minor version only adds things older readers may skip,
  and a new major version is not readable by older HEM. Every later HEM opens every older file;
  a file that needs a newer HEM says which format and which HEM wrote it.

## Layout

All integers are little-endian. Offsets are from the start of the file.

| Part | Bytes | Contents |
| --- | --- | --- |
| Header | 16 | Signature `89 48 45 4D 0D 0A 1A 0A` (`\x89HEM\r\n\x1A\n`), then `u16` major, `u16` minor, `u16` patch of the format version, then `u16` flags (0) |
| Chunks | any | Each chunk's bytes, back to back, in the order they were written |
| Manifest | any | The manifest's JSON ([RFC 8259](standards.md#json)) text as one Zstandard ([RFC 8878](standards.md#zstd)) frame |
| Trailer | 64 | `u64` manifest offset, `u64` manifest bytes in the file, `u64` manifest bytes decoded, the SHA-256 digest ([FIPS 180-4](standards.md#sha2)) of the decoded manifest (32 bytes), then the signature `48 45 4D 2D 45 4E 44 1A` (`HEM-END\x1A`) |

The signature's first byte has the high bit set and it holds a CR LF pair and a Ctrl-Z, as the
PNG ([PNG 3rd ed. (W3C 2025)](standards.md#png)) signature does, so a file damaged by a text-mode transfer is recognised at once.
A reader finds the manifest from the trailer, so it can open a file of any size by reading
its first 16 and last 64 bytes and the manifest; chunks are read only when they are needed.

## Manifest

The manifest is a JSON object:

| Key | Type | Meaning |
| --- | --- | --- |
| `media_type` | string | `application/vnd.harcorp.hem` |
| `version` | string | The format version, `MAJOR.MINOR.PATCH`; must equal the header's |
| `requires` | string | The oldest format version a reader must support to read this file |
| `writer` | string | The program that wrote the file, as `HEM 1.10.0` |
| `created`, `modified` | string | When the project was first saved and when this file was written, as ISO 8601 ([ISO 8601-1:2019](standards.md#iso-8601)) UTC times of the form `YYYY-MM-DDThh:mm:ssZ` |
| `chunks` | array | One entry per chunk (below) |
| `meta` | object | Optional: what the project layer keeps about the file without reading chunks (state, title, times; see [Project contents](#project-contents)) |

Unknown keys are ignored, so a newer minor version can add keys.

Each chunk entry:

| Key | Type | Meaning |
| --- | --- | --- |
| `name` | string | Unique in the file; 1 to 128 bytes of `A–Z a–z 0–9 . _ -` and `/`, where `/` separates path segments, no segment is empty, `.` or `..`, and the name does not start or end with `/` |
| `dtype` | string | `bytes` (opaque), `json` (UTF-8 JSON text) or `f32` (little-endian IEEE 754 ([IEEE 754-2019](standards.md#ieee-754)) binary32 values, every one finite) |
| `filter` | string | `none`; `shuffle4`: the bytes of 4-byte values grouped by significance before compression (all first bytes, then all second bytes, and so on), lossless; or `quant`: binary32 values kept within an absolute error bound `e` (recordings only, never by default): each value `v` is stored as the 32-bit integer `q = floor(v / (2e) + 1/2)`, shuffled, and read back as the binary32 nearest to `q · 2e`, so it is within `e` of `v` (plus the binary32 rounding of the result). The bound is the entry's `attrs.error_bound` (required, `1e-30` to `1e30`) |
| `codec` | string | `zstd` (one Zstandard frame with its content size), or `none` (the bytes as they are, for data that is already compressed) |
| `offset` | integer | Where the chunk's bytes start |
| `stored` | integer | How many bytes it takes in the file |
| `size` | integer | How many bytes it has once decoded (and unfiltered) |
| `sha256` | string | The SHA-256 digest of the decoded, unfiltered bytes, as 64 lowercase hexadecimal digits |
| `required` | boolean | Optional, default `false`: a reader that does not know this chunk's `dtype`, `filter` or `codec` must refuse the file. A chunk that is not required is skipped by such a reader |
| `attrs` | object | Optional: what the project layer records with the chunk (its shape, unit, time) |

The digest covers the data after decoding, so it checks the compression, the filter and the
storage together; for `quant` it is the digest of the values as they read back. Binary32 values are little-endian on every machine; a reader on a
big-endian machine swaps them.

## Limits

Every reader applies these limits and refuses a file that breaks one, before it allocates
memory for it:

| Limit | Value |
| --- | --- |
| File size | 1 TiB |
| Decoded size of one chunk | 64 GiB |
| Chunks in a file | 65,536 |
| Decoded manifest | 16 MiB |
| Chunk name | 128 bytes |
| Zstandard window | 128 MiB (window log 27) |
| A JSON chunk, read whole | 64 MiB |

A caller that reads a chunk into memory gives its own limit as well (the project layer uses
the size its scene implies).

## Reading untrusted files

A `.hem` file may come from anyone, so the reader treats every byte as untrusted:

1. The signature, version and flags of the header are checked. A file of a newer major
   version is refused with the version it has.
2. The trailer must end with its signature and point at a manifest that lies between the
   header and the trailer and is no larger than the limit.
3. The manifest is decoded into a buffer of exactly the size the trailer gives, and its digest
   must match. It must be one JSON object with no NUL byte.
4. Its `media_type`, `version` (equal to the header's) and `requires` are checked: a file that
   requires a newer format is refused with the format it needs and the HEM that wrote it.
   `created` and `modified` must be valid times.
5. Every chunk entry is checked: a valid and unique name, known kinds (or not required), whole
   integers for the offsets and sizes, a 64-digit digest, and an extent inside the chunk area
   that overlaps no other chunk. A stored-as-is chunk has `stored` equal to `size`; binary32
   and shuffled chunks have sizes that are multiples of 4.
6. A chunk is decoded only when it is read, into a buffer of exactly `size` bytes: a frame that
   would decode to more is refused, and so is one that decodes to less or has bytes after its
   end. Its digest must match, and binary32 data must hold no NaN or infinity.

Each refusal says what is wrong. Nothing in the file can make the reader write outside its
buffers, allocate past the limits, or return data other than what was written: a change that
does not change the data (such as a Zstandard window size) reads back the same values, and
every other change is refused. `unit.hemfile` checks every one-byte change and every
truncation of a sample file, and the `hemfile` fuzz target ([Fuzzing](testing.md#fuzzing))
runs the reader on generated and mutated files.

## Writing safely

A file is written to `<name>.part` beside the target. When every chunk is written, the
manifest and trailer follow, the file is flushed to the disk (`fsync`, or `_commit` on
Windows), read back and checked chunk by chunk, and only then renamed over the target (an
atomic rename; `MoveFileEx` with write-through on Windows). A full disk, a crash or a power
cut while saving therefore leaves the previous file as it was, never a damaged one. A
failed or abandoned write removes the `.part` file.

## Compression

- Chunks are compressed with Zstandard at level 3 unless the writer asks for another level
  (1 to 19). Any level decodes with the same decoder.
- Binary32 arrays are shuffled (`shuffle4`) before compression: field values change slowly in
  space, so their exponent bytes repeat and compress well.
- Project state and run state are always stored losslessly. Data that is already compressed
  (a PNG thumbnail) is stored as is.
- Recordings are lossless by default. Optionally, the electric and magnetic fields of a
  recording are kept within an absolute bound each (`quant`); the bound is stored with every
  frame and shown wherever the frame is shown or exported. It is never used for the run's
  state, for probes, or for any result checked against a reference.

## Project contents

The project layer (`src/project/project.c`) decides which chunks a project has. The app, the
MCP ([MCP 2026-07-28](standards.md#mcp)) server and `hem-cli` all save and open projects through it. Chunk names a reader does not
know are skipped, unless they are marked `required`.

| Chunk | Kind | Required | Contents |
| --- | --- | --- | --- |
| `scene.json` | `json` | yes | The scene document: the same JSON as a scene file ([docs/scene-format.md](scene-format.md)), materials included. Mesh files are referenced by path, resolved against the project's folder, and must lie in it ([Security](#security)) |
| `settings.json` | `json` | no | The view and run settings, as the option set `project.settings` describes them (view, slice, 3D camera with its projection, `perspective` or `orthographic`, volume, run speed, particles, Flow and Sound views, selection, hidden objects) |
| `layout.json` | `json` | no | The workspace layout, as the option set `project.layout` describes it (column sizes, collapsed and hidden panels, focus, view and panel windows) |
| `thumbnail.png` | `bytes`, stored as is | no | A small PNG of the view |
| `history.json` | `json` | no | The undo history, only when Save's `history` is on (off by default, so a shared project holds no past edits): see [The undo history](#the-undo-history) |
| `meshes.json` | `json` | no | The mesh files the scene names, embedded: `[{"file", "chunk", "sha256"}]` (each file once) |
| `meshes/<n>` | `bytes` | no | A mesh file's bytes, as they are |
| `run/state.json` | `json` | yes | What the run is: `scene_sha256` (the SHA-256 ([FIPS 180-4](standards.md#sha2)) of the scene it ran, as normalised JSON with each mesh file named by its contents' digest, so a project moved to another folder or machine is the same scene), `em` (`backend` `cpu`, `gpu` or `multi_gpu`, `step`, `steps`) and `world` (`time`) |
| `run/em/<part>` | `f32` (shuffled) or `bytes` | yes | The time-domain electromagnetic solver's state: `step` and `counter`; the fields `E` and `H`; the absorbing layers' `psi_e`, `psi_h`; the plane wave's `inc_e`, `inc_h`; dispersive materials' `disp_p`, `disp_dp`; `port_v`, `dft` and `probes`; and, with charged particles, `pic/...` (positions and momenta in binary64, species, carries, collected charge, wall heat, counters and the random-number state; on the GPU its buffers and counters) |
| `run/world` | `bytes` | yes | The world's checkpoint ([docs/world.md](world.md#checkpoints)): its time, every module's state, every field and every coupling |
| `recording/index.json` | `json` | no | The recorded plane (`axis`, `index`, `width`, `height`), `steps` (the solver step of each frame, increasing), `interval`, `dt`, `error_bound_e` and `error_bound_h` (0: exact), `materials`, and `probes` (`count`, `steps`) |
| `recording/e/<frame>`, `recording/h/<frame>` | `f32` (shuffled, or `quant` within the bound) | no | Each frame's Ex, Ey, Ez and Hx, Hy, Hz on the plane, `width` × `height` values each |
| `recording/materials` | `bytes` | no | The plane's material indices (32-bit) |
| `recording/probes` | `f32` | no | Every probe at every recorded step, step by step, always exact |

Mesh files are embedded by default (Save's `meshes`: `embed`, or `reference` to name their
paths only), so a project opens on any machine. On opening, each embedded mesh is written once
to a cache folder (`HEM_MESH_CACHE`, else `hem-meshes` in the system's temporary folder) under
the name of its SHA-256 digest, checked against it, and the scene's mesh objects point at those
copies. A copy that was changed is written again.

The settings and layout belong to the app. `hem-cli` and the MCP server keep them unchanged
when they save a project they opened. A reader checks them against their option sets (the
same sets `options_schema` lists for agents); one that does not pass is left out with a
warning, and the project opens without it.

The manifest's `meta` object says what the project is without opening a chunk, so a list
of recent projects can show it at once:

| Key | Type | Meaning |
| --- | --- | --- |
| `title` | string | The scene's name |
| `state` | string | `new` (never run, or reset), `running` (saved during a run), `paused` (stopped part way), `done` (ran to its end) or `failed` |
| `error` | string | Why it failed |
| `step`, `steps` | integer | Electromagnetic run: steps done, and in all |
| `time`, `end_time` | number | World run: simulated seconds done, and to run |
| `has_run` | boolean | The file holds the run's state, so it can resume |
| `has_recording` | boolean | The file holds a recording, so it can replay |
| `autosave` | boolean | Written by autosave or crash recovery rather than by Save |
| `saved_by` | string | `app`, `cli` or `mcp` |
| `origin` | string | An autosave: the file the work belongs to (empty when it has none yet) |

Every value is checked when it is read: a wrong type or a value out of range reads as absent.

### The undo history

A project saved with `history` (Save's option; in the app Settings > Projects > Keep the undo
history when saving; off by default) reopens with its undo steps. `history.json` holds:

| Key | Type | Meaning |
| --- | --- | --- |
| `version` | integer | 1 |
| `position` | integer | How many of the steps are done; the rest can be redone |
| `steps` | array | Oldest first, each `{id, parent, label, site, time, calls, redo, undo}` |

Each step has an `id` (16 hexadecimal digits, unique across sessions), the `parent` step it
follows (`null` for the first one kept), its `label` ("Add object plate"), `site` (`app` or
`mcp`), `time` (seconds since 1970-01-01 UTC), the operator `calls` that made it
(`[{op, params}]`, absent for an edit picked up from the app's editors), and the `redo` and
`undo` JSON merge patches (RFC 7386) between the scene before
and after it. A history larger than the JSON chunk limit (64 MiB) keeps its newest steps.

On opening, the steps are taken only if they lead exactly to the saved scene: the undo
patches from the scene back to the first step, then the redo patches forward again, must give
the scene unchanged. A scene edited by other software after the save fails this, and the
project opens without its history and with a warning. Projects without the chunk open exactly
as before; readers that do not know it skip it.

### Replaying a recording

A project saved with its recording (Save's `recording`, on by default) replays and scrubs
without running again: the timeline's frames (all six field components on the recorded
plane) and every probe. Opening a project loads its recording into the timeline; mode
`replay` plays it from the first frame. A recording is exact unless Save is given an error
bound for the electric field (`recording_error_e`, V/m) or the magnetic field
(`recording_error_h`, A/m); then every value is within it, the bound is stored with every
frame, and it is shown wherever the frame is: beside the app's colour bar ("Recorded within
±…"), in MCP `project_recording` answers, and in the files `hem-cli project
export-recording` writes. The run's state and the probes are always exact.

The index is checked when it is read: the plane's size, increasing whole steps, at most
100,000 frames, bounds from 0 to 1e30, and every frame it names present with exactly the
plane's size.

### Resuming a run

A project saved during or after a run keeps the run's state (Save's `run` parameter, on by
default), losslessly: binary32 fields are stored exactly, and nothing is rounded. Opening it
brings the run back paused where it stopped (resume mode goes on at once), and the run then
continues bit for bit as a run that never stopped: every field, memory, probe, particle and
random-number state is the same. CI checks this for every engine and world module, on the
CPU and the GPU (`unit.resume`, `gpu.resume`), through `hem-cli` (`unit.cli_resume`) and MCP
(`unit.project`).

A resume is refused, with the reason, when the scene was changed after the run was saved
(its digest differs), when the run was saved on another backend (a CPU run resumes on the
CPU, a GPU run on the GPU; another GPU continues the same run but is not guaranteed to
round as the first one did), or when a part does not fit the scene's grid, particle store or
modules. Every part is checked before anything changes, so a refused resume leaves the open
run as it was. A run whose fields went unstable (NaN or infinity) is not saved; the project
keeps the scene and the state `failed`.

## Saving and opening

| Action | App | `hem-cli` | MCP |
| --- | --- | --- | --- |
| Save a project | File > Save, Save as… (Cmd/Ctrl+S, Cmd/Ctrl+Shift+S) | `project save SCENE -o FILE.hem` | `project_save` |
| Open a project or scene | File > Open… (Cmd/Ctrl+O), Open recent | `run`, `sparams` and `world` take a project in place of a scene | `project_open`, `scene_open` |
| Export the scene alone | File > Export > Scene (.json)… | `project export-scene FILE.hem -o scene.json` | `scene_save` |
| Inspect a project | the welcome screen's recent projects | `project info FILE.hem [--verify] [--json]` | `project_info` |
| Save a run to resume | File > Save (the run is kept unless the scene has edits not applied) | `run --stop-at K --save-project F.hem`, `world --save-project F.hem` | `project_save` with `job` or `world` |
| Resume a run | File > Open (paused), then Run; mode `resume` in MCP | `run F.hem --resume`, `world F.hem --resume` | `project_open` with mode `resume`, then `job_continue` or `world_run` |
| Autosave and recover | Settings > Projects > Autosave; "Recover unsaved work?" at the next start | `run --autosave MIN --save-project F.hem` | `project_autosave`, `project_recovery` (app link) |
| Record while running | the timeline records the plane on view; its budget shows under Run before the run starts | `run --record x\|y\|z:POS[:FRAMES] --save-project F.hem` (`--record-error-e`, `--record-error-h`) | `run` with `record` (`axis`, `position`, `frames`, `error_e`, `error_h`), then `project_save` with `job` |
| Replay a recording | File > Open, then the timeline; mode `replay` plays it | `project export-recording F.hem` (`--component C`, `--format png` or `csv`) | `project_recording`; `project_open` with mode `replay` in the app |

Outside the app, a run records through `src/project/recorder.c`: each frame is copied into a
queue of four and compressed (`hem_file_encode`: the same filters, codec and digest as
`hem_file_add`) on a worker thread while the run goes on, so the run waits only when the
worker is four frames behind, and memory holds compressed frames; saving writes them as they
are (`hem_file_add_encoded`). The app's recording stays on the GPU during the run and is
compressed when it is saved.

The parameters of Save and Open are the option sets `op.project.save` (path, whether to keep
the run and the recording, the recording's error bounds, compression level) and
`op.project.open` (path, mode `open`, `resume` or `replay`, and `allow_outside_meshes`, off
by default: [Security](#security)), shared by the app (File > Save and Settings > Projects),
`hem-cli` and MCP.

## Security

A `.hem` file may come from anyone. Besides the checks of [Reading untrusted
files](#reading-untrusted-files):

- **No executable content.** A project holds data only: JSON, numbers, images and mesh bytes.
  Nothing in it is run or loaded as code.
- **Digests give integrity, not authenticity.** Each chunk's SHA-256 ([FIPS
  180-4](standards.md#sha2)) and the manifest's digest detect damage and changes made after
  the file was written. They do not say who wrote it: anyone can write a valid project.
  Projects are not signed and not encrypted; send them over a channel you trust, and treat a
  project from someone else as you would any document from them.
- **Mesh paths.** The scene's mesh files must lie in the project's folder or below it, after
  every link is resolved, or be the project's own embedded meshes (their cached copies are
  named by their digest and checked against it). Any other path is refused by `hem-cli` and
  MCP unless the open allows it (`--allow-outside-meshes`, `allow_outside_meshes`), and the
  app asks, with **Don't load** as the default ([docs/scene-format.md](scene-format.md#security);
  path traversal, [CWE-22](standards.md#cwe); link following, CWE-59).
- **Privacy.** Save embeds mesh files by default, so a project carries their bytes. HEM embeds
  only meshes it loaded in this session with permission, never another file a scene's text
  names (CWE-200). The scene keeps the paths it was given, which can show folder and user
  names, and the manifest names the HEM that wrote the file (`writer`).

## How the operating system recognises a .hem file

The packages declare the `.hem` type to the operating system, so a double click on a project in
Finder, Explorer or a Linux file manager opens it in HEM, Open With lists HEM, and the file
shows a document icon: the HEM tile on a sheet of paper, drawn by `packaging/make_icons.py`
from the same design as the app icon.

| System | What declares the type | How the file reaches HEM |
| --- | --- | --- |
| macOS | `HEM.app`'s `Info.plist` exports the Uniform Type Identifier ([Apple Uniform Type Identifiers](standards.md#uti)) `com.harcorpindustries.hem.project` (conforms to `public.data` and `public.content`; extension `hem`; media type above; icon `hem-doc.icns`) and lists it in `CFBundleDocumentTypes` with role Editor and handler rank Owner. JSON scenes (`public.json`) are listed with rank Alternate: HEM appears under Open With for them but never becomes their default app | the "open documents" Apple event, at launch and while HEM runs; also a file dropped on HEM's icon in the Dock |
| Windows | the installer (`packaging/windows/hem.iss`) registers the ProgID ([Microsoft File Types and ProgIDs](standards.md#progid)) `HEM.Project` (name "HEM project", icon `hem-doc.ico`, verb Open running `"hem.exe" "%1"`), links `.hem` to it with content type `application/vnd.harcorp.hem`, and adds HEM to Open With. A per-user install writes them under `HKCU\Software\Classes`, an install for all users under `HKLM`; the uninstaller removes them | the command line `hem.exe "<path>"` |
| Linux | `packaging/linux/harcorp-hem.xml` gives the type to the Shared MIME-info ([Shared MIME-info 0.21](standards.md#shared-mime-info)) database: glob `*.hem` and the signature as magic; `hem.desktop` lists it under `MimeType` ([Desktop Entry Specification 1.5](standards.md#desktop-entry)) and starts `hem %f` | the command line `hem <path>` |

Installing on Linux: the `.tar.gz` holds the desktop entry, the type and the icons under
`share/`; `./install-desktop.sh` installs them for the current user (in `$XDG_DATA_HOME`,
by default `~/.local/share`, with `Exec` pointing at that folder's `hem`) and updates the
MIME and desktop databases; `./install-desktop.sh --uninstall` removes them. An AppImage
registers nothing by itself: it carries the type in `usr/share/mime/packages`, and the
user's AppImage integration tool (one that adds AppImages to the menu) registers it with the
desktop entry. Without such a tool, use the tarball, or choose HEM with Open With.

What HEM does with the file:

- **Same as File > Open.** The path joins one queue, which the app empties between frames
  through File > Open's code: the "Save changes?" question comes first when the open scene
  has unsaved changes, and the file is checked as any file from outside is
  ([Reading untrusted files](#reading-untrusted-files)): the limits, the digests and the
  scene checks apply, and nothing in it is ever run. A file that fails is refused with the
  same message as in File > Open, and the scene that was open stays.
- **One HEM.** On macOS the system sends the file to the HEM that runs. On Windows a launch
  whose command line is one path hands it to the HEM that runs (`src/platform/open_docs_win32.c`:
  a named mutex orders launches; the path goes by `WM_COPYDATA` to the running HEM's
  message-only window, which only processes of the same user session at the same or a higher
  integrity level can reach) and exits; a launch with options, or with no HEM running, opens
  its own window. On Linux each launch opens a window of its own.
- **One project at a time.** When several files are opened at once, HEM opens the last one
  and says in the log how many it left.
- Paths longer than 511 bytes are refused rather than shortened.
- **Any characters in the path.** HEM handles paths as UTF-8. On Windows it reads the command
  line in UTF-16 ([RFC 2781](standards.md#utf-16)) with `GetCommandLineW` and
  `CommandLineToArgvW` and converts each argument to UTF-8, instead of taking the C runtime's
  arguments in the legacy code page, where a character outside that page (a Chinese folder
  name, an emoji) arrives as a question mark (`src/platform/cmdline_utf8.c`). `hem.exe`,
  `hem-cli.exe` and `hem-mcp.exe` carry a manifest that makes UTF-8 their process code page
  (`activeCodePage`, [Microsoft UTF-8 code page](standards.md#utf8-code-page);
  `packaging/windows/utf8.manifest`), so the files open; on Windows older than 10 version
  1903, which ignores that setting, HEM keeps the C runtime's arguments. The path a second
  launch hands to the running HEM travels as UTF-16 too. A name with an unpaired surrogate
  has no UTF-8 form and is refused, not changed into another file's name.

Tests: `unit.open_docs` (the command line a file manager uses, and the queue),
`unit.cmdline_utf8` (UTF-16 to UTF-8 and back, the forwarded path, and on Windows the split of
a command line with non-ASCII paths against the system's own conversion) and
`tests/gui/open_document.py`: everywhere, a project on the command line opens, also from a
folder and with a file name in other scripts (Latin, Chinese, an emoji), and a damaged one is
refused; on Windows a second launch's path, the non-ASCII one too, is handed to the running
HEM; on macOS,
through LaunchServices with a scratch `HEM.app`, a launch to open a file and a file opened
while HEM runs. CI runs it as `gui.open_document` on Linux and as steps on Windows and macOS.
The release workflow checks the packages: the `Info.plist` keys and document icon, a silent
install and uninstall of the Windows installer (`packaging/windows/check_assoc.ps1`), and on
Linux the type in the AppImage and `install-desktop.sh` from the tarball.
