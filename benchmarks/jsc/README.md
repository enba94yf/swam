# JavaScriptCore benchmark

- Runtime: JavaScriptCore (JSC)
- Version: `84738`

## Installation

- Repository: https://github.com/WebKit/WebKit
- Dependencies: ICU development packages (e.g., `libicu-dev` on Ubuntu)
- Build variants used in evaluation: Debug build with ASan, AFL++ instrumentation

## Notes

We assume an interpreter-only JSC configuration (e.g., `--useJIT=false --useWasmIPInt=true --useWasmFastMemory=false`).

List
- `Source/JavaScriptCore/llint/InPlaceInterpreter.asm`
- `Source/JavaScriptCore/llint/InPlaceInterpreter64.asm`
- `Source/JavaScriptCore/wasm/WasmIPIntSlowPaths.cpp`
- `Source/JavaScriptCore/wasm/WasmIPIntSlowPaths.h`
- `Source/JavaScriptCore/wasm/WasmOperationsInlines.h`
- `Source/JavaScriptCore/wasm/WasmMemory.cpp`
- `Source/JavaScriptCore/wasm/WasmMemory.h`
- `Source/JavaScriptCore/runtime/BufferMemoryHandle.cpp`
- `Source/JavaScriptCore/runtime/BufferMemoryHandle.h`
- `Source/JavaScriptCore/wasm/js/JSWebAssemblyInstance.h`
