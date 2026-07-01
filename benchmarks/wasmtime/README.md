# Wasmtime benchmark

- Runtime: Wasmtime
- Version: `38.0.3`

## Installation

- Repository: https://github.com/bytecodealliance/wasmtime
- Build variants used in evaluation: debug build, AFL++, ASan

## Notes

List
- `crates/cranelift/src/translate/code_translator.rs`
- `crates/cranelift/src/translate/heap.rs`
- `crates/cranelift/src/translate/translation_utils.rs`
- `crates/environ/src/tunables.rs`
- `crates/environ/src/trap_encoding.rs`
- `crates/environ/src/types.rs`
- `crates/wasmtime/src/runtime/memory.rs`
- `crates/wasmtime/src/runtime/vm/memory.rs`
- `crates/wasmtime/src/runtime/vm/memory/malloc.rs`
- `crates/wasmtime/src/runtime/vm/memory/mmap.rs`
- `crates/wasmtime/src/runtime/vm/memory/shared_memory.rs`
- `crates/wasmtime/src/runtime/vm/memory/static_.rs`
- `crates/wasmtime/src/runtime/vm/mmap.rs`
- `crates/wasmtime/src/runtime/vm/mmap_vec.rs`
- `crates/wasmtime/src/runtime/vm/instance/allocator.rs`
- `crates/wasmtime/src/runtime/vm/instance/allocator/pooling/memory_pool.rs`
- `crates/wasmtime/src/runtime/vm/libcalls.rs`
- `crates/wasmtime/src/runtime/vm/traphandlers.rs`
- `crates/wasmtime/src/runtime/vm/traphandlers/backtrace.rs`
- `crates/wasmtime/src/runtime/vm/traphandlers/coredump_enabled.rs`
- `crates/wasmtime/src/runtime/vm/traphandlers/signals.rs`
