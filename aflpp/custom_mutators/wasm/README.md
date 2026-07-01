# SWAM Wasm Custom Mutator

## Requirements

This mutator uses Binaryen's C API and internal analysis headers. A Binaryen source tree and a shared-library build are required.

Example build:

```bash
cd /path/to/binaryen
rm -rf build-release && mkdir build-release && cd build-release
cmake -DCMAKE_BUILD_TYPE=Release -DBUILD_STATIC_LIB=OFF -DBUILD_TESTS=OFF ..
cmake --build . -j"$(nproc)"
```

## Environment

Set one of the following:

1) `BINARYEN_PATH` points to the Binaryen build directory. It must contain `lib/libbinaryen.so`, and the Binaryen source tree must be adjacent so that `../src/binaryen-c.h` exists.

```bash
export BINARYEN_PATH=/path/to/binaryen/build-release
```

2) `BINARYEN_INC` and `BINARYEN_LIB` explicitly point to the header and library directories.

Examples:

```bash
export BINARYEN_INC=/path/to/binaryen/src
export BINARYEN_LIB=/path/to/binaryen/build-release/lib
```

Note: `BINARYEN_INC` must point to Binaryen's `src/` directory (to provide headers like `analysis/cfg.h` and `ir/parents.h`), not a system include directory.

## Build

```bash
make -j"$(nproc)"
```

The output is `libwasmmutator.so`.

## Helper tools

### Scenario generator

Generate one wasm module per SWAM scenario:

```bash
make -j"$(nproc)" swam_scenario_gen
./swam_scenario_gen --out-dir /tmp/swam_scenarios
```

### Mutator sanity checker

Build:

```bash
make -j"$(nproc)" mutator_sanity
```

Run:

```bash
./mutator_sanity /path/to/seed.wasm --iters 200
```

List mutator names for `--only`:

```bash
./mutator_sanity --help
```

## Notes

- The build links with `-Wl,-rpath,$(BINARYEN_LIB)` to locate `libbinaryen.so` at runtime.
- For additional Binaryen dependency details, see `BINARYEN_DEPENDENCY.md`.
