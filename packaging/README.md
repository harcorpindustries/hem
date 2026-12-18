# Packaging

The release workflow (`.github/workflows/release.yml`) builds these packages for every
version tag. It also builds them, without publishing, for pull requests that touch this
folder.

| Platform | Packages |
| --- | --- |
| macOS (arm64, x86_64) | `HEM.app` in a drag-to-install `.dmg`, plus a `.tar.gz` of the binaries |
| Windows x64 | Inno Setup installer (`-setup.exe`, per-user by default), plus a `.zip` |
| Linux x86_64 | `.AppImage` (built with linuxdeploy at a pinned release), plus a `.tar.gz` |

`make_icons.py` draws the application icon (Pillow) in every size the packages need.
`make_wordmark.py` rasterises the HARCORP wordmark from its SVG
(`assets/brand/harcorp_wordmark.svg`), and `make_brand.py` renders the README banner and the
social card (see `assets/brand/README.md`). The packages carry no Harcorp image; they name the company
in text.

## The .hem file type

Every package tells the operating system about `.hem` project files, so they open in HEM
from the file manager ([docs/hem-format.md](../docs/hem-format.md#how-the-operating-system-recognises-a-hem-file)):

| Platform | Files |
| --- | --- |
| macOS | `macos/Info.plist.in`: the exported type `com.harcorpindustries.hem.project` and the document types; `make_app.sh` adds `hem-doc.icns` |
| Windows | `windows/hem.iss`: the ProgID ([Microsoft File Types and ProgIDs](../docs/standards.md#progid)) `HEM.Project`, `.hem` and Open With, removed by the uninstaller; `hem-doc.ico` is installed beside `hem.exe`. `windows/check_assoc.ps1` checks both in the release workflow |
| Linux | `linux/hem.desktop` (`MimeType`), `linux/harcorp-hem.xml` (the type), `linux/install-desktop.sh` (installs both from the `.tar.gz`); the AppImage carries them for integration tools |

`make_icons.py` draws the document icon (`doc_256.png`, `hem-doc.ico`, `hem-doc.iconset/`)
from the app icon's design.

## Signing (optional)

Without the secrets below, packages are unsigned: the macOS app gets an ad-hoc signature.
Set these repository secrets to sign and notarize.

| Secret | Purpose |
| --- | --- |
| `MACOS_CERT_P12` | Base64 of a "Developer ID Application" certificate (.p12) |
| `MACOS_CERT_PASSWORD` | Password of that .p12 |
| `MACOS_SIGN_IDENTITY` | Identity name, for example, `Developer ID Application: Harcorp Industries (TEAMID)` |
| `APPLE_ID`, `APPLE_TEAM_ID`, `APPLE_APP_PASSWORD` | Notarization (an app-specific password) |
| `WINDOWS_CERT_PFX`, `WINDOWS_CERT_PASSWORD` | Base64 of an Authenticode .pfx and its password |

Unsigned builds still run:

- **macOS:** right-click HEM and choose Open the first time, or run
  `xattr -dr com.apple.quarantine /Applications/HEM.app`.
- **Windows:** choose More info, then Run anyway in SmartScreen.
