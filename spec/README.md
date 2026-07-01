# Spec-driven constraint extraction

- Get the WebAssembly spec and reference interpreters:
  ```bash
  mkdir -p spec/reference
  git clone https://github.com/WebAssembly/spec spec/reference/webassembly-spec
  git clone https://github.com/WebAssembly/threads spec/reference/threads
  ```

- Build the reference interpreters
  - Prerequisites: OCaml (>= 4.12), dune, opam, and Menhir (required for the core spec interpreter). 
  - Build
    ```bash
    make -C spec/reference/webassembly-spec/interpreter -j"$(nproc)"
    make -C spec/reference/threads/interpreter -j"$(nproc)"
    ```

- Validate extracted constraints
  - Run synthesized `.wast` scripts on the official interpreters:
    ```bash
    spec/reference/webassembly-spec/interpreter/wasm /absolute/path/to/test.wast
    spec/reference/threads/interpreter/wasm /absolute/path/to/test.wast
    ```

- Use the reference interpreters for offline differential validation: `tools/swam_differential.py`
    ```bash
    python3 tools/swam_differential.py \
      --ref-core spec/reference/webassembly-spec/interpreter/wasm \
      --ref-threads spec/reference/threads/interpreter/wasm \
      modules_dir
    ```
- Prompt: `constraint_extraction.prompt.md`
