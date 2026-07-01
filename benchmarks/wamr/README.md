# WAMR benchmark

- Runtime: wasm-micro-runtime (WAMR)
- Version: `2.4.1`

## Installation

- Repository: https://github.com/bytecodealliance/wasm-micro-runtime
- Build variants used in evaluation: debug build, ASan, AFL++; enables Memory64, bulk memory, shared heap, WASI libc, and SIMD

## Notes

List
- `core/iwasm/common/wasm_memory.c`
- `core/iwasm/common/wasm_memory.h`
- `core/iwasm/common/wasm_runtime_common.c`
- `core/iwasm/common/wasm_runtime_common.h`
- `core/iwasm/interpreter/wasm.h`
- `core/iwasm/interpreter/wasm_runtime.c`
- `core/iwasm/interpreter/wasm_runtime.h`
- `core/iwasm/interpreter/wasm_interp_fast.c`
- `core/iwasm/include/wasm_export.h`
