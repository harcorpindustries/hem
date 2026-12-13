# How to verify a release download

Kind: how-to guide. Goal: check that a file you downloaded was built by HEM's release
workflow from this repository.

You need the GitHub command-line tool `gh`.

1. Download the package and `SHA256SUMS.txt` from the release page.
2. Check the file's hash against the list:

   ```sh
   sha256sum -c SHA256SUMS.txt --ignore-missing
   ```

   On macOS, use `shasum -a 256 -c SHA256SUMS.txt --ignore-missing`.
3. Check the build provenance:

   ```sh
   gh attestation verify hem-v1.7.0-linux-x86_64.tar.gz --repo harcorpindustries/hem
   ```

   The command prints the workflow and commit the file was built from.
4. To see what the release contains, open the SBOM (`hem-vX.Y.Z-sbom.cdx.json`,
   CycloneDX 1.7 ([ECMA-424 2nd ed. (CycloneDX 1.7)](../standards.md#cyclonedx))).

[SECURITY.md](../../SECURITY.md) explains the release files, and
[secure development](../secure-development.md) explains how HEM protects them.
