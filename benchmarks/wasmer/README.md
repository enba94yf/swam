# Wasmer benchmark

- Runtime: Wasmer
- Version: `6.1.0`

## Installation

- Repository: https://github.com/wasmerio/wasmer
- Build variants used in evaluation: debug build, AFL-instrumented CLI, ASan

## Notes

List
- `lib/compiler-cranelift/src/translator/code_translator/bounds_checks.rs`
- `lib/compiler-cranelift/src/translator/code_translator.rs`
- `lib/compiler-cranelift/src/translator/func_environ.rs`
- `lib/compiler-cranelift/src/translator/translation_utils.rs`
- `lib/vm/src/memory.rs`
- `lib/vm/src/libcalls.rs`
- `lib/vm/src/instance/mod.rs`
- `lib/vm/src/vmcontext.rs`
- `lib/vm/src/mmap.rs`
- `lib/vm/src/trap/trap.rs`
- `lib/vm/src/trap/traphandlers.rs`
