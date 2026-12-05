# Changelog

All notable changes to this project are documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.1.0] - 2026-12-05

### Added
- Repository scaffolding, license and contribution conventions.
- CMake build (C11) with pinned prebuilt wgpu-native, GLFW and stb fetched at configure time.
- GPU context (instance, adapter, device) with software-adapter fallback for CI.
- `hem-cli` with `--version`, `--gpu-info` and a GPU compute self-test.
- `hem` desktop app: window, WebGPU surface on macOS/Windows/Linux (X11 + Wayland) and the
  tactical viewport backdrop; `--smoke-test` with offscreen PNG screenshot.
- CI on Linux (GCC, Clang), Windows (MSVC) and macOS (arm64, x64), sanitizers and format check.
- Release workflow: packaged binaries for Linux, Windows and macOS on version tags.

[Unreleased]: https://github.com/harcorpindustries/hem/compare/v0.1.0...HEAD
[0.1.0]: https://github.com/harcorpindustries/hem/releases/tag/v0.1.0
