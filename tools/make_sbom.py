#!/usr/bin/env python3
"""Write HEM's software bill of materials as CycloneDX 1.7 JSON (ECMA-424, 2nd edition).

The components are the pinned third-party downloads in cmake/HemDeps.cmake and
cmake/WgpuNative.cmake. Their versions and SHA-256 hashes are read from those files, so the
SBOM cannot drift from what the build fetches: a component below whose pin is not found
stops the script. Dependency-free (Python 3.8+).

    tools/make_sbom.py --out hem-v1.6.0-sbom.cdx.json [--artifacts dist]

With --artifacts, each release file in that folder is listed with its SHA-256 as well.
`--check` writes nothing and only checks that every pin is found.
"""

import argparse
import datetime
import hashlib
import json
import os
import re
import sys
import uuid

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(rel):
    with open(os.path.join(ROOT, rel), encoding="utf-8") as f:
        return f.read()


def need(pattern, text, what):
    m = re.search(pattern, text, re.S)
    if not m:
        sys.exit(f"make_sbom: pin not found for {what} (pattern {pattern!r}); "
                 "update tools/make_sbom.py with the CMake change")
    return m


def components():
    deps = read("cmake/HemDeps.cmake")
    wgpu = read("cmake/WgpuNative.cmake")
    out = []

    def add(name, version, licenses, purl, url, hashes, scope="required", desc=""):
        c = {
            "type": "library",
            "bom-ref": f"{name}@{version}",
            "name": name,
            "version": version,
            "scope": scope,
            "licenses": [{"expression": licenses}],
            "purl": purl,
            "externalReferences": [{"type": "distribution", "url": url}],
        }
        if desc:
            c["description"] = desc
        if hashes:
            c["hashes"] = [{"alg": "SHA-256", "content": h} for h in hashes]
        out.append(c)

    # wgpu-native (prebuilt static library, one archive per platform)
    ver = need(r'set\(HEM_WGPU_VERSION "([^"]+)"', wgpu, "wgpu-native").group(1)
    shas = re.findall(r"set\(_wgpu_sha_[\w-]+ ([0-9a-f]{64})\)", wgpu)
    if not shas:
        sys.exit("make_sbom: wgpu-native archive hashes not found")
    add("wgpu-native", ver.lstrip("v"), "MIT OR Apache-2.0",
        f"pkg:github/gfx-rs/wgpu-native@{ver}",
        f"https://github.com/gfx-rs/wgpu-native/releases/tag/{ver}", shas,
        desc="WebGPU implementation; includes the webgpu-headers C API (BSD-3-Clause)")

    # GLFW (app only)
    m = need(r"glfw/releases/download/([\d.]+)/glfw-[\d.]+\.zip\s+URL_HASH SHA256=([0-9a-f]{64})",
             deps, "GLFW")
    add("glfw", m.group(1), "Zlib", f"pkg:github/glfw/glfw@{m.group(1)}",
        f"https://github.com/glfw/glfw/releases/tag/{m.group(1)}", [m.group(2)])

    # Nuklear (single header, app only)
    tag = need(r'set\(HEM_NUKLEAR_TAG "([^"]+)"\)', deps, "Nuklear").group(1)
    h = need(r'nuklear\.h"\s+([0-9a-f]{64})\)', deps, "Nuklear hash").group(1)
    add("nuklear", tag.lstrip("v"), "MIT OR Unlicense",
        f"pkg:github/Immediate-Mode-UI/Nuklear@{tag}",
        f"https://github.com/Immediate-Mode-UI/Nuklear/tree/{tag}", [h])

    # fonts (embedded into the app)
    tag = need(r'set\(HEM_FONT_TAG "([^"]+)"\)', deps, "JetBrains Mono").group(1)
    h = need(r'"\$\{HEM_FONT_FILE\}"\s+([0-9a-f]{64})\)', deps, "JetBrains Mono hash").group(1)
    add("jetbrains-mono", tag.lstrip("v"), "OFL-1.1",
        f"pkg:github/JetBrains/JetBrainsMono@{tag}",
        f"https://github.com/JetBrains/JetBrainsMono/tree/{tag}", [h])
    tag = need(r'set\(HEM_INTER_TAG "([^"]+)"\)', deps, "Inter").group(1)
    h = need(r'Inter-[\d.]+\.zip"\s+([0-9a-f]{64})\)', deps, "Inter hash").group(1)
    add("inter", tag.lstrip("v"), "OFL-1.1", f"pkg:github/rsms/inter@{tag}",
        f"https://github.com/rsms/inter/releases/tag/{tag}", [h])

    # stb (single headers at a pinned commit)
    commit = need(r'set\(HEM_STB_COMMIT "([0-9a-f]{40})"\)', deps, "stb").group(1)
    hs = re.findall(r'stb_image(?:_write)?\.h"\s+([0-9a-f]{64})\)', deps)
    if len(hs) < 2:
        sys.exit("make_sbom: stb header hashes not found")
    add("stb", commit, "MIT OR Unlicense", f"pkg:github/nothings/stb@{commit}",
        f"https://github.com/nothings/stb/tree/{commit}", hs,
        desc="stb_image.h and stb_image_write.h")

    # cJSON
    m = need(r"cJSON/archive/refs/tags/v([\d.]+)\.tar\.gz\s+URL_HASH SHA256=([0-9a-f]{64})",
             deps, "cJSON")
    add("cjson", m.group(1), "MIT", f"pkg:github/DaveGamble/cJSON@v{m.group(1)}",
        f"https://github.com/DaveGamble/cJSON/releases/tag/v{m.group(1)}", [m.group(2)])

    # Zstandard (compression of .hem project files; the library's C sources, built in)
    m = need(r"zstd/releases/download/v([\d.]+)/zstd-[\d.]+\.tar\.gz\s+URL_HASH SHA256=([0-9a-f]{64})",
             deps, "Zstandard")
    add("zstd", m.group(1), "BSD-3-Clause", f"pkg:github/facebook/zstd@v{m.group(1)}",
        f"https://github.com/facebook/zstd/releases/tag/v{m.group(1)}", [m.group(2)],
        desc="Zstandard compression library (offered under BSD-3-Clause or GPL-2.0-only; used "
             "under BSD-3-Clause)")

    # AccessKit C bindings (app only: the screen-reader library, a shared library shipped beside
    # the app and loaded at run time); the hash is the release archive's, as pinned
    ak = read("cmake/AccessKit.cmake")
    ver = need(r'set\(HEM_ACCESSKIT_VERSION "([^"]+)"', ak, "AccessKit").group(1)
    h = need(r"set\(_ak_sha_" + re.escape(ver) + r" ([0-9a-f]{64})\)", ak, "AccessKit hash").group(1)
    add("accesskit-c", ver, "(MIT OR Apache-2.0) AND BSD-3-Clause",
        f"pkg:github/AccessKit/accesskit-c@{ver}",
        f"https://github.com/AccessKit/accesskit-c/releases/tag/{ver}", [h],
        desc="Screen readers: the accessibility tree handed to NSAccessibility, UI Automation "
             "and AT-SPI; MIT or Apache-2.0, with parts derived from Chromium under BSD-3-Clause")
    return out


