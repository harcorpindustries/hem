#!/bin/bash -eu
# Builds the fuzz targets of tests/fuzz for ClusterFuzzLite (docs/testing.md, "Fuzzing").
# The environment comes from the base builder: CC, CFLAGS (sanitizer and coverage
# instrumentation), LIB_FUZZING_ENGINE, SANITIZER, SRC and OUT.
#
# Only the core library, the MCP library and cJSON are compiled; the targets never start the
# GPU (wgpu-native is linked statically by hem_core and stays unused, so no GPU and no
# wgpu-native library is needed to run them). CMake fetches the pinned dependencies and checks
# their SHA-256 (cmake/HemDeps.cmake, cmake/WgpuNative.cmake).

if [ "${SANITIZER}" = "undefined" ]; then
  # a float to int conversion out of range (NaN, infinity) is undefined behaviour too; the
  # sanitize job of CI checks it, so the fuzzers do as well
  CFLAGS="${CFLAGS} -fsanitize=float-cast-overflow -fno-sanitize-recover=float-cast-overflow"
  export CFLAGS
fi

cmake -S "$SRC/hem" -B "$WORK/build" \
  -DCMAKE_BUILD_TYPE=Fuzz \
  -DHEM_FUZZ=ON \
  -DHEM_FUZZ_ENGINE="${LIB_FUZZING_ENGINE}" \
  -DHEM_BUILD_TESTS=OFF \
  -DHEM_BUILD_APP=OFF \
  -DHEM_BUILD_SHARED=OFF \
  -DHEM_HARDEN=OFF \
  -DHEM_DEPS_DIR="$WORK/deps"
cmake --build "$WORK/build" --target hem_fuzzers --parallel "$(nproc)"

fuzz="$SRC/hem/tests/fuzz"
for src in "$fuzz"/fuzz_*.c; do
  name=$(basename "$src" .c)
  [ "$name" = "fuzz_main" ] && continue
  target=${name#fuzz_}
  cp "$WORK/build/tests/fuzz/$name" "$OUT/"
  if [ -f "$fuzz/$target.dict" ]; then
    cp "$fuzz/$target.dict" "$OUT/$name.dict"
  fi
  # seed corpus: the target's seeds, its regression inputs and, for scenes and meshes, the
  # bundled examples
  seeds=$(mktemp -d)
  for dir in "$fuzz/corpus/$target" "$fuzz/regressions/$target"; do
    if [ -d "$dir" ]; then
      cp "$dir"/* "$seeds/" 2>/dev/null || true
    fi
  done
  case "$target" in
    scene) cp "$SRC/hem"/examples/*.json "$SRC/hem"/examples/world/*.json "$seeds/" ;;
    stl) cp "$SRC/hem"/examples/meshes/*.stl "$seeds/" ;;
  esac
  (cd "$seeds" && zip -q -r "$OUT/${name}_seed_corpus.zip" .)
  rm -rf "$seeds"
done
