# C coding standard

HEM's C code follows the procedure of the SEI CERT C ([SEI CERT C (2016)](standards.md#sei-cert-c)) Coding Standard, uses MISRA C ([MISRA C:2025](standards.md#misra-c)) as
guidance, and is checked against the CWE Top 25 ([2025 CWE Top 25](standards.md#cwe-top-25)) Most Dangerous Software Weaknesses. This page
says which editions, how CI checks them, and every deliberate exception (a *deviation*) with
its reason. It names guidelines by their identifiers only: the standards' own text is not
reproduced here, and CI prints identifiers only.

## Editions

| Standard | Edition HEM follows | Status (checked 2026-12-10) | Notes |
| --- | --- | --- | --- |
| ISO/IEC 9899 (the C language) | [ISO/IEC 9899:2011 (C11)](standards.md#c-language), built as C11 | C23 (ISO/IEC 9899:2024) is the latest | See [Why C11 and not C23](#why-c11-and-not-c23). |
| [SEI CERT C Coding Standard](https://cmu-sei.github.io/secure-coding-standards/sei-cert-c-coding-standard/) | 2016 edition (the last published book), plus the rules of the living web edition that clang-tidy implements | The web edition is a work in progress; the 2016 edition is the latest release | The 2016 edition covers C11, which matches HEM. |
| MISRA C | Guidance only; checked against MISRA C:2012 with amendments 1 and 2 | MISRA C:2025 (March 2025) is the latest edition | See [MISRA C](#misra-c). |
| [CWE Top 25](https://cwe.mitre.org/top25/archive/2025/2025_cwe_top25.html) | 2025 list (MITRE and CISA, December 2025) | Latest | Used to rank findings, not as a rule set. |

### Why C11 and not C23

C23 is the newest C standard, but it is not yet the best choice for HEM. MSVC has no
`/std:c23` switch: its `/std:clatest` mode enables the C23 features it has so far, including
some that are still experimental ([MSVC `/std` documentation](https://learn.microsoft.com/en-us/cpp/build/reference/std-specify-language-standard-version)).
HEM builds with `-Werror` or `/WX` on GCC, Clang and MSVC, so it needs one standard mode that
all three support in full. C17 only fixes defects in C11, and MSVC treats `/std:c11` and
`/std:c17` the same apart from `__STDC_VERSION__`. HEM stays on C11 and moves to C23 once
MSVC ships a stable `/std:c23` mode. The monthly standards review checks for it.

## How CI checks the code

The checks run in the `analyze` job of `.github/workflows/ci.yml` on `ubuntu-24.04`, plus
the compilers' own warnings on every build. The MISRA C add-on is slow, so it runs in its own
workflow, `.github/workflows/misra.yml` (45-minute limit): pull requests check the C files they
change, and a nightly run checks all of `src/`.

| Check | Tool | Gate |
| --- | --- | --- |
| Compiler warnings | GCC and Clang `-Wall -Wextra -Wshadow -Wstrict-prototypes`, MSVC `/W4` | Fail (`-Werror`, `/WX`) |
| Sanitizers | AddressSanitizer, UndefinedBehaviorSanitizer, ThreadSanitizer | Fail |
| SEI CERT C | clang-tidy 18 `cert-*`, configured by `tools/clang-tidy-cert.yaml` | Fail on the checks matched by `tools/cert_gate.txt`; the rest are reported |
| Bug-prone patterns | clang-tidy `clang-analyzer-*` and `bugprone-*` | Reported |
| General defects | cppcheck `warning,portability` | Fail |
| MISRA C | cppcheck MISRA add-on (`misra.yml`) | Reported (guidance only) |
| CWE Top 25 | CWE ids from cppcheck findings, ranked by the 2025 list | Reported |
| Microsoft code analysis | MSVC `/analyze` | Reported |

`tools/analysis_summary.py` writes the job summaries: findings per CERT check (analyze job),
and per MISRA C guideline and per CWE id with the CWE Top 25 entries marked (MISRA workflow).
The raw reports are in the `analysis-reports` and `misra-report` artifacts. The script fails the job when a gated CERT check has a finding,
or when an analyser's report is missing or unreadable, so an analyser that did not run never
looks like a clean report.

### Adding a gated check

When a reported CERT check reaches zero findings, remove its `!` line from
`tools/cert_gate.txt` in the same pull request, so it stays at zero.

## Deviations

A deviation is a deliberate, reviewed exception. Each one is recorded here, and the code
marks each place it applies with a `NOLINT` comment naming the check, or the clang-tidy
configuration names it.

| Id | Guideline | Scope | Reason |
| --- | --- | --- | --- |
| D1 | CERT ERR33-C | `printf`-family and character output functions (`fprintf`, `snprintf`, `vsnprintf`, `fputc`, `fputs` and the wide and `_s` forms), left out of the check's function list in `tools/clang-tidy-cert.yaml` | Writing to a stream records an error in the stream, so a file is checked once, when it is closed (the `fclose` result) or with `ferror`. Checking every write call adds noise without finding more errors. `snprintf` into a fixed buffer truncates on purpose for display text; where truncation would change the meaning, as for a path or a command, the result must be checked. All other functions in the check's default list are still checked. |
| D2 | CERT DCL37-C (and DCL51-CPP, its C++ alias) | `_POSIX_C_SOURCE`, `_XOPEN_SOURCE`, `_GNU_SOURCE`, `_DEFAULT_SOURCE`, `_DARWIN_C_SOURCE`, `_XDisplay` | These names are reserved for the implementation, and the implementation tells programs to use them: POSIX feature-test macros select the system interfaces, and `_XDisplay` is the X11 display type, declared as X11 names it. |
| D3 | CERT ENV33-C | `hem_open_url` (`src/app/menu.c`), the Linux file dialogs (`src/platform/file_dialog.c`), the screen recording (`src/app/main_app.c`) | Opening a web address, showing the desktop's file dialog and starting `ffmpeg` need a command processor. Nothing typed by a user reaches the shell unquoted: addresses are fixed `http(s)` strings with shell characters refused, program names come from a fixed list, and paths are quoted by `hem_shell_quote`, which refuses what it cannot quote safely. |
| D4 | MISRA C (all) | Whole code base | MISRA C is written for embedded, safety-related systems. HEM is a desktop and server application that allocates memory at run time, uses standard I/O and calls GPU and windowing libraries, which several MISRA C guidelines rule out by design (for example the guidelines on dynamic memory and on the standard I/O library). HEM uses MISRA C to find questionable code, and fixes a finding when the fix makes the code clearer or safer. It does not claim MISRA C compliance. |
| D5 | CERT recommendations on bounds-checking interfaces | MSVC builds (`_CRT_SECURE_NO_WARNINGS` in `cmake/HemWarnings.cmake`) | The `_s` functions of C11 Annex K are optional and are not available on GCC, Clang or macOS libc. HEM uses the portable standard functions with explicit sizes everywhere, so MSVC's advice to switch to the `_s` forms is turned off. |

## MISRA C

The open-source cppcheck MISRA add-on checks MISRA C:2012 with amendments 1 and 2 (143
guidelines). It does not check MISRA C:2023 or MISRA C:2025, the latest edition: only
commercial tools do. HEM therefore uses MISRA C as guidance (deviation D4): CI reports the
findings per guideline number and does not fail on them. Moving to the 2025 edition would
need a paid checker.

The add-on prints guideline numbers only, because MISRA does not allow its rule texts to be
shipped. Readers with a licensed copy of MISRA C can look the numbers up.

## CWE Top 25

The CWE Top 25 ranks weaknesses by how often and how badly they appear in real
vulnerabilities. The 2025 entries that matter most for C code are memory safety (CWE-787,
CWE-125, CWE-120, CWE-121, CWE-122, CWE-416, CWE-476), input handling (CWE-20, [CWE-22](standards.md#cwe),
CWE-78, CWE-77) and resource limits (CWE-770). The job summary marks every cppcheck finding
whose CWE id is on the list. The sanitizer jobs cover the memory-safety entries at run time,
and the MCP ([MCP 2026-07-28](standards.md#mcp)) server's limits (`src/mcp/limits.c`) cover CWE-770.

## Writing code that passes

- Check the result of every function that can fail, except the output functions of D1. When
  a file is written, check the `fclose` result.
- Parse numbers with `hem_parse_int`, `hem_parse_long`, `hem_parse_double` and the list forms
  in `src/io/parse_num.h`: they refuse text that is not a number, trailing characters, values
  out of range, NaN and infinity. Do not use `atoi`, `atol`, `atof` or `sscanf` to convert
  numbers.
- Use integer loop counters. Compute a floating-point value from the counter in the loop body.
- Compare structures and floating-point values member by member, never with `memcmp`.
- Do not start a command processor (`system`, `popen`). If there is no other way, quote every
  argument with `hem_shell_quote`, add a deviation to D3 and mark the call with
  `NOLINT(cert-env33-c)`.
- Do not declare names that start with an underscore, or with two, or with an underscore and a
  capital letter.