def hem_version():
    return need(r"project\(hem VERSION ([\d.]+)", read("CMakeLists.txt"), "HEM version").group(1)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def bom(artifacts):
    ver = hem_version()
    comps = components()
    hem_ref = f"hem@{ver}"
    now = os.environ.get("SOURCE_DATE_EPOCH")
    stamp = (datetime.datetime.fromtimestamp(int(now), datetime.timezone.utc) if now
             else datetime.datetime.now(datetime.timezone.utc))
    doc = {
        "bomFormat": "CycloneDX",
        "specVersion": "1.7",
        "serialNumber": f"urn:uuid:{uuid.uuid4()}",
        "version": 1,
        "metadata": {
            "timestamp": stamp.replace(microsecond=0).isoformat().replace("+00:00", "Z"),
            "lifecycles": [{"phase": "build"}],
            "tools": {"components": [{"type": "application", "name": "tools/make_sbom.py",
                                      "version": ver}]},
            "component": {
                "type": "application",
                "bom-ref": hem_ref,
                "name": "hem",
                "version": ver,
                "description": "HEM: Holonomic Estimation Machine (app, hem-cli, hem-mcp, C SDK)",
                "licenses": [{"license": {"name": "LicenseRef-Harcorp-Proprietary"}}],
                "supplier": {"name": "Harcorp Industries"},
                "purl": f"pkg:github/harcorpindustries/hem@v{ver}",
                "externalReferences": [
                    {"type": "vcs", "url": "https://github.com/harcorpindustries/hem"}],
            },
        },
        "components": comps,
        "dependencies": [{"ref": hem_ref, "dependsOn": [c["bom-ref"] for c in comps]}]
        + [{"ref": c["bom-ref"]} for c in comps],
    }
    if artifacts:
        files = []
        for name in sorted(os.listdir(artifacts)):
            p = os.path.join(artifacts, name)
            if os.path.isfile(p) and not name.endswith((".cdx.json", "SHA256SUMS.txt")):
                files.append({"type": "file", "bom-ref": f"file:{name}", "name": name,
                              "version": ver,
                              "hashes": [{"alg": "SHA-256", "content": sha256(p)}]})
        if files:
            doc["metadata"]["component"]["components"] = files
    return doc


def check(doc):
    """Structural checks a consumer relies on (the full JSON schema is checked in CI)."""
    refs = set()
    for c in doc["components"]:
        assert c["bom-ref"] not in refs, f"duplicate bom-ref {c['bom-ref']}"
        refs.add(c["bom-ref"])
        assert c["name"] and c["version"] and c["purl"].startswith("pkg:"), c
        for h in c.get("hashes", []):
            assert re.fullmatch(r"[0-9a-f]{64}", h["content"]), h
    for d in doc["dependencies"]:
        for r in d.get("dependsOn", []):
            assert r in refs, f"dangling dependency {r}"


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--out", help="output file (default: stdout)")
    ap.add_argument("--artifacts", help="folder of release files to list with their hashes")
    ap.add_argument("--check", action="store_true", help="check the pins only; write nothing")
    a = ap.parse_args()
    doc = bom(a.artifacts)
    check(doc)
    if a.check:
        print(f"SBOM pins found: {len(doc['components'])} components")
        return 0
    text = json.dumps(doc, indent=2) + "\n"
    if a.out:
        with open(a.out, "w", encoding="utf-8") as f:
            f.write(text)
        print(f"wrote {a.out}: {len(doc['components'])} components")
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
