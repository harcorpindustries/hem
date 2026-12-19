# Security policy

## Supported versions

HEM follows Semantic Versioning 2.0.0. Security fixes go into the latest 1.x minor release
and ship as a patch release (for example 1.6.1). Older minor releases are not patched;
please update to the latest release.

| Version | Supported |
| --- | --- |
| Latest 1.x minor | Yes |
| Earlier 1.x minors | No |
| 0.x | No |

## Reporting a vulnerability

Please report vulnerabilities privately through GitHub:
[Report a vulnerability](https://github.com/harcorpindustries/hem/security/advisories/new)
(Security tab, "Report a vulnerability"). Don't open a public issue.

Include:

- the HEM version (`hem-cli --version`) and the operating system;
- the component: the app, `hem-cli`, `hem-mcp` (stdio or HTTP) or the C SDK;
- steps or a scene file that reproduce the problem, and what an attacker gains.

What to expect:

- an acknowledgement within 5 working days;
- an assessment, with a severity rating (CVSS v4.0), within 15 working days;
- a fix and a GitHub security advisory, with a CVE where one applies, once a patch release is
  out. We credit reporters unless they prefer not to be named.

## Scope

In scope: memory-safety and logic flaws in the C code, scene and result-file parsing, the
MCP ([MCP 2026-07-28](docs/standards.md#mcp)) server (including the HTTP transport, its Origin check and token), and the release
packages.

Also in scope: a scene or project that makes HEM read a file outside the document's own
folder, or copy one into a saved project, without the user allowing it for that open
([docs/scene-format.md](docs/scene-format.md#security)). Scene files and projects are data
only and carry no executable content; their digests detect damage but do not prove who wrote
them, and they are not signed or encrypted ([docs/hem-format.md](docs/hem-format.md#security)).

Out of scope: denial of service through scenes that are simply very large (the MCP safety
limits are the defence there and are configurable, see [docs/mcp.md](docs/mcp.md)), and
issues in third-party components that are already fixed upstream in the pinned version.

## Verifying a release

Each release from 1.7.0 on carries:

- `SHA256SUMS.txt` with the SHA-256 of every file;
- a software bill of materials, `hem-vX.Y.Z-sbom.cdx.json`, in CycloneDX ([ECMA-424 2nd ed. (CycloneDX 1.7)](docs/standards.md#cyclonedx)) 1.7 (ECMA-424);
- build provenance (SLSA ([SLSA v1.2](docs/standards.md#slsa)) v1 provenance predicate) and an SBOM attestation, signed with
  Sigstore through GitHub artifact attestations.

To check a downloaded file was built by this repository's release workflow:

```sh
gh attestation verify hem-v1.7.0-linux-x86_64.tar.gz --repo harcorpindustries/hem
```

How HEM is developed securely is in [docs/secure-development.md](docs/secure-development.md).
