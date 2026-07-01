# Differential Validation Pipeline

- generates one Wasm module per boundary scenario
- executes each module on multiple runtimes
- compares each runtime result against the official reference interpreter as ground truth
- runtime profile table: `aflpp/custom_mutators/wasm/swam_profile.c`
- Reference interpreters (oracle)
  - Core reference interpreter (`webassembly-spec/interpreter/wasm`): used for non-threads modules.
  - Threads reference interpreter (`threads/interpreter/wasm`): required for modules that use atomic instructions or shared memory.
- Example
  ```bash
  python3 tools/swam_scenario_pipeline.py \
    --out-dir /tmp/swam_scenario_matrix \
    --ref-core /path/to/webassembly-spec/interpreter/wasm \
    --ref-threads /path/to/threads/interpreter/wasm \
    --path-prepend /path/to/wasmer/bin \
    --include-details
  ```
  The underlying validator (`tools/swam_differential.py`) uses `wasmer run --cranelift ...` for Wasmer execution, `--include-details` to add `<runtime>_detail` columns in the CSV.
